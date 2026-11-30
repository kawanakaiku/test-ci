"""ランナーの上で、描き手 × 負荷 × 核の数を流す。

python bench.py <x64|arm64> <swbench.exe> <置き場> <出力> [rounds] [seconds]
1 回目の全核の測りで読み戻しの画素を <出力>/dumps に書く。結果は <出力>/results.txt。
"""
import os, shutil, subprocess, sys, time

arch, exe, root, out = sys.argv[1:5]
rounds = int(sys.argv[5]) if len(sys.argv) > 5 else 2
seconds = sys.argv[6] if len(sys.argv) > 6 else "3"
exe = os.path.abspath(exe)
out = os.path.abspath(out)
root = os.path.abspath(root)
mesa = os.path.join(root, "mesa")
ss = os.path.join(root, "swiftshader")
dxvk = os.path.join(root, "dxvk")
os.makedirs(os.path.join(out, "dumps"), exist_ok=True)
logical = os.cpu_count()
cpu_counts = [c for c in (1, 2, 4) if c <= logical] + ([logical] if logical > 4 else [])
scenes = ["chain3", "chain5", "scene1", "scene2", "scene3"]

# (名前, API, --dll, 環境, スレッドの数を LP_NUM_THREADS で渡すか)
configs = [
    ("warp-d3d11", "d3d11", "warp", {}, False),
    ("warp-d3d12", "d3d12", "warp", {}, False),
    # 9on12: D3D9On12 が自分で D3D12 の装置を作る (d3d9on12.dll が読まれるのを MODULES で確かめた)。
    # d3d9-default: OS の d3d9.dll がそのまま WARP (Basic Render Driver の UMD) を使う道。
    ("warp-d3d9on12", "d3d9", "9on12", {}, False),
    ("d3d9-default", "d3d9", "", {}, False),
    # ランナーは管理者で動き、Vulkan のローダーは管理者のプロセスでは VK_DRIVER_FILES を見ない。ICD の DLL を直に読む。
    ("lavapipe", "vk", os.path.join(mesa, "vulkan_lvp.dll"), {}, True),
    # SwiftShader (marl) はスレッドの縛りを自分で付け直すので、核の数は SwiftShader.ini の ThreadCount で決め、縛りはプロセスだけ
    # (job object で 1 核にすると最初の枚の待ちで止まる、11-30 の診断 2)。
    ("swiftshader", "vk", os.path.join(ss, "vk_swiftshader.dll"), {}, False),
    ("llvmpipe-gl", "gl", os.path.join(mesa, "opengl32.dll"), {"GALLIUM_DRIVER": "llvmpipe"}, True),
]
# DXVK 3.2 + lavapipe は Windows では CreateDevice の中で NULL の関数を呼んで落ちる (11-30 の診断 3)。SWB_DXVK=1 のときだけ。
if os.environ.get("SWB_DXVK") and os.path.exists(os.path.join(dxvk, "d3d9.dll")):
    shutil.copy(os.path.join(mesa, "vulkan-1.dll"), dxvk)
    # DXVK はローダーを通すので、lavapipe の ICD をレジストリーに載せる (管理者のプロセスでも読まれる所)。
    import winreg
    with winreg.CreateKeyEx(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Khronos\Vulkan\Drivers", 0,
                            winreg.KEY_SET_VALUE | winreg.KEY_WOW64_64KEY) as k:
        winreg.SetValueEx(k, os.path.join(mesa, "lvp_icd.json"), 0, winreg.REG_DWORD, 0)
    os.makedirs(os.path.join(out, "dxvk-log"), exist_ok=True)
    configs.append(("dxvk-lavapipe", "d3d9", os.path.join(dxvk, "d3d9.dll"),
                    {"DXVK_LOG_LEVEL": "info", "DXVK_LOG_PATH": os.path.join(out, "dxvk-log"),
                     "DXVK_STATE_CACHE": "0", "SWB_TRACE": "1"}, True))
only = os.environ.get("SWB_ONLY")
if only:
    configs = [c for c in configs if c[0] in only.split(",")]

results = open(os.path.join(out, "results.txt"), "a", buffering=1)
results.write(f"# arch={arch} logical={logical} cpu_counts={cpu_counts} rounds={rounds} seconds={seconds}\n")
for rnd in range(rounds):
    order = configs if rnd % 2 == 0 else list(reversed(configs))
    for name, api, dll, extra, lp in order:
        for scene in scenes:
            for cpus in cpu_counts:
                label = f"{arch}:{name}:{scene}:c{cpus}:r{rnd}"
                env = dict(os.environ)
                env.update(extra)
                env["PATH"] = mesa + os.pathsep + env["PATH"]
                if lp:
                    env["LP_NUM_THREADS"] = str(cpus)
                args = [exe, api, "--dll", dll, "--scene", scene, "--cpus", str(cpus), "--seconds", seconds,
                        "--label", label]
                if rnd == 0 and cpus == cpu_counts[-1]:
                    args += ["--dump", os.path.join(out, "dumps", f"{arch}-{name}-{scene}.raw")]
                cwd = dxvk if name.startswith("dxvk") else mesa
                if name == "swiftshader":
                    cwd = os.path.join(root, f"ss-ini-{cpus}")
                    os.makedirs(cwd, exist_ok=True)
                    open(os.path.join(cwd, "SwiftShader.ini"), "w").write(f"[Processor]\nThreadCount={cpus}\n")
                    args += ["--affinity", "proc"]
                t0 = time.time()
                try:
                    p = subprocess.run(args, env=env, cwd=cwd, capture_output=True, text=True, timeout=60 if "SWB_TRACE" in extra else 180)
                    text = p.stdout + p.stderr
                    status = f"exit={p.returncode}"
                except subprocess.TimeoutExpired as e:
                    text = (e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
                    text += (e.stderr or "") if isinstance(e.stderr, str) else ""
                    status = "TIMEOUT"
                keep = [l for l in text.splitlines() if l.startswith(("RESULT", "DRIVER", "MODULES", "FAIL", "NOTE"))]
                if not any(l.startswith("RESULT") for l in keep):
                    keep += ["OUTPUT " + l for l in text.splitlines()[-15:]]
                results.write(f"RUN label={label} {status} secs={time.time() - t0:.1f}\n")
                for l in keep:
                    results.write(l + "\n")
                print(label, status, next((l for l in keep if l.startswith(("RESULT", "FAIL"))), "")[:220], flush=True)
                if status != "exit=0" and cpus == cpu_counts[0]:
                    # 1 核で失敗した描き手は、この負荷の残りの核の数を飛ばす。
                    results.write(f"SKIP label={label} rest-of-cpus\n")
                    break
results.close()

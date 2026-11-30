"""ランナーの上の診断: SwiftShader が最初の枚の待ちで止まる件と、DXVK + lavapipe が落ちる件。

python diag.py <x64|arm64> <swbench.exe> <置き場> <出力>
"""
import glob, os, shutil, subprocess, sys, winreg

arch, exe, root, out = sys.argv[1:5]
exe, root, out = os.path.abspath(exe), os.path.abspath(root), os.path.abspath(out)
mesa = os.path.join(root, "mesa")
ss = os.path.join(root, "swiftshader")
dxvk = os.path.join(root, "dxvk")
os.makedirs(out, exist_ok=True)
log = open(os.path.join(out, "diag.txt"), "a", buffering=1, encoding="utf-8")


def run(title, args, cwd, env_extra=None, timeout=40):
    env = dict(os.environ)
    env["PATH"] = mesa + os.pathsep + env["PATH"]
    env["SWB_TRACE"] = "1"
    env.update(env_extra or {})
    log.write(f"\n=== {title}\n$ {' '.join(args)} (cwd={cwd})\n")
    try:
        p = subprocess.run(args, env=env, cwd=cwd, capture_output=True, text=True, timeout=timeout, errors="replace")
        text, status = p.stdout + p.stderr, f"exit={p.returncode:#x}"
    except subprocess.TimeoutExpired as e:
        text = (e.stdout or "") if isinstance(e.stdout, str) else (e.stdout or b"").decode(errors="replace")
        status = "TIMEOUT"
    lines = text.splitlines()
    if len(lines) > 120:
        lines = lines[:40] + ["..."] + lines[-80:]
    log.write("\n".join(lines) + f"\n--- {status}\n")
    print(title, status, flush=True)


# SwiftShader: 縛り方 × ini (11-30 の診断 2 で済み。job で 1 核だと最初の枚の待ちで止まる。ini 無しは proc でも 4 核を使う)。
if os.environ.get("DIAG_SS"):
    for cpus in (1, 4):
        for ini in (False, True):
            d = os.path.join(root, f"ss-cwd-{cpus}-{int(ini)}")
            os.makedirs(d, exist_ok=True)
            if ini:
                open(os.path.join(d, "SwiftShader.ini"), "w").write(f"[Processor]\nThreadCount={cpus}\n")
            for aff in ("job", "proc", "none"):
                run(f"swiftshader cpus={cpus} ini={int(ini)} affinity={aff}",
                    [exe, "vk", "--dll", os.path.join(ss, "vk_swiftshader.dll"), "--scene", "chain3", "--cpus", str(cpus),
                     "--seconds", "1", "--affinity", aff], d)

# D3D9On12: 装置を渡さない形と、WARP の D3D12 の装置を渡す形。どちらで d3d9on12.dll が読まれるか。
for mode in ("9on12", "9on12-warp", ""):
    for cpus in (1, 4):
        run(f"d3d9 dll={mode or 'default'} cpus={cpus}", [exe, "d3d9", "--dll", mode, "--scene", "scene1", "--cpus", str(cpus),
                                                         "--seconds", "1"], mesa)

# DXVK + lavapipe (x64 だけ)。
if os.path.exists(os.path.join(dxvk, "d3d9.dll")):
    with winreg.CreateKeyEx(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Khronos\Vulkan\Drivers", 0,
                            winreg.KEY_SET_VALUE | winreg.KEY_WOW64_64KEY) as k:
        winreg.SetValueEx(k, os.path.join(mesa, "lvp_icd.json"), 0, winreg.REG_DWORD, 0)
    args = [exe, "d3d9", "--dll", os.path.join(dxvk, "d3d9.dll"), "--scene", "chain3", "--cpus", "4", "--seconds", "1"]
    dx_env = {"DXVK_LOG_LEVEL": "debug", "DXVK_LOG_PATH": os.path.join(out, "dxvk-diag")}
    os.makedirs(dx_env["DXVK_LOG_PATH"], exist_ok=True)
    # 1. MSYS2 のローダーを DXVK の隣に置いた形 (bench と同じ)。
    shutil.copy(os.path.join(mesa, "vulkan-1.dll"), dxvk)
    run("dxvk msys2-loader", args, dxvk, dx_env)
    cdbs = sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe"))
    if cdbs:
        cdb_log = os.path.join(out, "cdb-dxvk.txt")
        run("dxvk msys2-loader under cdb",
            [cdbs[0], "-o", "-logo", cdb_log, "-c", ".lastevent;r;kn 40;ub @rip L8;u @rip L4;g;.lastevent;r;kn 40;u @rip L4;q"]
            + args, dxvk, dx_env, timeout=180)
    else:
        log.write("\n(cdb が見つからない)\n")
    # 1b. 面 (surface) を作るのを Present まで遅らせる。
    open(os.path.join(dxvk, "dxvk.conf"), "w").write("d3d9.deferSurfaceCreation = True\n")
    run("dxvk deferSurfaceCreation", args, dxvk, dx_env)
    os.remove(os.path.join(dxvk, "dxvk.conf"))
    # 2. OS の vulkan-1.dll。
    os.remove(os.path.join(dxvk, "vulkan-1.dll"))
    run("dxvk system-loader", args, dxvk, dx_env)
    # 3. lavapipe の 1 スレッド (LP_NUM_THREADS=0、ラスタライズのスレッド無し)。
    shutil.copy(os.path.join(mesa, "vulkan-1.dll"), dxvk)
    run("dxvk msys2-loader LP_NUM_THREADS=0", args, dxvk, dict(dx_env, LP_NUM_THREADS="0"))
    # 4. lavapipe を swbench の vk で同じ負荷 (ローダー経由、レジストリーの ICD)。
    run("vk lavapipe via registry loader", [exe, "vk", "--dll", os.path.join(mesa, "vulkan-1.dll"), "--scene", "chain3",
                                            "--cpus", "4", "--seconds", "1"], mesa)
log.close()

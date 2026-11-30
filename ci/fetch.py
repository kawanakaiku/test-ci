"""ランナーの上で公開の配布を取ってくる (Mesa の MSYS2 の包み・Chromium の SwiftShader・DXVK)。

python fetch.py <x64|arm64> <置き場>
取ったものの URL と sha256 は <置き場>/sources.txt に書く。
"""
import base64, hashlib, io, json, os, shutil, sys, tarfile, urllib.request, zipfile

arch, root = sys.argv[1], sys.argv[2]
here = os.path.dirname(os.path.abspath(__file__))
os.makedirs(root, exist_ok=True)
log = open(os.path.join(root, "sources.txt"), "w")

def get(url):
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=300) as r:
                return r.read()
        except Exception as e:  # noqa
            print("retry", url, e)
    raise SystemExit("download failed: " + url)

def record(url, data):
    h = hashlib.sha256(data).hexdigest()
    log.write(f"{url} {h} {len(data)}\n")
    log.flush()
    return h

# Mesa 26.3.1 (lavapipe・llvmpipe) と Vulkan のローダー: MSYS2 の clang64 / clangarm64。
repo = "clang64" if arch == "x64" else "clangarm64"
rt = os.path.join(root, "mesa")
os.makedirs(rt, exist_ok=True)
for line in open(os.path.join(here, repo + ".list")):
    if not line.strip() or line.startswith("#"):
        continue
    name, want = line.split()
    url = f"https://mirror.msys2.org/mingw/{repo}/{name}"
    data = get(url)
    if record(url, data) != want:
        raise SystemExit("sha256 mismatch: " + name)
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:zst") as t:
        for m in t.getmembers():
            if m.isfile() and m.name.startswith(repo + "/bin/") and m.name.lower().endswith(".dll"):
                with open(os.path.join(rt, os.path.basename(m.name)), "wb") as f:
                    f.write(t.extractfile(m).read())
json.dump({"file_format_version": "1.0.1", "ICD": {"library_path": ".\\vulkan_lvp.dll", "api_version": "1.4.363"}},
          open(os.path.join(rt, "lvp_icd.json"), "w"))

# SwiftShader: Chromium の公開のスナップショット (content-shell.zip)。
snap = "Win_x64/1757295" if arch == "x64" else "Win_Arm64/1757300"
ss = os.path.join(root, "swiftshader")
os.makedirs(ss, exist_ok=True)
found = False
for zipname in ("content-shell.zip", "chrome-win.zip"):
    url = f"https://commondatastorage.googleapis.com/chromium-browser-snapshots/{snap}/{zipname}"
    data = get(url)
    record(url, data)
    meta = json.loads(get("https://www.googleapis.com/storage/v1/b/chromium-browser-snapshots/o/"
                          + urllib.request.quote(f"{snap}/{zipname}", safe="") + "?fields=md5Hash"))
    if base64.b64encode(hashlib.md5(data).digest()).decode() != meta["md5Hash"]:
        raise SystemExit("md5 mismatch: " + url)
    z = zipfile.ZipFile(io.BytesIO(data))
    for n in z.namelist():
        base = os.path.basename(n)
        if base in ("vk_swiftshader.dll", "vk_swiftshader_icd.json"):
            open(os.path.join(ss, base), "wb").write(z.read(n))
            log.write(f"  {n} {hashlib.sha256(z.read(n)).hexdigest()}\n")
            found |= base == "vk_swiftshader.dll"
    if found:
        break
if not found:
    raise SystemExit("vk_swiftshader.dll not found")

# DXVK (D3D9 → Vulkan)。公開の配布は x86・x64 だけ。
if arch == "x64":
    url = "https://github.com/doitsujin/dxvk/releases/download/v3.2/dxvk-3.2.tar.gz"
    data = get(url)
    record(url, data)
    dx = os.path.join(root, "dxvk")
    os.makedirs(dx, exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as t:
        for m in t.getmembers():
            if m.isfile() and m.name.endswith("/x64/d3d9.dll"):
                open(os.path.join(dx, "d3d9.dll"), "wb").write(t.extractfile(m).read())
log.close()
print(open(os.path.join(root, "sources.txt")).read())

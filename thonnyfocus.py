"""thonnyfocus.py <thonny.exe> <作業のフォルダー>: Thonny を起動し、窓を押さずに打った文字がどこへ入るかを見る。
本物の Windows (GitHub のランナー) と Wine で同じ物を流す。Thonny に入っている python.exe -I で動かす。
初回 (設定なし)・2 回目、ファイルの引数あり・なしの組で、起動から 6・12・20 秒に 1 字ずつ打ち、Ctrl+S で保存する"""
import ctypes, os, pathlib, subprocess, sys, time
from ctypes import wintypes as w
exe, work = sys.argv[1], pathlib.Path(sys.argv[2]); work.mkdir(parents=True, exist_ok=True)
u = ctypes.WinDLL("user32"); u.GetForegroundWindow.restype = w.HWND
class GUI(ctypes.Structure): _fields_ = [("size", w.DWORD), ("flags", w.DWORD), *[(n, w.HWND) for n in ("active", "focus", "capture", "menu", "move", "caret")], ("rc", w.RECT)]
def key(vk, up=0): u.keybd_event(vk, u.MapVirtualKeyW(vk, 0), 2 * up, 0); time.sleep(.05)
def name(h, f):
    b = ctypes.create_unicode_buffer(200); f(w.HWND(h), b, 200); return b.value
def fore():
    h = u.GetForegroundWindow(); g = GUI(size=ctypes.sizeof(GUI)); u.GetGUIThreadInfo(u.GetWindowThreadProcessId(w.HWND(h), None), ctypes.byref(g))
    return f"{name(h, u.GetClassNameW)} '{name(h, u.GetWindowTextW)}' focus={name(g.focus, u.GetClassNameW)}"
for config in (True, False):
    for arg in (True, False):
        user = work / f"user{config:d}{arg:d}"; user.mkdir(exist_ok=True); f = work / f"t{config:d}{arg:d}.py"; f.write_text("")
        if config: (user / "configuration.ini").write_text("[general]\nlanguage = en_US\n")
        p = subprocess.Popen([exe, *([str(f)] if arg else [])], env=dict(os.environ, THONNY_USER_DIR=str(user)))
        print(f"== config={config} file={arg}", flush=True); t0 = time.time()
        for at, vk in ((6, 0x41), (12, 0x42), (20, 0x43)):
            time.sleep(max(0, t0 + at - time.time())); print(at, chr(vk).lower(), fore(), flush=True); key(vk); key(vk, 1)
        time.sleep(1); key(17); key(0x53); key(0x53, 1); key(17, 1); time.sleep(2)
        print("saved", repr(f.read_text()), "| after save:", fore(), flush=True)
        subprocess.run(["taskkill", "/f", "/t", "/pid", str(p.pid)], capture_output=True); time.sleep(2)

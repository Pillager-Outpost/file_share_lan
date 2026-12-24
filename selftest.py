import socket, os, time, subprocess, threading, winreg

EXE = r"D:\Others\agent\lan-share\lan_share.exe"
CWD = r"D:\Others\agent\lan-share"

def downloads_dir():
    # FOLDERID_Downloads
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,
                            r"Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders") as k:
            raw, _ = winreg.QueryValueEx(k, "{374DE290-123F-4565-9164-39C4925E467B}")
            return os.path.expandvars(raw)
    except OSError:
        return os.path.join(os.environ["USERPROFILE"], "Downloads")

RECV = downloads_dir()
os.makedirs(RECV, exist_ok=True)
test_file = os.path.join(CWD, "test_payload.bin")
payload = bytes(range(256)) * 400
with open(test_file, "wb") as f: f.write(payload)

got = os.path.join(RECV, "test_payload.bin")
if os.path.exists(got): os.remove(got)
p = subprocess.Popen([EXE], cwd=CWD, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(1.2)
try:
    # GUI receiver <- CLI sender
    r = subprocess.run([EXE, "--send", "127.0.0.1", test_file], cwd=CWD, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=15)
    print("SENDER exit:", r.returncode)
    assert r.returncode == 0
    time.sleep(0.8)
    assert os.path.exists(got), "GUI receiver did not save file to Downloads: " + got
    assert open(got,"rb").read() == payload, "content mismatch"
    print("GUI RECV <- CLI SEND (Downloads): OK")
finally:
    p.kill(); p.wait()
    if os.path.exists(test_file): os.remove(test_file)
    if os.path.exists(got): os.remove(got)

# Python receiver <- CLI sender
srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("0.0.0.0", 52526)); srv.listen(1); srv.settimeout(10)
received = []
def worker():
    c, _ = srv.accept()
    data = b""
    while True:
        chunk = c.recv(65536)
        if not chunk: break
        data += chunk
    c.close()
    received.append(data)
t = threading.Thread(target=worker); t.start()
with open(test_file,"wb") as f: f.write(payload)
r = subprocess.run([EXE, "--send", "127.0.0.1", test_file, "52526"], cwd=CWD, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=15)
t.join(10); srv.close()
assert r.returncode == 0, r.stdout + r.stderr
assert received and received[0].endswith(b"\n\n" + payload), "protocol mismatch"
print("PYTHON RECV <- CLI SEND: OK")
if os.path.exists(test_file): os.remove(test_file)

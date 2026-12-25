"""Runs a main PC and a joining PC as two separate copies and talks to them with a client of its own.

python tools/tunnel-test.py --exe BloodyMirror-Setup.exe --out NEW_FOLDER

Needs Python with the cryptography package. Everything stays on 127.0.0.1. The pointer moves for a moment.
"""
import argparse, ctypes, json, mmap, os, pathlib, shutil, socket, struct, subprocess, time
from ctypes import wintypes
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from peer import H, M, ell, frame, stretch, x25519

PORT = 47655
NAME, PASSWORD = "Test Room", "correct horse battery"
class Client:
    def __init__(self, name=NAME, pw=PASSWORD, role=2):
        self.s = socket.create_connection(("127.0.0.1", PORT), 5); self.s.settimeout(8); self.n = self.r = 0
        n = name.strip().lower().encode(); key = stretch(name, pw)
        self.s.sendall(b"BMR1"); hello = self.get(19); assert hello[:3] == b"BM1"; sid = hello[3:]
        a = os.urandom(32); mine = x25519(a, ell(H(b"BloodyMirror/1 base", key, sid)))
        self.s.sendall(mine + bytes([role, len(n)]) + n)
        theirs = self.get(32); self.refused = theirs[0] if len(theirs) == 1 else 0
        if self.refused: return
        prk = M(H(b"BloodyMirror/1 keys", sid, mine, bytes([role, len(n)]), n, theirs), x25519(a, theirs))
        self.up, self.down, gp, hp = (M(prk, l) for l in (b"guest to main", b"main to guest", b"guest proof", b"main proof"))
        self.s.sendall(gp); got = self.get(32)
        if len(got) == 1: self.refused = got[0]; return
        assert got == hp, "the main PC's proof is wrong"
    def get(self, n):
        b = b""
        while len(b) < n:
            part = self.s.recv(n - len(b))
            if not part: return b
            b += part
        return b
    def sealed(self, m):
        c = ChaCha20Poly1305(self.up).encrypt(struct.pack("<QI", self.n, 0), m, None); self.n += 1
        return struct.pack("<I", len(c)) + c
    def send(self, m): self.s.sendall(self.sealed(m))
    def next(self):
        size = self.get(4)
        if len(size) < 4: return None
        c = self.get(struct.unpack("<I", size)[0]); m = ChaCha20Poly1305(self.down).decrypt(struct.pack("<QI", self.r, 0), c, None); self.r += 1
        return m
    def want(self, kind, secs=10):
        end = time.time() + secs
        while time.time() < end:
            m = self.next()
            assert m is not None, f"closed while waiting for {kind}"
            if m[0] == kind: return m
        raise AssertionError(f"no message {kind}")

class Blob(ctypes.Structure): _fields_ = [("n", wintypes.DWORD), ("p", ctypes.POINTER(ctypes.c_char))]
def protect(b):
    i, o = Blob(len(b), ctypes.create_string_buffer(b, len(b))), Blob()
    assert ctypes.windll.crypt32.CryptProtectData(ctypes.byref(i), None, None, None, None, 1, ctypes.byref(o))
    return ctypes.string_at(o.p, o.n).hex()

def titles(pid):
    found = []; u = ctypes.windll.user32
    def each(h, _):
        p = wintypes.DWORD(); u.GetWindowThreadProcessId(wintypes.HWND(h), ctypes.byref(p))
        if p.value == pid: b = ctypes.create_unicode_buffer(300); u.GetWindowTextW(wintypes.HWND(h), b, 300); found.append(b.value)
        return True
    u.EnumWindows(ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)(each), None); return found
def cursor():
    p = wintypes.POINT(); ctypes.windll.user32.GetCursorPos(ctypes.byref(p)); return p.x, p.y

def main():
    a = argparse.ArgumentParser(); a.add_argument("--exe", required=True); a.add_argument("--out", required=True); a = a.parse_args()
    out = pathlib.Path(a.out).resolve(); out.mkdir(parents=True)
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    procs = {}
    def start(tag, role, address=""):
        d = out / tag; d.mkdir(); shutil.copy(a.exe, d / f"bm-{tag}.exe")
        (d / "settings.json").write_text(json.dumps(dict(role=role, name=NAME, key=protect(stretch(NAME, PASSWORD)), address=address, on=True, port=PORT)))
        procs[tag] = subprocess.Popen([d / f"bm-{tag}.exe", "--engine"], env={**os.environ, "BLOODYMIRROR_TEST": "tunnel" + tag})
    def ok(text): print("ok  ", text, flush=True)
    before = cursor()
    try:
        start("1", "main"); time.sleep(0.5); start("2", "device", "127.0.0.1")
        for _ in range(60):
            try: c = Client(); break
            except OSError: time.sleep(0.25)
        assert not c.refused; ok("right name and password get in")
        for _ in range(20):
            devices = json.loads(c.want(20)[1:])
            if len(devices) == 2: break
        assert len(devices) == 2, devices; ok(f"both PCs are listed, screens {devices[0]['screens']}")
        for bad in (dict(pw="wrong password"), dict(name="Other Room")):
            assert Client(**bad).refused == 1
        ok("a wrong password and a wrong name are refused the same way")
        c.send(b"\x15" + struct.pack("<I", devices[1]["id"]))
        m = c.want(2); w, h, parts = frame(m)
        assert (w, h) == (devices[1]["screens"][0]["w"], devices[1]["screens"][0]["h"]) and sum(p[2]*p[3] for p in parts) == w*h
        (out / "first.jpg").write_bytes(parts[0][4]); ok(f"first picture covers {w} x {h}, {len(m)//1024} KB")
        def ack(m): c.send(b"\x0a" + m[1:5])
        ack(m)
        for fx, fy in ((0.25, 0.25), (0.6, 0.5)):
            c.send(b"\x0b" + struct.pack("<HH", int(fx*65535), int(fy*65535)))
            for _ in range(20):
                time.sleep(0.05); x, y = cursor()
                if abs(x - fx*w) <= 2 and abs(y - fy*h) <= 2: break
            else: raise AssertionError(f"pointer at {x},{y}, wanted {fx*w},{fy*h}")
        ok("the pointer goes where it was sent")
        count = size = 0; delays = []; end = time.time() + 4; t = 0
        while time.time() < end:
            t += 1; c.send(b"\x0b" + struct.pack("<HH", 20000 + t % 40 * 500, 30000)); sent = time.time()
            m = c.want(2); frame(m); ack(m); count += 1; size += len(m); delays.append(time.time() - sent)
        delays.sort(); assert count > 20, count
        ok(f"{count/4:.0f} pictures a second while the pointer moves, {size/count/1024:.0f} KB each, move to picture {delays[len(delays)//2]*1000:.0f} ms")
        # F24 does nothing on its own, so it is safe to press for real.
        c.send(b"\x0e" + struct.pack("<HB", 0x76, 1)); time.sleep(0.4)
        assert ctypes.windll.user32.GetAsyncKeyState(0x87) & 0x8000; ok("a key goes down")
        other = Client(); other.want(20); other.send(b"\x15" + struct.pack("<I", devices[1]["id"]))
        gone = c.want(23); assert gone[1] == 1; other.want(2); time.sleep(0.4)
        assert not ctypes.windll.user32.GetAsyncKeyState(0x87) & 0x8000; ok("a second viewer takes over, and the held key is let go")
        # A PC without screens, as Linux is before somebody allows it, seen in the real viewer.
        d = Client(role=1); info = lambda n: b"\x01" + json.dumps(dict(name="Penguin", screens=[dict(w=16, h=16)] * n)).encode()
        d.send(info(0)); watcher = Client()
        for _ in range(20):
            penguin = [x for x in json.loads(watcher.want(20)[1:]) if x["name"] == "Penguin"]
            if penguin: break
        watcher.s.close()
        procs["view"] = subprocess.Popen([out / "1" / "bm-1.exe", f"--view-{penguin[0]['id']}"], env={**os.environ, "BLOODYMIRROR_TEST": "tunnel1"})
        def titled(text):
            for _ in range(40):
                if any(text in t for t in titles(procs["view"].pid)): return
                time.sleep(0.1)
            raise AssertionError(f"wanted {text!r}, got {titles(procs['view'].pid)}")
        d.want(24); d.send(b"\x03"); titled("Penguin isn't sharing its screen yet")
        d.send(info(1)); titled("Penguin can't show its screen")
        d.send(b"\x02" + struct.pack("<IHHH", 1, 16, 16, 0)); titled("Penguin - "); procs["view"].kill(); d.s.close()
        ok("the viewer says why there is no picture, and stops saying it")
        same = other.sealed(b"\x1e"); other.s.sendall(same + same)
        try:
            while other.next() is not None: pass
        except ConnectionError: pass
        ok("a repeated message ends the connection")
        r = socket.create_connection(("127.0.0.1", PORT), 5); r.settimeout(5); r.sendall(b"GET /ws HTTP/1.1\r\nHost: x\r\nOrigin: http://evil.example\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n")
        assert b"403" in r.recv(100); ok("another website can't connect")
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.settimeout(2)
        tag = H(b"BloodyMirror/1 find:test room")[:16]; u.sendto(b"BMQ1" + tag, ("127.0.0.1", PORT)); assert u.recv(64) == b"BMA1" + tag
        u.sendto(b"BMQ1" + bytes(16), ("127.0.0.1", PORT)); u.settimeout(0.5)
        try: u.recv(64); raise AssertionError("answered to another name")
        except TimeoutError: ok("the search is answered for the right name only")
        for junk in (b"\0"*40, b"BMR1" + b"\xff"*400, b"GET " + b"a"*20000):
            j = socket.create_connection(("127.0.0.1", PORT), 5); j.sendall(junk); j.close()
        c2 = Client(); assert not c2.refused; c2.want(20); ok("junk doesn't bring the main PC down")
        codes = [Client(pw=f"guess number {i}").refused for i in range(7)]
        assert codes[:4] == [1]*4 and codes[-1] == 2, codes; ok(f"guessing is cut off: {codes}")
        c2.send(b"\x1e"); c2.want(30); ok("people already inside aren't affected")
        procs["1"].kill(); time.sleep(1.2)
        try: socket.create_connection(("127.0.0.1", PORT), 1); raise AssertionError("the hub outlived the background copy")
        except OSError: ok("everything stops with the background copy")
        # Closing everything on purpose takes an open viewer along, without it complaining.
        env = {**os.environ, "BLOODYMIRROR_TEST": "tunnel1"}; procs["1"] = subprocess.Popen([out / "1" / "bm-1.exe", "--engine"], env=env)
        for _ in range(60):
            try: c = Client(); break
            except OSError: time.sleep(0.25)
        while not (devices := json.loads(c.want(20)[1:])): pass
        c.s.close(); procs["view"] = subprocess.Popen([out / "1" / "bm-1.exe", f"--view-{devices[0]['id']}"], env=env)
        for _ in range(40):
            if any(" - " in t for t in titles(procs["view"].pid)): break
            time.sleep(0.1)
        block = mmap.mmap(-1, 32768, tagname="Local\\BloodyMirrorBlock Test tunnel1"); worker = struct.unpack_from("<I", block, 4)[0]
        assert worker and ctypes.windll.user32.PostThreadMessageW(worker, 0x8006, 0, 0)
        assert procs["view"].wait(5) == 0 and procs["1"].wait(5) == 0; ok("closing everything takes an open viewer along quietly")
    finally:
        for p in procs.values(): p.kill()
        ctypes.windll.user32.SetCursorPos(*before)
    print("all good")
main()

"""Plays the main PC for a real copy of the Linux program and checks pictures, mouse and keyboard.

python3 linux/test.py PROGRAM OUT_FOLDER x11|kde

x11: needs a DISPLAY, Tk and a U.S. keyboard. kde: needs a running Wayland desktop and wev.
"""
from collections import Counter
import io, json, os, pathlib, re, signal, socket, struct, subprocess, sys, time
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "tools"))
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from PIL import Image
from peer import H, M, ell, frame, stretch, x25519

program, out, kind = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve(), sys.argv[3]
NAME, PASSWORD, PORT = "Test Room", "correct horse battery", 47655
out.mkdir(parents=True, exist_ok=True)
env = {**os.environ, "XDG_CONFIG_HOME": str(out / "config"), "BLOODYMIRROR_TEST": "ci", "BLOODYMIRROR_LOG": str(out / "sharing.txt")}
(out / "config").mkdir(exist_ok=True)
def ok(t): print("ok  ", t, flush=True)
def run(*a, text=None): return subprocess.run([program, *a], env=env, input=text, capture_output=True, text=True, timeout=30)

class Device:
    """The main PC's end of one connection."""
    def __init__(self, server):
        self.s, _ = server.accept(); self.s.settimeout(20); self.n = self.r = 0; self.refused = False
        assert self.get(4) == b"BMR1"; sid = os.urandom(16); self.s.sendall(b"BM1" + sid)
        theirs, (role, n) = self.get(32), self.get(2); name = self.get(n); assert role == 1 and name == NAME.lower().encode(), name
        key = stretch(NAME, PASSWORD); b = os.urandom(32); mine = x25519(b, ell(H(b"BloodyMirror/1 base", key, sid))); self.s.sendall(mine)
        prk = M(H(b"BloodyMirror/1 keys", sid, theirs, bytes([role, n]), name, mine), x25519(b, theirs))
        self.up, self.down, gp, hp = (M(prk, l) for l in (b"guest to main", b"main to guest", b"guest proof", b"main proof"))
        if self.get(32) != gp: self.refused = True; self.s.sendall(b"\x01"); self.s.close(); return
        self.s.sendall(hp)
    def get(self, n):
        b = b""
        while len(b) < n:
            part = self.s.recv(n - len(b)); assert part, "it hung up"; b += part
        return b
    def send(self, m):
        c = ChaCha20Poly1305(self.down).encrypt(struct.pack("<QI", self.n, 0), m, None); self.n += 1; self.s.sendall(struct.pack("<I", len(c)) + c)
    def next(self):
        m = ChaCha20Poly1305(self.up).decrypt(struct.pack("<QI", self.r, 0), self.get(struct.unpack("<I", self.get(4))[0]), None); self.r += 1
        if m[0] == 30: self.send(b"\x1e")
        return m
    def want(self, code, secs=30):
        end = time.time() + secs
        while time.time() < end:
            m = self.next()
            if m[0] == code: return m
        raise AssertionError(f"no message {code}")

picture = None
def paint(m):
    global picture
    w, h, parts = frame(m)
    if picture is None or picture.size != (w, h): picture = Image.new("RGB", (w, h), (255, 0, 255))
    for x, y, tw, th, j in parts:
        i = Image.open(io.BytesIO(j)); assert i.size == (tw, th); picture.paste(i.convert("RGB"), (x, y))
    return sum(p[2] * p[3] for p in parts) == w * h
def settle(d, secs=2.0):
    """Takes pictures for a while, like a viewer does."""
    d.s.settimeout(0.25); end = time.time() + secs; n = 0
    while time.time() < end:
        try: head = d.s.recv(1, socket.MSG_PEEK)
        except TimeoutError: d.send(b"\x1e"); continue
        d.s.settimeout(20); m = d.next(); d.s.settimeout(0.25)
        if m[0] == 2: paint(m); d.send(b"\x0a" + m[1:5]); n += 1
    d.s.settimeout(20); return n
def key(d, scan):
    for down in (1, 0): d.send(b"\x0e" + struct.pack("<HB", scan, down)); time.sleep(0.05)
def point(d, x, y): w, h = picture.size; d.send(b"\x0b" + struct.pack("<HH", round(x * 65535 / (w - 1)), round(y * 65535 / (h - 1))))
def click(d, b=0):
    for down in (1, 0): d.send(bytes([12, b, down])); time.sleep(0.05)

TK = r'''
import tkinter as tk
r = tk.Tk(); r.overrideredirect(True); r.geometry("900x600+0+0"); r.configure(bg="#20c040")
def log(*a): print(*a, flush=True)
e = tk.Entry(r, font=("DejaVu Sans", 20)); e.place(x=100, y=300, width=600, height=60)
r.bind("<Button>", lambda v: log("button", v.num, v.x_root, v.y_root)); r.bind("<Motion>", lambda v: log("at", v.x_root, v.y_root))
r.bind("<KeyPress>", lambda v: log("down", v.keysym)); r.bind("<KeyRelease>", lambda v: log("up", v.keysym))
def say(): log("text", ascii(e.get())); r.after(200, say)
say(); e.focus_force(); r.mainloop()
'''
server = socket.create_server(("127.0.0.1", PORT)); server.settimeout(30)
log = open(out / "events.txt", "w+"); procs = []
def events(): log.flush(); return (out / "events.txt").read_text(errors="replace")
def until(what, secs=6):
    end = time.time() + secs
    while time.time() < end:
        if re.search(what, events()): return True
        settle(d, 0.2)
    raise AssertionError(f"never saw {what!r} in:\n{events()[-1500:]}")
try:
    if kind == "x11": procs.append(subprocess.Popen([sys.executable, "-c", TK], stdout=log))
    else: procs.append(subprocess.Popen(["stdbuf", "-oL", "wev"], stdout=log, stderr=subprocess.STDOUT))
    time.sleep(3)
    r = run("--join", NAME, f"127.0.0.1:{PORT}", text="wrong password\n"); assert r.returncode == 0, r
    assert Device(server).refused; time.sleep(1)
    s = run("--status").stderr; assert "Wrong name or password" in s, s; ok("a wrong password is refused, and the program says so")
    run("--join", NAME, f"127.0.0.1:{PORT}", text=PASSWORD + "\n"); d = Device(server); assert not d.refused; ok("the right one gets in")
    end = time.time() + 40; info = json.loads(d.want(1)[1:])
    while not info["screens"]:
        assert time.time() < end and "refused" not in (said := run("--status").stderr), said
        info = json.loads(d.want(1)[1:])
    ok(f"it offers {info}"); d.send(b"\x18" + b"a test")
    m = d.want(2); assert paint(m), "the first picture has holes"; d.send(b"\x0a" + m[1:5]); settle(d)
    picture.save(out / "first.png"); w, h = picture.size; assert (w, h) == (info["screens"][0]["w"], info["screens"][0]["h"])
    colours = len(picture.resize((64, 36)).getcolors(99999)); assert colours > 3, "the picture is empty"; ok(f"first picture is {w} x {h}")
    if kind == "x11":
        r_, g_, b_ = picture.getpixel((800, 100)); assert abs(r_ - 0x20) < 12 and abs(g_ - 0xc0) < 12 and abs(b_ - 0x40) < 12, (r_, g_, b_); ok("its colours are right")
        point(d, 333, 222); until(r"at 333 222"); point(d, 200, 330); click(d); until(r"button 1 200 330"); click(d, 2); until(r"button 3 200 330"); ok("the mouse goes where it was sent, and clicks")
        d.send(b"\x0d" + struct.pack("<hh", 120, 0)); until(r"button 4 "); d.send(b"\x0d" + struct.pack("<hh", -120, 0)); until(r"button 5 "); ok("the wheel turns the right way")
        d.send(b"\x0e" + struct.pack("<HB", 42, 1)); key(d, 30); d.send(b"\x0e" + struct.pack("<HB", 42, 0)); key(d, 48); until(r"text 'Ab'"); key(d, 0x14b); until("down Left"); ok("keys work, also with Shift")
        key(d, 0x14f); d.send(b"\x0f" + "é€ß ok".encode()); until(re.escape(ascii("Abé€ß ok"))); ok("text in other alphabets arrives")
        settle(d); before = picture.crop((100, 300, 700, 360)); d.send(b"\x0f" + b"more"); settle(d); assert picture.crop((100, 300, 700, 360)).tobytes() != before.tobytes(); ok("the picture follows what changes")
        d.send(b"\x0e" + struct.pack("<HB", 29, 1)); until("down Control_L"); d.send(b"\x19"); until("up Control_L", 3); d.send(b"\x18" + b"a test"); ok("a held key is let go when watching stops")
    else:
        point(d, w // 2, h // 2); time.sleep(0.5); point(d, w // 2 + 40, h // 2 + 30); until(r"wl_pointer.*motion"); click(d); until(r"button: \d+ \(left\)|button: 272"); ok("the mouse moves and clicks")
        d.send(b"\x0d" + struct.pack("<hh", -120, 0)); until(r"axis"); ok("the wheel turns")
        key(d, 30); until(r"sym: a "); ok("keys work"); d.send(b"\x0f" + "z€".encode()); until(r"sym: z "); ok("typed text arrives")
    settle(d, 1); picture.save(out / "last.png")
    start = time.time(); n = 0
    for i in range(20): point(d, 300 + i * 10, 200); n += settle(d, 0.1)
    ok(f"{n / (time.time() - start):.0f} pictures a second while the pointer moves")
    s = run("--status").stderr; assert "Connected to Test Room" in s, s
    # Its own window, seen through itself.
    window = subprocess.Popen([program], env=env, stderr=open(out / "window.txt", "w")); procs.append(window); settle(d, 6); picture.save(out / "window.png")
    assert window.poll() is None, (window.returncode, (out / "window.txt").read_text())
    dark = sum(n for n, c in picture.getcolors(1 << 24) if max(abs(c[0] - 15), abs(c[1] - 15), abs(c[2] - 17)) < 4); assert dark > 150000, dark; ok("the window opens and stays open")
    if kind == "kde":
        # Its X, clicked the way a viewer would. It asks first, then ends the sharing copy as well.
        def spots(rgb, near): return [(i % w, i // w) for i, c in enumerate(picture.getdata()) if max(abs(a - b) for a, b in zip(c, rgb)) < near]
        def ends():
            try:
                while True: d.next()
            except (AssertionError, ConnectionError, OSError): pass
        paper = spots((15, 15, 17), 4); columns, rows = Counter(x for x, _ in paper), Counter(y for _, y in paper)
        # Only whole columns and rows of it: an old pointer leaves a few dots behind.
        right, top = max(x for x in columns if columns[x] > 200), min(y for y in rows if rows[y] > 300)
        point(d, right - 14, top - 14); settle(d, 1); click(d); settle(d, 3); picture.save(out / "closing.png")
        assert window.poll() is None; red = spots((0xE5, 0x48, 0x4D), 25); assert len(red) > 500, len(red); ok("its X asks before it closes anything")
        point(d, sum(x for x, _ in red) // len(red), sum(y for _, y in red) // len(red)); settle(d, 1); click(d); ends()
        assert window.wait(10) == 0; time.sleep(1); s = run("--status").stderr; assert "Not running" in s, s; ok("closing it ends the sharing copy too")
        procs.append(subprocess.Popen([program], env=env, stderr=subprocess.DEVNULL)); d = Device(server); assert not d.refused; ok("opening it again reconnects")
    run("--stop")
    try:
        while True: d.next()
    except (AssertionError, ConnectionError, OSError): pass
    time.sleep(1); assert "Not connected" in run("--status").stderr; ok("it stops when told to")
    print("all good")
finally:
    (out / "status.txt").write_text(run("--status").stderr); run("--stop")
    for p in procs: p.kill()

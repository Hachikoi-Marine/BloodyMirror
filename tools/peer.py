"""The login's arithmetic and the picture format, written apart from the Blood code to check it against."""
import hashlib, hmac, struct

P = 2**255 - 19; A = 486662
def ell(r):
    r = int.from_bytes(r, "little") & (2**255 - 1); v = -A * pow(1 + 2*r*r, -1, P) % P
    return ((-A - v) % P if pow(v**3 + A*v*v + v, (P-1)//2, P) == P-1 else v).to_bytes(32, "little")
def x25519(k, u):
    k = bytearray(k); k[0] &= 248; k[31] = k[31] & 127 | 64; k = int.from_bytes(k, "little"); u = int.from_bytes(u, "little") & (2**255 - 1)
    x2, z2, x3, z3 = 1, 0, u, 1
    for t in range(254, -1, -1):
        b = k >> t & 1
        if b: x2, x3, z2, z3 = x3, x2, z3, z2
        a, d = x2 + z2, x2 - z2; aa, dd = a*a, d*d; e = aa - dd; da, cb = (x3 - z3)*a, (x3 + z3)*d
        x3, z3, x2, z2 = (da + cb)**2 % P, u*(da - cb)**2 % P, aa*dd % P, e*(aa + 121665*e) % P
        if b: x2, x3, z2, z3 = x3, x2, z3, z2
    return (x2 * pow(z2, P-2, P) % P).to_bytes(32, "little")
H = lambda *a: hashlib.sha256(b"".join(a)).digest()
M = lambda k, m: hmac.new(k, m, "sha256").digest()
def stretch(name, pw): return hashlib.pbkdf2_hmac("sha256", pw.encode(), b"BloodyMirror/1:" + name.strip().lower().encode(), 100000, 32)

def frame(m):
    w, h, n = struct.unpack_from("<HHH", m, 5); at = 11; parts = []
    for _ in range(n):
        x, y, tw, th, size = struct.unpack_from("<HHHHI", m, at); at += 12
        j = m[at:at+size]; at += size
        assert j[:2] == b"\xff\xd8" and j[-2:] == b"\xff\xd9" and x + tw <= w and y + th <= h
        parts.append((x, y, tw, th, j))
    assert at == len(m)
    return w, h, parts

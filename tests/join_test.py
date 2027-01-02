#!/usr/bin/env python3
"""core/join.c, built for the PC: the messages, broken ones too, and the addresses."""
import ctypes as C, os, random, struct, subprocess, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tests"))
from phone import one, pb, unpb  # noqa: E402
OUT = os.path.join(HERE, "build", "host"); os.makedirs(OUT, exist_ok=True)
dll = os.path.join(OUT, "join.dll" if os.name == "nt" else "join.so")
names = "join_put join_next join_start join_network join_pong join_status mac_text mac_read".split()
open(os.path.join(OUT, "join.def"), "w").write("EXPORTS\n" + "\n".join(names) + "\n")
subprocess.check_call([sys.executable, "-m", "ziglang", "cc", "-shared", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fsanitize-trap=undefined", "-I", os.path.join(HERE, "core"), "-o", dll,
                       os.path.join(HERE, "core", "join.c"), os.path.join(HERE, "core", "util.c")] + ([os.path.join(OUT, "join.def")] if os.name == "nt" else ["-fPIC"]))
j = C.CDLL(dll)
bad = 0


def check(what, ok, detail=""):
    global bad
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else "  %r" % (detail,)))
    bad |= not ok


class Stream(C.Structure): _fields_ = [("b", C.c_ubyte * 2056), ("n", C.c_uint32)]


def read(chunks):
    s, out = Stream(), []
    t, n, body = C.c_int(), C.c_uint32(), C.create_string_buffer(1024)
    for c in chunks:
        if not j.join_put(C.byref(s), c, len(c)): return out, False
        while j.join_next(C.byref(s), C.byref(t), body, C.byref(n)): out.append((t.value, body.raw[:n.value]))
    return out, True


b = C.create_string_buffer(1100)
n = j.join_start(b, 1100, b"198.18.34.1", 5288); m = b.raw[:n]
check("where the app listens", struct.unpack(">HH", m[:4]) == (n - 4, 1) and m[4:] == pb((1, b"198.18.34.1"), (2, 5288)), m)
mac = bytes.fromhex("0010021a2bff")
n = j.join_network(b, 1100, b"A car", b"a password", mac); m = b.raw[:n]
check("the network: name, password, address in capitals, WPA2, on only when needed", struct.unpack(">HH", m[:4]) == (n - 4, 3) and m[4:] == pb((1, b"A car"), (2, b"a password"), (3, b"00:10:02:1A:2B:FF"), (4, 8), (5, 1)), m)
n0 = j.join_network(b, 1100, b"A car", b"a password", None); m = b.raw[:n0]
check("the network without an address: that field is left out, the rest is the same", struct.unpack(">HH", m[:4]) == (n0 - 4, 3) and m[4:] == pb((1, b"A car"), (2, b"a password"), (4, 8), (5, 1)), m)
check("a message that does not fit is not made", all(j.join_network(b, k, b"A car", b"a password", mac) == 0 for k in range(-1, n)) and j.join_start(b, 9, b"198.18.34.1", 5288) == 0)
n = j.join_pong(b, 1100, pb((1, 1766800000123)), 7); check("a ping goes back as it came", b.raw[:n] == struct.pack(">HH", 7, 9) + pb((1, 1766800000123)))
for v in (0, 1, -1, -3, -11): e = pb((1, v & (1 << 64) - 1)); check("status %d" % v, j.join_status(e, len(e), 1) == v)
check("no status is a good one", j.join_status(b"", 0, 1) == 0)
rnd = random.Random(1)
want = [(rnd.randrange(1, 12), rnd.randbytes(rnd.choice((0, 1, 40, 1024)))) for _ in range(300)]
wire = b"".join(struct.pack(">HH", len(x), t) + x for t, x in want); cut = []
while wire: k = rnd.choice((1, 2, 3, 7, 500, 990)); cut.append(wire[:k]); wire = wire[k:]
check("300 messages in pieces of any size", read(cut) == (want, True))
check("a length no phone sends ends it", read([b"\xff\xff\0\1"])[1] is False)
for _ in range(20000): read([rnd.randbytes(rnd.randrange(0, 60)) for _ in range(3)])
check("20000 times nonsense: nothing breaks", True)
o = C.create_string_buffer(18); j.mac_text(o, mac); check("an address is written", o.value == b"00:10:02:1A:2B:FF")
def address(t): o = C.create_string_buffer(6); return j.mac_read(o, t, len(t)) and o.raw
check("an address is read, however it is written", all(address(t) == mac for t in (b"00:10:02:1A:2B:FF", b"0010021a2bff", b"00-10-02-1a-2B-ff")))
check("what is none is not", not any(address(t) for t in (b"", b"00:10:02:1A:2B", b"0010021a2bff0", b"00:10:02:1A:2B:FG", b"0:010:02:1A:2B:FF", b"01:10:02:1A:2B:FF", b"000000000000", b":0010021a2bff")))
sys.exit(bad)

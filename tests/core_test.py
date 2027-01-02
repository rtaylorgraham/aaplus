#!/usr/bin/env python3
"""The protocol core, built for the PC, against the stand-in phone (phone.py). Run by tests/run.py."""
import ctypes as C
import glob
import hashlib
import os
import random
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tests"))
from phone import Phone, certificates, one, pb, unpb  # noqa: E402

OUT = os.path.join(HERE, "build", "host")
VERBOSE = "-v" in sys.argv


def build():
    from concurrent.futures import ThreadPoolExecutor
    os.makedirs(OUT, exist_ok=True)
    br = os.path.join(HERE, "third_party", "bearssl")
    inc = ["-I", os.path.join(HERE, "core"), "-I", os.path.join(br, "inc"), "-I", os.path.join(br, "src")]
    zig = [sys.executable, "-m", "ziglang"]
    newest = max(os.path.getmtime(f) for f in glob.glob(os.path.join(HERE, "core", "*.h")))
    jobs = [(f, ["-O2", "-w"], 0) for f in glob.glob(os.path.join(br, "src", "**", "*.c"), recursive=True)] + \
           [(f, ["-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fsanitize-trap=undefined"], newest) for f in glob.glob(os.path.join(HERE, "core", "*.c"))]
    objs, todo = [], []
    for f, fl, dep in jobs:
        o = os.path.join(OUT, os.path.basename(f)[:-2] + ".o"); objs.append(o)
        if not os.path.isfile(o) or os.path.getmtime(o) < max(dep, os.path.getmtime(f)):
            todo.append(zig + ["cc", "-c", "-mcpu=baseline"] + ([] if os.name == "nt" else ["-fPIC"]) + fl + inc + [f, "-o", o])
    with ThreadPoolExecutor(min(8, os.cpu_count() or 4)) as pool:
        if any(pool.map(subprocess.call, todo)): sys.exit("the core does not compile")
    dll = os.path.join(OUT, "core.dll")
    rsp = os.path.join(OUT, "link.rsp")
    open(rsp, "w").write("\n".join('"%s"' % o.replace("\\", "/") for o in objs))
    names = "aa_new aa_identity aa_calls aa_start aa_feed aa_next_out aa_tick aa_bye aa_drop aa_stage_of aa_touch aa_key aa_voice aa_map aa_map_again aa_map_done aa_video_focus aa_video_done aa_audio_focus aa_driving aa_night aa_location aa_mic id_make pb_text aac_size aac_init aac_reset aac_push aac_trouble fingers_reset fingers_sample fingers_tick fingers_let_go fingers_down fingers_counted"
    d = os.path.join(OUT, "core.def")
    open(d, "w").write("EXPORTS\n" + "\n".join(names.split()) + "\n")
    subprocess.check_call(zig + ["cc", "-shared", "-o", dll, "@" + rsp] + ([d] if os.name == "nt" else []))
    return dll


class Host(C.Structure):
    LOG, EVENT = C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.c_char_p), C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.c_int, C.c_int, C.c_char_p)
    VIDEO = C.CFUNCTYPE(None, C.c_void_p, C.POINTER(C.c_ubyte), C.c_uint32, C.c_uint32, C.c_int)
    AUDIO = C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.POINTER(C.c_ubyte), C.c_uint32)
    COVER = C.CFUNCTYPE(None, C.c_void_p, C.POINTER(C.c_ubyte), C.c_uint32)
    MAP = VIDEO
    WAKE, MS = C.CFUNCTYPE(None, C.c_void_p), C.CFUNCTYPE(C.c_uint32, C.c_void_p)
    _fields_ = [("ctx", C.c_void_p), ("log", LOG), ("event", EVENT), ("video", VIDEO), ("audio", AUDIO), ("wake", WAKE), ("ms", MS), ("cover", COVER), ("map", MAP), ("turn_picture", COVER), ("aac", COVER)]


class Config(C.Structure):
    _fields_ = [(n, C.c_int) for n in "width height fps margin_w margin_h dpi touch_w touch_h unacked rhd mic hide_clock map_dpi map_w map_pic_w map_pic_h map_no_card map_beside map_ahead map_theme map_edge_x map_edge_top map_edge_y map_touch silence aac sound_ahead location turn_pictures touch_micros ui_theme".split()] + \
               [("bluetooth", C.c_char * 20), ("bluetooth_waits", C.c_int), ("protocol", C.c_int), ("name", C.c_char * 40), ("version", C.c_char * 24), ("seed", C.c_ubyte * 32), ("wifi_address", C.c_char * 20), ("wifi_name", C.c_char * 36), ("wifi_key", C.c_char * 68), ("wifi_channel", C.c_int)]


class Point(C.Structure):
    _fields_ = [("id", C.c_int), ("x", C.c_int), ("y", C.c_int)]


VERSION, TLS, AUTH, DISCOVERY, CHANNELS, RUNNING, ENDED, FAILED = range(1, 9)
crt = C.CDLL("msvcrt" if os.name == "nt" else None)
crt.calloc.restype = C.c_void_p
crt.calloc.argtypes = [C.c_size_t, C.c_size_t]
crt.free.argtypes = [C.c_void_p]
ALLOC = C.CFUNCTYPE(C.c_void_p, C.c_size_t)(lambda n: crt.calloc(1, n))
FREE = C.CFUNCTYPE(None, C.c_void_p)(lambda p: crt.free(p))


class Unit:
    """the head unit: the core with everything around it"""
    def __init__(self, dll):
        L = self.L = C.CDLL(dll)
        L.aa_new.restype = C.c_void_p
        for n in ("aa_identity", "aa_start", "aa_feed", "aa_next_out", "aa_tick", "aa_bye", "aa_drop", "aa_stage_of", "aa_touch", "aa_key", "aa_video_focus",
                  "aa_video_done", "aa_audio_focus", "aa_driving", "aa_night", "aa_calls", "aa_mic"):
            getattr(L, n).argtypes = None
        self.now, self.lines, self.events, self.video, self.audio, self.covers, self.turn_pictures = 5000, [], [], [], {0: b"", 1: b"", 2: b""}, [], []
        self.maps, self.aac = [], b""

        def log(_, level, t):
            self.lines.append(t.decode("latin-1"))
            if VERBOSE: print("   %7d %s" % (self.now, self.lines[-1]))
        self.host = Host(None, Host.LOG(log), Host.EVENT(lambda _, e, a, b, t: self.events.append((e, a, b, t.decode("latin-1")))),
                         Host.VIDEO(lambda _, p, n, ts, c: self.video.append((C.string_at(p, n), ts, c))),
                         Host.AUDIO(lambda _, s, p, n: self.audio.__setitem__(s, self.audio[s] + C.string_at(p, n))), Host.WAKE(lambda _: None), Host.MS(lambda _: self.now),
                         Host.COVER(lambda _, p, n: self.covers.append(C.string_at(p, n) if n else b"")),
                         Host.MAP(lambda _, p, n, ts, c: self.maps.append((C.string_at(p, n), ts, c))), Host.COVER(lambda _, p, n: self.turn_pictures.append(C.string_at(p, n) if n else b"")), Host.COVER(lambda _, p, n: setattr(self, "aac", self.aac + C.string_at(p, n))))
        self.s = C.c_void_p(L.aa_new(C.byref(self.host), ALLOC, FREE))
        self.outbuf = C.create_string_buffer(0x4000)

    def __getattr__(self, n): return lambda *a: getattr(self.L, "aa_" + n)(self.s, *a)
    stage = property(lambda self: self.L.aa_stage_of(self.s))

    def config(self, **k):
        c = dict(width=1280, height=720, fps=30, margin_w=652, margin_h=0, dpi=134, touch_w=628, touch_h=720, unacked=4, mic=1, protocol=1, silence=10000, name=b"AAProdigy", version=b"0.1")
        c.update(k)
        return Config(seed=(C.c_ubyte * 32)(*random.randbytes(32)), **c)

    def out(self):
        n = self.L.aa_next_out(self.s, self.outbuf, 0x4000)
        return self.outbuf.raw[:n]


rnd = random.Random(5)


def talk(u, p, chop=False, ms=0):
    """lets both speak until neither has anything to say"""
    end = u.now + ms
    while True:
        busy = False
        while True:
            d = u.out()
            if not d: break
            p.feed(d); busy = True
        if p.out:
            d, p.out, busy = p.out, b"", True
            while d:
                n = rnd.randint(1, 700) if chop else 16384
                u.feed(d[:n], len(d[:n])); d = d[n:]
        if not busy:
            if u.now >= end: return
            u.now += 100
            u.tick()


fails = []


def check(what, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (detail,)))
    if not ok: fails.append(what)


def fingers(L):
    """core/fingers.c: what the screen reports, put right before the phone hears of it. A screen 768 wide: found again within 80, a jump from 120"""
    class Seen(C.Structure): _fields_ = [("id", C.c_uint), ("x", C.c_int), ("y", C.c_int)]
    class Told(C.Structure): _fields_ = [("id", C.c_int), ("x", C.c_int), ("y", C.c_int)]
    class Count(C.Structure): _fields_ = [(n, C.c_uint) for n in "samples moves crossed mirrored found_again jumps left_out".split()]
    TELL = C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.c_int, C.POINTER(Told), C.c_int)
    L.fingers_counted.restype = C.POINTER(Count)
    got = []
    tell = TELL(lambda _, action, which, all_, n: got.append((action, which, [(all_[i].id, all_[i].x, all_[i].y) for i in range(n)])))
    def see(now, *contacts): arr = (Seen * max(1, len(contacts)))(*[Seen(*c) for c in contacts]); L.fingers_sample(arr, len(contacts), now, tell, None)
    def take(): r = list(got); got.clear(); return r
    counted = lambda: {n: getattr(L.fingers_counted().contents, n) for n, _ in Count._fields_}
    DOWN, UP, MOVE, MORE, ONE_UP = 0, 1, 2, 5, 6

    L.fingers_reset(768); see(100, (7, 300, 400)); see(107, (7, 360, 400)); see(114, (7, 360, 400)); see(121)
    check("one finger: down, a move when it moves, none when it stays", take() == [(DOWN, 0, [(0, 300, 400)]), (MOVE, 0, [(0, 360, 400)])] and L.fingers_down() == 1, got)
    L.fingers_tick(121 + 79, tell, None); a = take(); L.fingers_tick(121 + 80, tell, None)
    check("it is let go after a drag: the phone hears it 80 ms later, at the place it was last", a == [] and take() == [(UP, 0, [(0, 360, 400)])] and L.fingers_down() == 0, (a, got))

    L.fingers_reset(768); see(0, (1, 200, 500)); see(7, (1, 200, 500), (2, 500, 300)); see(14, (1, 196, 504), (2, 504, 296)); t = take()
    check("two fingers: the second is one more, and each move is told for its own finger", t == [(DOWN, 0, [(0, 200, 500)]), (MORE, 1, [(0, 200, 500), (1, 500, 300)]),
          (MOVE, 0, [(0, 196, 504), (1, 504, 296)]), (MOVE, 1, [(0, 196, 504), (1, 504, 296)])], t)
    see(21, (1, 196, 296), (2, 504, 504)); see(28, (1, 192, 300), (2, 508, 500)); t = take()            # the screen gives each finger the other's height, and goes on like that
    check("an axis exchanged between them is put back: the twist is not mirrored", [m[2] for m in t][-1] == [(0, 192, 500), (1, 508, 300)] and all(abs(m[2][0][2] - 502) < 12 for m in t) and counted()["mirrored"] == 2, (t, counted()))
    see(35, (2, 190, 498), (1, 510, 302)); t = take()                                                 # and now the numbers the other way round
    check("their numbers crossed: each stays where it was", [m[2] for m in t][-1] == [(0, 190, 498), (1, 510, 302)] and counted()["crossed"] == 1, (t, counted()))
    see(42, (2, 190, 498)); see(49, (2, 190, 498), (9, 515, 305)); t = take()                           # one is let go by the screen and comes back under a new number
    check("a finger found again under a new number: no up, no down, the gesture goes on", t == [(MOVE, 1, [(0, 190, 498), (1, 515, 305)])] and counted()["found_again"] == 1, (t, counted()))
    see(56, (2, 190, 498), (9, 215, 505)); a = take(); see(63, (2, 190, 498), (9, 517, 305)); b = take()
    check("a jump right across in one report is held back", a == [] and b == [(MOVE, 1, [(0, 190, 498), (1, 517, 305)])] and counted()["jumps"] == 1, (a, b))
    for i in range(3): see(70 + 7 * i, (2, 190, 498), (9, 215, 505))
    check("but it is believed when the screen says so three times", take() == [(MOVE, 1, [(0, 190, 498), (1, 215, 505)])], got)
    see(100, (2, 190, 498), (9, 215, 505), (4, 600, 100)); check("a third finger is left out", take() == [] and L.fingers_down() == 2 and counted()["left_out"] == 1, got)
    see(107, (9, 215, 505)); see(107 + 80, (9, 215, 505)); t = take()
    check("one of two is let go: one of them up, the other stays", t == [(ONE_UP, 0, [(0, 190, 498), (1, 215, 505)])] and L.fingers_down() == 1, t)
    see(300, (9, 215, 505)); see(307, (9, 600, 100)); check("one finger alone may be as quick as it likes", take() == [(MOVE, 0, [(1, 600, 100)])], got); see(314, (9, 215, 505)); take()
    L.fingers_let_go(tell, None); check("all let go at once, when the picture goes", take() == [(UP, 0, [(1, 215, 505)])] and L.fingers_down() == 0, got)

    L.fingers_reset(768); see(0, (3, 100, 100)); see(7); t = take(); check("a tap is up at once", t == [(DOWN, 0, [(0, 100, 100)]), (UP, 0, [(0, 100, 100)])], t)
    L.fingers_reset(768); see(0, (3, 100, 100)); see(7, (3, 160, 100)); see(14); see(40, (5, 600, 800)); t = [m for m in take() if m[0] != MOVE]; L.fingers_tick(200, tell, None)
    check("a swipe, and at once a finger far away: the first is up before the second is down, never two fingers", t == [(DOWN, 0, [(0, 100, 100)]), (UP, 0, [(0, 160, 100)]), (DOWN, 0, [(0, 600, 800)])] and take() == [], (t, got))
    see(207, (5, 600, 800)); see(214); L.fingers_tick(300, tell, None); check("and the second goes up in its turn", take() == [(UP, 0, [(0, 600, 800)])], got)
    L.fingers_reset(768); see(0, (3, 100, 100)); see(30); see(70, (4, 103, 99)); see(100); L.fingers_tick(190, tell, None); t = take()
    check("a quick double tap stays two taps", [m[0] for m in t] == [DOWN, UP, DOWN, UP], t)
    L.fingers_reset(768); see(0, (3, 100, 100)); see(7, (3, 180, 100)); see(14); see(28, (4, 190, 101)); t = take()
    check("but a finger that was dragging and is found again under a new number goes on dragging", [m[0] for m in t] == [DOWN, MOVE, MOVE] and t[-1][2] == [(0, 190, 101)], t)
    L.fingers_reset(1920); see(0, (1, 500, 500)); see(7, (1, 620, 500)); see(14); see(21, (8, 810, 500)); L.fingers_tick(22, tell, None)
    check("on a wider area the distances are wider: 190 of 1920 is still the same finger", [m[0] for m in take()] == [DOWN, MOVE, MOVE], got)
    import random as rnd_; rnd_.seed(5); L.fingers_reset(768); down = 0; ok = True
    for i in range(30000):
        see(i * 7, *[(rnd_.randint(0, 5), rnd_.randint(-50, 900), rnd_.randint(-50, 1100)) for _ in range(rnd_.randint(0, 12))])
        for action, which, pts in take():
            down += action in (DOWN, MORE); down -= action in (UP, ONE_UP)
            ok = ok and 0 <= which < len(pts) <= 2 and len({p[0] for p in pts}) == len(pts) and (len(pts) == down + (action in (UP, ONE_UP)))
    L.fingers_let_go(tell, None); [(down := down - 1) for m in take()]
    check("30000 reports of nonsense: never more than two, every down has its up", ok and down == 0 and L.fingers_down() == 0, (ok, down))


def main():
    dll = build()
    certs = certificates(os.path.join(OUT, "certs"))
    read = lambda n: open(os.path.join(certs, n), "rb").read()
    phone = lambda **k: Phone(os.path.join(certs, "phone.pem"), os.path.join(certs, "phone.key"), **k)
    L = C.CDLL(dll)

    # ---- the identity made by the app ----
    cert, key = C.create_string_buffer(4096), C.create_string_buffer(4096)
    check("an identity can be made", L.id_make(bytes(range(32)), b"AAProdigy test", cert, 4096, key, 4096) == 0)
    own = os.path.join(OUT, "own.pem"); open(own, "wb").write(cert.value); open(os.path.join(OUT, "own.key"), "wb").write(key.value)
    import ssl
    try:
        c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(own, os.path.join(OUT, "own.key")); d = ssl._ssl._test_decode_cert(own)
        check("OpenSSL reads it, and the key belongs to it", d["subject"] == d["issuer"] and d["notAfter"].endswith("2049 GMT"), d)
    except Exception as e: check("OpenSSL reads it", False, e)

    u = Unit(dll)
    ident = lambda c, k: u.identity(c, len(c), k, len(k))
    check("a key of another certificate is refused", ident(read("unit.pem"), read("other.key")) == -1, u.lines[-1:])
    check("so is a file that is none", ident(b"hello", b"") == -1, u.lines[-1:])
    check("PEM files with Windows line ends are read", ident(read("unit.pem").replace(b"\n", b"\r\n"), read("unit.key").replace(b"\n", b"\r\n")) == 0, u.lines[-1:])

    log = " ".join(u.lines)
    check("a certificate whose dates have a time zone is read", ident(read("unit-zone.pem"), read("unit.key")) == 0, u.lines[-1:])
    check("a wrong key for it is still refused", ident(read("unit-zone.pem"), read("other.key")) == -1, u.lines[-1:])
    for cut in (30, 200, 500):                             # damaged ones must only be refused
        import base64
        d = bytearray(base64.b64decode("".join(read("unit-zone.pem").decode().split("-----")[2].split()))); d[cut:cut + 3] = b"\xff\x30\x82"
        ident(b"-----BEGIN CERTIFICATE-----\n" + base64.encodebytes(bytes(d)) + b"-----END CERTIFICATE-----\n", read("unit.key"))
    check("damaged ones do no harm", True)

    # ---- phones that do not go on ----
    ident(cert.value, key.value)
    p = phone(trusts=os.path.join(certs, "authority.pem"))
    u.start(C.byref(u.config())); talk(u, p)
    check("a phone that does not know who signed our certificate ends it, and the log says so",
          u.stage == FAILED and "alert" in u.events[-1][3] and "unknown authority" in u.events[-1][3] and any("ours is sent" in x for x in u.lines), (u.stage, u.events[-1:], p.stage))
    p = phone(); p.silent = True
    u.start(C.byref(u.config())); talk(u, p, ms=30000)
    check("a phone that does not answer is greeted twice, then given up", u.stage == FAILED and [m[:3] for m in p.log] == [(0, False, 1)] * 2 and "no answer" in u.events[-1][3], p.log)
    u.start(C.byref(u.config())); u.feed(b"\x01\x0b\x00\x04abcd", 8)
    check("another program's encrypted frames are noticed", any("another program" in x for x in u.lines[-3:]), u.lines[-3:])
    u.drop(b"unplugged")
    check("a cable that is pulled out ends it", u.stage == ENDED)

    # ---- whole sessions, with each kind of identity ----
    for name, c, k, trust in (("its own identity", cert.value, key.value, own), ("an RSA certificate of an authority", read("unit.pem"), read("unit.key"), os.path.join(certs, "authority.pem")),
                              ("an EC certificate", read("unit-ec.pem"), read("unit-ec.key"), os.path.join(certs, "authority.pem")), ("a phone that asks for none", cert.value, key.value, None)):
        ident(c, k)
        p = phone(trusts=trust)
        u.start(C.byref(u.config())); talk(u, p, chop=True)
        check("TLS with " + name, p.stage == "encrypted" and u.stage == CHANNELS and (not trust or p.peer is not None) and p.tls.version() == "TLSv1.2", (p.stage, u.stage, u.lines[-4:]))
        said = [n for ch, control, mid, n in p.log if (ch, control, mid) == (0, False, 3)]
        check("  its handshake is two messages, the hello and all the rest: a box refuses the rest in pieces", len(said) == 2, said)
    p = Phone(os.path.join(certs, "phone-zone.pem"), os.path.join(certs, "phone.key")); ident(read("unit-zone.pem"), read("unit.key"))
    u.start(C.byref(u.config(protocol=6))); talk(u, p, chop=True)
    check("a phone whose certificate has such dates, and ours too; version 1.6 asked for", p.stage == "encrypted" and u.stage == CHANNELS and p.asked == 6, (p.stage, u.stage, u.lines[-4:]))
    p = phone(trusts=os.path.join(certs, "authority.pem")); raw = []; feed = p.feed; p.feed = lambda d: (raw.append(d), feed(d))
    u.start(C.byref(u.config())); talk(u, p)
    check("and ours goes out as it is, not as it was read", b"450429142838-0700" in b"".join(raw))
    ident(cert.value, key.value); p = phone(); u.start(C.byref(u.config())); talk(u, p, chop=True)
    check("the phone's name arrives", ("Pixel 8 Google") in [e[3] for e in u.events if e[0] == 1], u.events)

    S = p.services
    check("the services offered", sorted((k, v[0]) for k, v in S.items()) == [(1, 3), (2, 4), (3, 2), (4, 3), (5, 3), (6, 3), (7, 5), (9, 8), (10, 9)], S)
    v = dict(unpb(one(S[1][1], 4)))
    check("the picture: 1280x720 at 30 with the margin", (one(S[1][1], 1), v[1], v[2], v[3], v[4], v[5], v[10]) == (3, 2, 2, 652, 0, 134, 3), v)
    check("the touch area", dict(unpb(one(S[2][1], 2))) == {1: 628, 2: 720, 3: 1} and one(S[2][1], 1) == bytes([3, 4, 6, 84, 85, 87, 88, 126, 127]) + bytes([0xDB, 1]), S[2])
    check("the sounds", [(one(S[c][1], 2), unpb(one(S[c][1], 3))) for c in (4, 5, 6)] ==
          [(3, [(1, 48000), (2, 16), (3, 2)]), (1, [(1, 16000), (2, 16), (3, 1)]), (2, [(1, 16000), (2, 16), (3, 1)])])
    check("the sensors", [unpb(s) for f, s in S[3][1]] == [[(1, 13)], [(1, 10)]], S[3])
    check("and who we are", one(p.head, 2) == b"Volvo" and one(p.head, 8) == b"AAProdigy" and one(p.head, 6) == 0 and not any(b"OpenIHU" in v for _, v in p.head if isinstance(v, bytes)) and p.asked == 1, p.head)

    # ---- channels ----
    p.open_all(); u.video_focus(1); talk(u, p)
    opened = {c for c, ctl, i, m in p.got if ctl and i == 8 and m == [(1, 0)]}
    check("every channel is opened", opened == set(S), opened)
    check("setup is answered: ready, 4 ahead", p.last(1, 0x8003) == [(1, 2), (2, 4), (3, 0)] and p.last(4, 0x8003) == [(1, 2), (2, 4), (3, 0)] and p.last(7, 0x8003)[1] == (2, 1), p.last(1, 0x8003))
    check("the phone gets the screen", p.last(1, 0x8008) == [(1, 1), (2, 0)], p.last(1, 0x8008))
    check("driving is restricted until the car says otherwise", p.last(3, 0x8003) is not None and [(13, pb((1, 27)))] in [m for c, _, i, m in p.got if (c, i) == (3, 0x8003)])
    check("keys are bound", p.last(2, 0x8003) == [(1, 0)])
    check("it runs", u.stage == RUNNING)

    # ---- pictures: small ones, and one in many frames mixed with sound ----
    p.message(1, 0x8001, pb((1, 9), (2, 0)))
    p.message(1, 1, b"\0\0\0\1\x67SPS\0\0\0\1\x68PPS")
    big = rnd.randbytes(300000)
    p.data(1, 1234567890123, b"\0\0\0\1\x65" + big)
    talk(u, p, chop=True)
    check("the start of the pictures is told", (2 + 0, 1, 0, "") in u.events, u.events[-5:])
    check("pictures arrive whole", [(len(b), ts, c) for b, ts, c in u.video] == [(16, 0, 1), (300005, 1234567890 & 0xFFFFFFFF, 0)] and u.video[1][0][5:] == big, [(len(b), ts, c) for b, ts, c in u.video])
    u.video_done(2); talk(u, p)
    check("decoded pictures are acknowledged with the session's number", p.last(1, 0x8004) == [(1, 9), (2, 2)], p.last(1, 0x8004))
    m = struct.pack(">HQ", 0, 5000) + rnd.randbytes(40000)          # interleaved by hand: video in two frames, sound between
    p.message(4, 0x8001, pb((1, 3), (2, 0)))
    for i, piece in enumerate((m[:16000], None, m[16000:32000], m[32000:])):
        if piece is None: p.data(4, 1, b"\1\2\3\4" * 500); continue
        p.tls.write(piece); p.frame(1, 8 | (1 if i == 0 else 0) | (2 if i == 3 else 0), p.outb.read(), len(m) if i == 0 else None)
    talk(u, p, chop=True)
    check("sound between the parts of a picture mixes nothing up", u.video[-1][0] == m[10:] and u.audio[0] == b"\1\2\3\4" * 500 and p.last(4, 0x8004) == [(1, 3), (2, 1)])

    # ---- the rest ----
    pts = (Point * 2)(Point(0, 10, 20), Point(1, 700, -5)); times = lambda f=0: [one(m, 1) // (1000 if any(k == 3 for k, _ in m) else 1) for c, _, i, m in p.got if (c, i) == (2, 0x8001) and (not f or any(k == f for k, _ in m))]      # f 3: touches, 4: keys; all in microseconds here
    raw = lambda f: [one(m, 1) for c, _, i, m in p.got if (c, i) == (2, 0x8001) and any(k == f for k, _ in m)]
    u.touch(0, 0, pts, 1); u.touch(5, 1, pts, 2); u.key(87, 1); u.key(87, 0); talk(u, p)
    check("touches, kept inside the area", p.touches == [(0, 0, [(10, 20, 0)]), (5, 1, [(10, 20, 0), (627, 0, 1)])], p.touches)
    check("keys", p.keys == [(87, 1), (87, 0)], p.keys)
    check("a touch is timed in nanoseconds, as the car's own Android Auto does, a key in microseconds", raw(3) == [u.now * 1000000, (u.now + 1) * 1000000] and raw(4) == [(u.now + 2) * 1000, (u.now + 3) * 1000], (raw(3), raw(4), u.now))
    check("no two at the same time, although they came at once", len(times()) == 4 and all(b - a >= 1000 for a, b in zip(times(), times()[1:])) and times()[0] // 1000 == u.now, (times(), u.now))
    was = u.now; before = len(times()); u.now += 400; u.touch(1, 0, pts, 1); talk(u, p); p.touches.clear(); check("and then the clock's own again", times()[-1] == u.now * 1000, (times()[-1], u.now))
    check("the voice button held: a long press of the search key", (u.voice(), talk(u, p), p.holds, len(p.keys)) == (1, None, [(84, 1)], 2), (p.holds, p.keys))
    p.message(0, 17, pb((1, 1))); talk(u, p); check("not while the phone listens already", (u.voice(), talk(u, p), len(p.holds)) == (-1, None, 1), p.holds)
    p.message(0, 17, pb((1, 2))); talk(u, p); check("but again after that", (u.voice(), talk(u, p), len(p.holds)) == (1, None, 2), p.holds)
    u.driving(0); u.night(1); talk(u, p)
    check("a car that stands, and night", [m for c, _, i, m in p.got if (c, i) == (3, 0x8003)][-2:] == [[(13, pb((1, 0)))], [(10, pb((1, 1)))]])
    p.message(0, 18, pb((1, 1))); talk(u, p)
    check("sound focus is asked of the car", u.events[-1] == (5, 1, 0, ""), u.events[-1])
    u.audio_focus(1, 0); talk(u, p); check("and given", p.last(0, 19) == [(1, 1), (2, 0)])
    p.message(0, 18, pb((1, 3))); talk(u, p, ms=2000)
    check("a car that says nothing means no", p.last(0, 19) == [(1, 3), (2, 0)], p.last(0, 19))
    u.audio_focus(3, 1); talk(u, p); check("the car takes the sound back", p.last(0, 19) == [(1, 3), (2, 1)])
    p.message(7, 0x8005, pb((1, 1), (2, 0), (3, 0), (4, 2))); talk(u, p)
    pcm = (C.c_short * 1024)(*range(1024)); u.mic(pcm, 1024); talk(u, p)
    check("the microphone", p.last(7, 0x8006) == [(1, 0), (2, 0)] and p.mic == bytes(pcm), p.last(7, 0x8006))
    p.slow = True
    for _ in range(10): u.mic(pcm, 1024); talk(u, p)
    check("a phone that is behind gets no more than it asked for", len(p.mic) == 3 * 2048, len(p.mic))
    u.now += 1100; u.mic(pcm, 1024); talk(u, p); check("and after a second it goes on", len(p.mic) == 4 * 2048, len(p.mic))
    n = len(p.mic); p.message(7, 0x8005, pb((1, 0))); p.message(7, 0x8005, pb((1, 1), (4, 1))); talk(u, p)
    for _ in range(10): u.mic(pcm, 1024); talk(u, p)
    check("one that never confirms anything gets all of it", len(p.mic) == n + 10 * 2048, len(p.mic) - n)
    p.slow = False
    p.message(7, 0x8005, pb((1, 0))); talk(u, p); u.mic(pcm, 1024); talk(u, p)
    check("which is closed when the phone says so", len(p.mic) == n + 10 * 2048)
    p.message(1, 0x8007, pb((1, 0), (2, 2), (3, 1))); talk(u, p)
    check("the way out of Android Auto", u.events[-1][:2] == (3, 0), u.events[-1])
    p.message(0, 13, pb((1, 2))); p.message(0, 11, pb((1, 777)), crypt=False); talk(u, p)
    check("navigation and ping are answered", p.last(0, 14) == [(1, 2)] and p.last(0, 12) == [(1, 777)])
    p.message(0, 11, pb((1, 778))); talk(u, p); check("an encrypted ping too", p.last(0, 12) == [(1, 778)])
    p.message(1, 0x8011, pb((1, pb((1, 5))))); talk(u, p); check("the phone's colours are accepted", p.last(1, 0x8012) == [(1, 1)])
    p.message(1, 0x8014, b"\x08\1"); p.open(33); talk(u, p); check("an unknown channel is refused, not taken", p.last(33, 8) != [(1, 0)] and u.stage == RUNNING, p.last(33, 8))
    TURN, DISTANCE, SONG, PLAYING = 7, 8, 9, 10
    ev = lambda: [e for e in u.events if e[0] >= TURN]
    u.events.clear(); p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); p.message(9, 0x8005, pb((1, 1350), (2, 60))); talk(u, p)
    check("the next turn, told the old way", ev() == [(TURN, 2, 1, "Main Street"), (DISTANCE, 0, 0, "1.3 km")], ev())
    u.events.clear(); p.message(9, 0x8005, pb((1, 482), (2, 60), (3, 300000), (4, 4))); p.message(9, 0x8005, pb((1, 482), (3, 1500), (4, 5))); talk(u, p)
    check("in the phone's own unit", [e[3] for e in ev()] == ["300 mi", "1.5 mi"], ev())
    u.events.clear()
    step = lambda kind, text, road: pb((1, pb((1, kind))), (2, pb((1, text))), (4, pb((1, road))))
    p.message(9, 0x8006, pb((1, step(8, "Turn right onto High Street", "High Street")), (1, step(39, "Arrive", "")), (2, pb((1, "Home")))))
    p.message(9, 0x8007, pb((1, pb((1, pb((1, 350), (2, "350"), (3, 1))), (2, 30))), (3, pb((1, "Main Street"))))); p.message(9, 0x8006, pb((1, step(34, "", "Ring Road")))); talk(u, p)
    check("and the new way", ev() == [(TURN, 3, 1, "Turn right onto High Street"), (DISTANCE, 0, 0, "350 m"), (TURN, 14, 1, "Ring Road")], ev())
    LANES = 12; lane = lambda *d: (3, pb(*((1, pb(*(((1, s),) + (((2, 1),) if on else ())))) for s, on in d)))
    ahead = lambda *l: p.message(9, 0x8006, pb((1, pb((1, pb((1, 8))), (2, pb((1, "High Street"))), *l)), (1, pb((1, pb((1, 7))), lane((4, 1))))))
    u.events.clear(); ahead(lane((4, 0)), lane((1, 0), (5, 1)), lane((5, 1))); ahead(lane((4, 0)), lane((1, 0), (5, 1)), lane((5, 1))); ahead(); talk(u, p)
    check("the lanes of the next turn, told once, and their end", [e for e in ev() if e[0] == LANES] == [(LANES, 3, 0, "4 1F F"), (LANES, 0, 0, "")], ev())
    u.events.clear(); ahead(*[lane(*[(9, 1)] * 9)] * 40); ahead(lane((77, 1)), (3, b""), (3, b"\xff\xff")); talk(u, p)
    check("more than there is room for, and nonsense", [e[1:] for e in ev() if e[0] == LANES] == [(12, 0, " ".join(["JJJJ"] * 12)), (3, 0, "A 0 0")], ev())
    EXIT = 13; neg = lambda v: v & (1 << 64) - 1
    u.events.clear(); p.message(9, 0x8004, pb((1, "Ring Road"), (2, 0), (3, 4))); p.message(9, 0x8004, pb((1, "Ring Road"), (3, 9))); p.message(9, 0x8004, pb((1, "Ring Road"), (2, 7), (3, 6))); p.message(9, 0x8004, pb((1, "Ring Road"), (2, 0), (3, 1))); talk(u, p)
    check("a turn without a side has no arrow; straight on has", [e[1] for e in ev()] == [0, 0, 0, 1], ev())
    u.events.clear(); p.message(9, 0x8004, pb((1, "Ring Road"), (2, 0), (3, 13), (5, 3), (6, 270))); p.message(9, 0x8004, pb((1, "Ring Road"), (2, 1), (3, 13), (5, 3))); talk(u, p)
    check("a roundabout without a side goes round as the traffic does, and its exit is told once", ev() == [(EXIT, 3, 270, ""), (TURN, 14, 1, "Ring Road"), (TURN, 13, 1, "Ring Road")], ev())
    kind = lambda k, *more: p.message(9, 0x8006, pb((1, pb((1, pb((1, k), *more)), (2, pb((1, "Ring Road")))))))
    u.events.clear(); kind(35, (2, 2), (3, 180)); kind(30, (2, 2)); kind(8, (2, 2)); kind(34, (2, 0)); kind(34, (2, neg(-1))); talk(u, p)
    check("and the new way: only a roundabout has an exit", [e for e in ev() if e[0] != LANES] == [(EXIT, 2, 180, ""), (TURN, 14, 1, "Ring Road"), (TURN, 14, 1, "Ring Road"), (EXIT, 0, 0, ""), (TURN, 3, 1, "Ring Road"), (TURN, 14, 1, "Ring Road"), (TURN, 14, 1, "Ring Road")], ev())
    u.events.clear(); kind(33, (2, 1), (3, 135)); kind(33, (2, 1), (3, 90)); kind(43, (2, 1)); kind(32, (2, 2)); kind(32, (2, 2)); talk(u, p)      # as seen in a car: 33 has an angle, 32 and 43 have none
    check("the same exit at another angle is another roundabout; without an angle it is the same one, and most come with the number alone", [e for e in ev() if e[0] == EXIT] == [(EXIT, 1, 135, ""), (EXIT, 1, 90, ""), (EXIT, 2, 0, "")] and [e[1] for e in ev() if e[0] == TURN] == [13] * 5, ev())
    u.events.clear(); p.message(9, 0x8005, pb((1, neg(-7)))); p.message(9, 0x8005, pb((1, neg(-7)), (3, neg(-5000)), (4, 1))); [p.message(9, 0x8007, pb((1, pb((1, pb((1, m))))))) for m in (neg(-3), 999, 12345)]; talk(u, p)
    check("just past a turn it is 0 m, not four million km; and from 1 km on in km", [e[3] for e in ev()] == ["0 m", "0 m", "0 m", "999 m", "12.3 km"], ev())
    u.events.clear(); p.message(9, 0x8003, pb((1, 2))); talk(u, p); check("the end of the way", ev() == [(TURN, 0, 0, "")], ev())
    u.events.clear(); p.message(10, 0x8003, pb((1, "Secret Song"), (2, "Secret Band"), (3, "Album"))); p.message(10, 0x8001, pb((1, 2), (2, "App"), (3, 12))); p.message(10, 0x8001, pb((1, 3))); talk(u, p)
    check("the song", ev() == [(SONG, 3, 0, ""), (SONG, 0, 0, "Secret Song"), (SONG, 1, 0, "Secret Band"), (SONG, 2, 0, "Album"), (PLAYING, 1, 12, ""), (PLAYING, 0, 0, "")], ev())
    u.events.clear(); p.message(10, 0x8003, pb((1, "Secret Song"), (6, 234))); p.message(10, 0x8001, pb((1, 3), (3, 2**40))); p.message(10, 0x8003, pb((1, "Secret Song"), (6, neg(-1)))); talk(u, p)
    check("how long it is; and what is no time of a song is none", [e[2] for e in ev() if e[:2] == (SONG, 3) or e[0] == PLAYING] == [234, 0, 0], ev())
    art = rnd.randbytes(180000); u.covers.clear(); p.message(10, 0x8003, pb((1, "Secret Song"), (4, art), (6, 200))); p.message(10, 0x8003, pb((1, "Secret Song"))); talk(u, p)
    check("and its cover, or that it has none", u.covers == [art, b""], [len(x) for x in u.covers])
    private = ["Secret", "Main Street", "High Street", "Ring Road", "Pixel", "Home", "test phone"]
    check("nothing private is in the log", not [x for x in u.lines if any(w in x for w in private)], [x for x in u.lines if any(w in x for w in private)][:3])
    p.message(15, 0x8001, b"\x08\x01"); p.message(9, 0x8006, rnd.randbytes(50)); p.message(0, 0x77, rnd.randbytes(9)); talk(u, p)
    check("what is not known is only written down", u.stage == RUNNING and any("channel 15" in x for x in u.lines))
    talk(u, p, ms=30000); check("it goes on for half a minute, with pings", u.stage == RUNNING and sum(1 for c, _, i, m in p.got if (c, i) == (0, 11)) >= 14)

    # ---- more waiting than fits, then all of it in order ----
    n0 = len(p.touches)
    for i in range(12000): u.touch(2, 0, (Point * 1)(Point(0, i % 600, 5)), 1)
    full = sum("takes nothing" in x for x in u.lines)
    talk(u, p); got = [t[2][0][0] for t in p.touches[n0:]]
    check("a full queue drops the newest and keeps the order (%d of 12000 sent)" % len(got), full > 0 and got == [i % 600 for i in range(len(got))] and len(got) + full == 12000, (full, len(got)))
    for _ in range(3000):
        k = rnd.randint(0, 12)
        for i in range(k): u.touch(2, 0, (Point * 1)(Point(0, rnd.randint(0, 600), 5)), 1); u.mic(pcm, 1024)
        for i in range(rnd.randint(0, 12)):
            d = u.out()
            if d: p.feed(d)
    talk(u, p); check("mixed filling and emptying", u.stage == RUNNING and not p.parts)
    u.bye(); talk(u, p); p.message(0, 16); talk(u, p)
    check("goodbye", p.last(0, 15) == [(1, 1)] and u.stage == ENDED)
    p = phone(trusts=own); u.start(C.byref(u.config(width=1920, height=1080, mic=0, bluetooth=b"00:11:22:33:44:55"))); talk(u, p)
    check("and a second session after it, with other settings", p.stage == "encrypted" and 7 not in p.services and p.services[8][1][0] == (1, b"00:11:22:33:44:55") and dict(unpb(one(p.services[1][1], 4)))[1] == 3)
    check("no map is offered unless it is wanted", 11 not in p.services and 12 not in p.services)
    p.message(0, 15, pb((1, 1))); talk(u, p, ms=500)
    check("the phone's goodbye is answered", p.last(0, 16) is not None and u.stage == ENDED)

    # ---- the live map: wider, and one picture more may be on its way ----
    p = phone(trusts=own); u.start(C.byref(u.config(map_dpi=240, map_w=640, map_ahead=3))); talk(u, p); v = unpb(one(p.services[11][1], 4)); ui = unpb(one(v, 11))
    check("the live map: 640x480 in the middle", dict(v)[3] == 160 and dict(unpb(one(ui, 1)))[3] == dict(unpb(one(ui, 1)))[4] == 80 and dict(v)[1] == 1, v)
    p.open_all(); talk(u, p); check("three pictures ahead", (2, 3) in p.last(11, 0x8003), p.last(11, 0x8003))

    # ---- the small map ----
    MAP = 11
    p = phone(trusts=own); u.start(C.byref(u.config(map_dpi=240, map_w=480, map_no_card=1))); u.maps.clear(); u.events.clear(); talk(u, p)
    m = p.services[11][1]; v = unpb(one(m, 4)); ui = unpb(one(v, 11))
    check("the map: a second screen for the driver display, square in the middle", p.services[11][0] == 3 and dict(m)[1] == 3 and dict(m)[6] == 1 and dict(m)[7] == 1 and dict(v)[1] == 1 and dict(v)[3] == 320 and dict(v)[5] == 240
          and dict(unpb(one(ui, 1)))[3] == 160 and dict(ui)[5] == 5 and p.services[12] == (4, [(5, 1)]), (m, v, ui))
    check("the big one is as before, without a kind", not [f for f, _ in p.services[1][1] if f in (6, 7)])
    p.open_all(); talk(u, p); check("set up, but it waits for the big picture", p.last(11, 0x8003) is not None and p.last(11, 0x8008) is None and u.stage == RUNNING)
    p.message(1, 0x8001, pb((1, 1), (2, 0))); p.data(1, 0, b"\0\0\0\1\x65big"); talk(u, p); check("then it is wanted", p.last(11, 0x8008) == [(1, 1)], p.last(11, 0x8008))
    p.message(11, 0x8001, pb((1, 7), (2, 0))); p.message(11, 1, b"SPS"); p.data(11, 5000, b"picture"); talk(u, p)
    check("it comes with the phone's time for it, in ms, and does not mix with the big one", (MAP, 1, 0, "") in u.events and u.maps == [(b"SPS", 0, 1), (b"picture", 5, 0)] and u.video[-1][0].endswith(b"big"), u.maps)
    check("no answer until it is done", 11 not in p.acks); u.map_done(1); talk(u, p); check("which holds the phone back", p.acks[11] == 1 and p.last(11, 0x8004)[0] == (1, 7), p.last(11, 0x8004))
    p.message(11, 0x8007, pb((1, 0), (2, 1), (3, 0))); talk(u, p); check("asked for, answered on its own channel", [x[3] for x in p.got if x[0] == 11 and x[2] == 0x8008] == [[(1, 1)], [(1, 1)]])
    n = len(p.got); u.map_again(); talk(u, p); check("a whole picture is asked for by a moment without", [x[3] for x in p.got[n:] if x[0] == 11 and x[2] == 0x8008] == [[(1, 2)], [(1, 1)]])
    u.map(0); talk(u, p); u.map_again(); talk(u, p); check("switched off", p.last(11, 0x8008) == [(1, 2)]); u.map(1); talk(u, p); check("and on", p.last(11, 0x8008) == [(1, 1)])
    p.message(11, 0x8002); talk(u, p); check("it ends", u.events[-1] == (MAP, 0, 0, "")); p.message(0, 15, pb((1, 1))); talk(u, p, ms=500)

    # ---- nonsense must not bring it down ----
    for i in range(400):
        p = phone(trusts=own); u.start(C.byref(u.config(map_dpi=240 * (i % 2), map_w=480)))
    # ---- the live map of an IHU 3.0: beside the big picture, and the next turn is ours to show ----
    def told(**k): p = phone(trusts=own); u.start(C.byref(u.config(**k))); talk(u, p); return p
    t = told(protocol=43, map_dpi=140, map_w=640); check("the app's own turn card: the phone is not told that the car shows the turns", 5 not in dict(unpb(dict(unpb(one(t.services[11][1], 4)))[11])), t.services[11])
    live = dict(map_dpi=140, map_w=640, map_no_card=1, map_beside=1, map_ahead=2, map_edge_x=80, map_edge_top=140, map_edge_y=44)
    t = told(protocol=43, **live); check("no theme is told for the map unless one is chosen: the phone goes by the hour", 4 not in dict(unpb(dict(unpb(one(t.services[11][1], 4)))[11])), t.services[11])
    for theme in (1, 2):
        t = told(protocol=43, map_theme=theme, **live); check("the map's theme %d is told with what the gauges cover, and not for the big picture" % theme, dict(unpb(dict(unpb(one(t.services[11][1], 4)))[11])).get(4) == theme and 11 not in dict(unpb(one(t.services[1][1], 4))), t.services[11])
    t = told(map_dpi=240, map_w=480, map_theme=2); check("the still map has it too", dict(unpb(dict(unpb(one(t.services[11][1], 4)))[11])).get(4) == 2, t.services[11])
    u.night(0); t = told(protocol=43, ui_theme=1); m = dict(unpb(dict(unpb(one(t.services[1][1], 4)))[11])); check("with ui_theme the big picture has a theme too, light by day, and its margins beside it", m.get(4) == 1 and 5 not in m and 1 in m, m)
    u.night(1); t = told(protocol=43, ui_theme=1); check("dark by night", dict(unpb(dict(unpb(one(t.services[1][1], 4)))[11])).get(4) == 2); u.night(0)
    p = phone(trusts=own); p.more_names = [(4, "Phone"), (5, "Maker")] * 300; u.start(C.byref(u.config())); talk(u, p)
    check("a phone that names itself six hundred times: taken, and nothing is written past the end of the name", bool(p.services), p.stage)
    t = told(protocol=43, ui_theme=3); check("ui_theme 3: automatic, and named", dict(unpb(dict(unpb(one(t.services[1][1], 4)))[11])).get(4) == 0)
    t = told(protocol=6, ui_theme=1); check("not for a phone that is asked for 1.6", 11 not in dict(unpb(one(t.services[1][1], 4))), t.services[1])
    before = told(bluetooth=b"00:11:22:33:44:55", hide_clock=1).told
    live = dict(map_dpi=140, map_w=640, map_no_card=1, map_beside=1, map_ahead=2, map_edge_x=80, map_edge_top=140, map_edge_y=44)
    p = told(protocol=43, hide_clock=1, **live); o, m = (dict(unpb(one(p.services[k][1], 4))) for k in (11, 1))
    sides = lambda k: tuple(dict(unpb(one(unpb(o[11]), k)))[i] for i in (1, 2, 3, 4))      # top, bottom, left, right
    check("4.3 is asked for, from which on the phone leaves its card out of the map", p.asked == 43 and one(unpb(o[11]), 5) == 5, (p.asked, o))
    check("the phone is told what the gauges cover: the margins anew, and what is covered inside them", (sides(1), sides(2), sides(3)) == ((0, 0, 80, 80), (140, 44, 80, 80), (140, 44, 80, 80)), o)
    check("from 4.3 on the clock is left out of the big picture the newer way, its margins told anew", one(unpb(m[11]), 5) == 1 and dict(unpb(one(unpb(m[11]), 1))) == {1: 0, 2: 0, 3: 326, 4: 326}, m)
    check("two screens, each with its own input", p.displays == {0: [0, 1, [2]], 1: [1, 11, [12]]}, p.displays)
    p.open_all(); talk(u, p); check("it does not wait for the big picture", p.last(11, 0x8008) == [(1, 1)] and p.last(11, 0x8003) == [(1, 2), (2, 2), (3, 0)], (p.last(11, 0x8008), p.last(11, 0x8003)))
    p = told(protocol=6, **live); check("a phone that is asked for 1.6 is asked for 1.6", p.asked == 6, p.asked)
    p = told(aac=1, sound_ahead=16); check("over Wi-Fi: only the music is asked for as AAC", [one(p.services[c][1], 1) for c in (4, 5, 6)] == [4, 1, 1])
    p.open_all(); p.message(4, 0x8000, pb((1, 4))); p.message(4, 0x8001, pb((1, 6))); u.aac, u.audio[0] = b"", b""; p.message(4, 1, b"\x11\x90"); p.data(4, 7, b"part one, "); p.data(4, 8, b"part two"); p.data(5, 8, b"\1\0"); talk(u, p)
    check("it comes as it is, more of it ahead, and every piece is answered, its settings too", (u.aac, u.audio[0], p.last(4, 0x8003)[1], p.acks[4], p.last(4, 0x8004)[0]) == (b"part one, part two", b"", (2, 16), 3, (1, 6)), (u.aac, u.audio[0], p.last(4, 0x8003), p.acks))
    p.message(4, 0x8000, pb((1, 1))); u.aac = b""; p.data(4, 9, b"\1\2\3\4"); talk(u, p); check("a phone that sends samples all the same is heard as well", (u.aac, u.audio[0]) == (b"", b"\1\2\3\4"), (u.aac, u.audio[0]))
    ask = lambda p: (p.message(8, 0x8001, pb((1, "5C:F3:70:00:11:22"), (2, 4))), talk(u, p)); said = lambda p: [m for c, _, i, m in p.got if (c, i) == (8, 0x8002)]
    p = told(bluetooth=b"00:11:22:33:44:55"); p.open_all(); ask(p); check("a phone that asks for the car's Bluetooth may connect", said(p) == [[(1, 0), (2, 1)]], said(p))
    p = told(bluetooth=b"00:11:22:33:44:55", bluetooth_waits=1); p.open_all(); ask(p); check("or is to wait", said(p) == [[(1, (1 << 64) - 10), (2, 0)]], said(p))
    u.calls(); talk(u, p); u.calls(); talk(u, p); check("until the car has one there, said once", said(p)[1:] == [[(1, 0), (2, 1)]], said(p))
    p = told(bluetooth=b"00:11:22:33:44:55", bluetooth_waits=1); u.calls(); talk(u, p); check("one that has not asked is told nothing", said(p) == [], said(p)); p.open_all(); ask(p); check("and may connect at once when it does", said(p) == [[(1, 0), (2, 1)]], said(p))
    check("no address is in the log", not [x for x in u.lines if "00:11:22" in x or "5C:F3" in x])
    all_of_it = dict(bluetooth=b"00:11:22:33:44:55", wifi_address=b"00:10:02:1A:2B:40", wifi_name=b"Our car", wifi_key=b"a good password", wifi_channel=6)
    p = told(**all_of_it); check("the car's hotspot is offered to a phone on the cable, with its address", p.services[14] == (14, [(1, b"00:10:02:1A:2B:40")]) and p.services[8][1][0] == (1, b"00:11:22:33:44:55"), p.services.get(14))
    p.open_all(); talk(u, p); check("it is told the rest as it opens the channel", p.last(14, 0x8002) == [(1, b"a good password"), (2, 5), (3, b"Our car"), (4, 6), (5, 1)], p.last(14, 0x8002))
    k = len(p.got); p.message(14, 0x8001, b""); p.message(14, 0x7777, b"\x08\1"); talk(u, p); check("and when it asks; anything else there is let be", [i for c, _, i, m in p.got[k:] if c == 14] == [0x8002], p.got[k:])
    for left in all_of_it:
        if left != "wifi_channel": check("not offered without " + left, 14 not in told(**{a: b for a, b in all_of_it.items() if a != left}).services)
    check("and without it, all is as before", told(bluetooth=b"00:11:22:33:44:55", hide_clock=1).told == before)
    p = told(location=1); check("the car's position is offered when the unit has one", [unpb(s) for f, s in p.services[3][1]] == [[(1, 13)], [(1, 10)], [(1, 1)]], p.services[3])
    p.open_all(); talk(u, p); where = lambda: [unpb(one(m, 1)) for c, _, i, m in p.got if (c, i) == (3, 0x8003) and one(m, 1) is not None]
    u.location(488584000, 22945000); talk(u, p); check("not sent before the phone asks", not where(), where())
    p.message(3, 0x8001, pb((1, 1), (2, 0))); talk(u, p); check("then the last one at once", where() == [[(2, 488584000), (3, 22945000)]] and p.last(3, 0x8002) == [(1, 0)], (where(), p.last(3, 0x8002)))
    u.location(-338568000, -705000000); talk(u, p); check("and each new one, south and west too", where()[1:] == [[(2, (1 << 64) - 338568000), (3, (1 << 64) - 705000000)]], where())
    check("the log does not say where", not any("488584" in x or "338568" in x for x in u.lines))
    p = told(); p.open_all(); p.message(3, 0x8001, pb((1, 1), (2, 0))); u.location(1, 1); talk(u, p); check("not offered: refused, and nothing sent", one(p.last(3, 0x8002), 1) >> 63 == 1 and not where(), p.last(3, 0x8002))

    # ---- the letters of the driver display ----
    import re
    t = open(os.path.join(HERE, "src", "letters.h")).read()
    for name in ("small", "large"):
        rows = [tuple(map(int, x)) for x in re.findall(r"\{ (\d+), (\d+), (\d+) \}", t[t.index("letter %s[" % name):t.index(name + "_shade[")])]
        shade = [int(x) for x in re.search(name + r"_shade\[\d+\] = \{\n(.*?)\};", t, re.S).group(1).replace("\n", "").strip(",").split(",")]
        ends = [r[2] for r in rows[1:]] + [len(shade)]; look = {chr(r[0]): tuple(shade[r[2]:e]) for r, e in zip(rows, ends)}
        want = "\u0104\u0106\u0118\u0141\u0143\u00d3\u015a\u0179\u017b\u0105\u0107\u0119\u0142\u0144\u00f3\u015b\u017a\u017c\u010d\u0159\u0151\u011f\u015f\u0416\u0457\u03a9"
        check("letters with accents, Greek and Cyrillic ones, each with a picture of its own: " + name, len({look.get(c) for c in want}) == len(want) and None not in {look.get(c) for c in want} and rows == sorted(rows), len(rows))

    # ---- framing safety regressions: oversized total (u32 wraparound) and unknown channel interleaving ----
    from phone import CRYPT, FIRST, LAST
    for bad_total in (0xCCCCCCD0, 0xFFFFFFFF, 8 * 1024 * 1024 + 1):
        for payload in (b"A" * 16384, b""):
            p = phone(trusts=own); u.start(C.byref(u.config()))
            p.frame(0, FIRST, payload, total=bad_total)
            d, p.out = p.out, b""
            u.feed(d, len(d))
            check("pre-TLS oversized total %#x (%d B) fails cleanly" % (bad_total, len(payload)), u.stage == FAILED, u.stage)

    p = phone(trusts=own); u.start(C.byref(u.config())); talk(u, p); p.open_all(); talk(u, p)
    p.tls.write(b"\x00\x0b" + b"B" * 1024); ct = p.outb.read()
    p.frame(0, FIRST | CRYPT, ct, total=0xCCCCCCD0)
    d, p.out = p.out, b""
    u.feed(d, len(d))
    check("post-TLS oversized total 0xccccccd0 fails cleanly", u.stage == FAILED, u.stage)

    p = phone(trusts=own); u.start(C.byref(u.config())); talk(u, p); p.open_all(); talk(u, p)
    ping = struct.pack(">H", 11) + pb((1, 424242))
    p.tls.write(ping[:2]); ct1 = p.outb.read()
    p.frame(0, FIRST | CRYPT, ct1, total=len(ping))
    p.message(14, 0x8001, b"\x08\x01" + b"X" * 32)
    p.tls.write(ping[2:]); ct2 = p.outb.read()
    p.frame(0, LAST | CRYPT, ct2)
    talk(u, p)
    check("unknown channel interleaved during fragmented control message keeps control intact", u.stage == RUNNING and p.last(0, 12) == [(1, 424242)], (u.stage, p.last(0, 12)))

    # ---- nonsense must not bring it down ----
    for i in range(400):
        p = phone(trusts=own); u.start(C.byref(u.config(cluster=i & 1)))
        if i % 4: talk(u, p)
        for _ in range(12):
            if i % 4 and p.stage == "encrypted" and u.stage in (CHANNELS, RUNNING):
                body = rnd.randbytes(rnd.randint(0, 60)) if rnd.random() < .5 else pb(*[(rnd.randint(1, 9), rnd.choice([rnd.randint(0, 1 << 63), rnd.randbytes(rnd.randint(0, 30))])) for _ in range(rnd.randint(0, 6))])
                p.message(rnd.randint(0, 13), rnd.choice([rnd.randint(0, 26), 0x8000 + rnd.randint(0, 9), rnd.randint(0, 65535)]), body, control=rnd.random() < .2)
            else: p.out += rnd.randbytes(rnd.randint(1, 80))
            d, p.out = p.out, b""
            u.feed(d, len(d)); u.now += 50; u.tick()
            while u.out(): pass
    check("400 sessions of nonsense", True)
    fingers(L)
    sys.exit("FAILED: %s" % fails if fails else 0)


if __name__ == "__main__":
    main()

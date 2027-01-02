#!/usr/bin/env python3
"""This PC plays the car for a real phone and asks it for the small view in several sizes. Every picture is kept with its time and decoded afterwards.
   desk.py OUTDIR            the real phone, after: adb forward tcp:5277 tcp:5277. Or --phone ADDRESS, over the Wi-Fi without a cable
   desk.py OUTDIR --apps     the other half: a map under the strip, a finger at the far right, an app without a map
   desk.py OUTDIR --far      Spotify, and a finger right of the columns that were declared (--touch 1280: with so many declared)
   desk.py OUTDIR --music    Spotify and the dashboard in more sizes
   desk.py OUTDIR --native   the dashboard, Spotify and the app list from the car's own size down, and with the warning about calls above it
   --high 477                the height of the small place (397 as it comes), --picture exact or upright: another picture than the lying one of 720 lines
   desk.py OUTDIR --self     a stand-in phone that lays a drawn screen out as asked
Android Auto is started on the phone with "Start head unit server" in its developer settings."""
import ctypes as C, json, os, socket, subprocess, sys, threading, time
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(REPO, "tests"))
import core_test as T
from phone import Phone, certificates, pb, unpb, one
def arg(name, other): return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else other
PICTURE = arg("--picture", "lying"); W, H, USED, UH, DPI = dict(lying=(1280, 720, 628, 720, 134), exact=(1920, 1080, 748, 856, 160), upright=(720, 1280, 720, 824, 154))[PICTURE]      # the picture, what full screen shows of it, points to the inch
TOUCH = int(arg("--touch", USED))
OUT = os.path.abspath(sys.argv[1]); SELF = "--self" in sys.argv; os.makedirs(OUT, exist_ok=True)
VW, VH, STRIP = 748, int(arg("--high", 397)), 107            # the small place, what of the strip above is free
LEFT, TOP = (W - USED) // 2, (H - UH) // 2


def build():
    """the core with one door more: any message on the picture's channel"""
    T.build(); o = T.OUT; z = [sys.executable, "-m", "ziglang", "cc"]; c = os.path.join(OUT, "door.c")
    open(c, "w").write('#include "%s/core/aa.c"\nvoid aa_raw(aa *s, const u8 *p, int n) { pbw w; u8 b[200]; pb_init(&w, b, sizeof b); for (int i = 0; i < n; i++) w.b[w.n++] = p[i]; send_pb(s, CH_VIDEO, S_LAYOUT, &w); }\n' % REPO.replace("\\", "/"))
    br = os.path.join(REPO, "third_party", "bearssl"); d = os.path.join(OUT, "door.o")
    subprocess.check_call(z + ["-c", "-mcpu=baseline", "-O1", "-w", "-I", os.path.join(REPO, "core"), "-I", os.path.join(br, "inc"), "-I", os.path.join(br, "src"), c, "-o", d])
    rsp = open(os.path.join(o, "link.rsp")).read().split("\n"); rsp = ['"%s"' % d.replace("\\", "/") if x.endswith('/aa.o"') else x for x in rsp]
    r = os.path.join(OUT, "door.rsp"); open(r, "w").write("\n".join(rsp)); de = os.path.join(OUT, "door.def"); open(de, "w").write(open(os.path.join(o, "core.def")).read() + "aa_raw\n")
    dll = os.path.join(OUT, "door.dll"); subprocess.check_call(z + ["-shared", "-o", dll, "@" + r, de]); return dll


def margins(size, up=0, high=VH):
    """(top, bottom, left, right), lines, columns: `size` percent of full screen's, `up` points of the strip used as well"""
    cols = min(W, round(USED * 100 / size) & ~1); lines = min(round(cols * (high + up) / VW) & ~1, UH); side = (W - cols) // 2
    return (TOP, H - TOP - lines, side, side), lines, cols


def ui(m, covered=0, which=(2, 3)):
    """the margins, and the lines at the top that are covered in the second and third rectangle: the phone keeps those it was last told, so they are always sent"""
    s = lambda t, b, l, r: pb((1, t), (2, b), (3, l), (4, r)); return pb((1, pb((1, s(*m)), *[(k, s(covered if k in which else 0, 0, 0, 0)) for k in (2, 3)])))


class Car:
    def __init__(self, port):
        self.t0 = time.monotonic(); self.u = u = T.Unit(build()); self.seen = 0; self.video = []; self.marks = []; self.w = open(os.path.join(OUT, "log.txt"), "w", encoding="utf-8")
        c, k = [open(os.path.join(REPO, "assets", "default-%s.pem" % n), "rb").read() for n in ("cert", "key")]
        if u.identity(c, len(c), k, len(k)): sys.exit("the certificate cannot be read: " + u.lines[-1])
        self.s = socket.create_connection((arg("--phone", "127.0.0.1"), port), 5); self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1); self.s.settimeout(.005)
        u.now = self.ms(); u.start(C.byref(u.config(width=W, height=H, margin_w=W - USED, margin_h=H - UH, dpi=DPI, touch_w=TOUCH, touch_h=UH, protocol=6, unacked=4, name=b"Android Auto+", version=b"3.8.3"))); self.due = 0; self.asked = False
    def ms(self): return 5000 + int((time.monotonic() - self.t0) * 1000)
    def say(self, t): t = "%7.2f  %s" % (time.monotonic() - self.t0, t); print(t, flush=True); self.w.write(t + "\n"); self.w.flush()
    def step(self):
        u = self.u
        while True:
            d = u.out()
            if not d: break
            self.s.settimeout(5); self.s.sendall(d); self.s.settimeout(.005)
        try:
            d = self.s.recv(65536)
            if not d: raise SystemExit("the phone has closed the connection")
            u.now = self.ms()
            for i in range(0, len(d), 16384): u.feed(d[i:i + 16384], len(d[i:i + 16384]))
        except TimeoutError: pass
        u.now = self.ms()
        if u.now >= self.due: self.due = u.now + 100; u.tick()
        if u.stage in (T.CHANNELS, T.RUNNING) and not self.asked: self.asked = True; u.driving(0); u.night(1); u.video_focus(1)
        for p, _, conf in u.video: self.video.append((time.monotonic() - self.t0, conf, p)); u.video_done(1)
        u.video.clear(); u.audio.update({0: b"", 1: b"", 2: b""})
        for t in u.lines[self.seen:]:
            if "last " not in t: self.w.write("         " + t[:300] + "\n")
        self.seen = len(u.lines)
        if u.stage in (T.ENDED, T.FAILED): raise SystemExit("it ended: " + u.lines[-1])
    def wait(self, s):
        e = time.monotonic() + s
        while time.monotonic() < e: self.step()
    def mark(self, name, **k): self.marks.append(dict(name=name, t=time.monotonic() - self.t0, **k)); self.say(name)
    def layout(self, name, m, lines, cols, covered=0, which=(2, 3)):
        b = ui(m, covered, which); self.mark(name, lines=lines, cols=cols, left=m[2], top=m[0], covered=covered); self.u.raw(b, len(b))
    def tap(self, name, x, y):
        self.mark(name, tap=(x, y)); p = (T.Point * 1)(T.Point(0, x & 0xFFFFFFFF if x < 0 else x, y)); self.u.touch(0, 0, p, 1); self.wait(.08); self.u.touch(1, 0, p, 1)


def sizes(c, hold):
    """the same screen in every size, then whether a finger counts from the edge that is used now"""
    for size in (100, 85, 75, 65): m, l, n = margins(size); c.layout("small %d" % size, m, l, n); c.wait(hold)
    m, l, n = margins(75, STRIP); c.layout("under 75", m, l, n, round(STRIP * n / VW)); c.wait(hold)
    m, l, n = margins(75); c.layout("again 75", m, l, n); c.wait(hold)
    off = (n - USED) // 2                                  # where is a finger? Once as if the left edge had stayed, once as if it had moved with the margin. The apps' button is in the lower left corner
    c.tap("finger, edge stayed", 30 - off, l - 32); c.wait(hold); c.tap("finger, edge moved", 30, l - 32); c.wait(hold)


def apps(c, hold):
    """at 75 percent: which rectangle lets a map go on under what is covered, a finger right of the 628 columns that were declared, and an app without a map"""
    m, l, n = margins(75); up, ul, _ = margins(75, STRIP); cov = round(STRIP * n / VW)
    c.layout("small 75", m, l, n); c.wait(hold)
    for name, which in (("only second", (2,)), ("only third", (3,)), ("none", ())): c.layout("under, " + name, up, ul, n, cov, which); c.wait(hold)
    c.layout("75 once more", m, l, n); c.wait(hold); c.tap("finger far right, the clock", n - 34, l - 30); c.wait(hold); c.tap("the same again", n - 34, l - 30); c.wait(hold)
    c.tap("finger on the song in the bar", n // 2 - 70, l - 32); c.wait(hold + 1); c.layout("app, under both", up, ul, n, cov); c.wait(hold); c.layout("app, under none", up, ul, n); c.wait(hold)


def far(c, hold):
    """the phone's other screens: Spotify in three sizes, then the dashboard, whose play button reaches right of the 628 columns that were declared"""
    m, l, n = margins(75); c.layout("small 75", m, l, n); c.wait(2); c.tap("Spotify opened", 389, l - 32); c.wait(hold)
    for size in (85, 100, 75): a, b, d = margins(size); c.layout("Spotify %d" % size, a, b, d); c.wait(3)
    c.tap("dashboard", 30, l - 32); c.wait(hold); c.tap("play at column 675", 675, 336); c.wait(3); c.tap("again at column 675", 675, 336); c.wait(3)


def music(c, hold):
    """Spotify itself in five sizes, then the dashboard. The phone may begin anywhere: the first finger leaves the dashboard if it is there, the second always comes to it"""
    m, l, n = margins(75); c.layout("small 75", m, l, n); c.wait(2); c.tap("away from the dashboard", 389, l - 32); c.wait(3); c.tap("dashboard", 30, l - 32); c.wait(3); c.tap("Spotify", 389, l - 32); c.wait(hold + 1)
    for size in (70, 80, 85, 90): a, b, d = margins(size); c.layout("Spotify %d" % size, a, b, d); c.wait(3)
    c.layout("75 again", m, l, n); c.wait(2); c.tap("dashboard again", 30, l - 32); c.wait(3)
    for size in (70, 80, 85, 90): a, b, d = margins(size); c.layout("dashboard %d" % size, a, b, d); c.wait(3)


def native(c, hold):
    """from the car's own size down. Begun at 85, where the phone's bar is at the lower edge, so that the fingers meet it"""
    first = 85 if W > H else 100; sizes = (100, 95, 90, 85) if W > H else (100,); m, l, n = margins(first)
    c.layout("first %d" % first, m, l, n); c.wait(3); c.tap("away from the dashboard", n // 2, l - 32); c.wait(3)
    for what in ("dashboard", "app list", "Spotify"):
        c.layout("%s, before" % what, m, l, n); c.wait(2); c.tap("to the " + what, n // 2 if what == "Spotify" else 30, l - 32); c.wait(hold)
        for size in sizes: a, b, d = margins(size); c.layout("%s %d" % (what, size), a, b, d); c.wait(3)
        a, b, d = margins(first, high=VH - 104); c.layout("%s %d, warning" % (what, first), a, b, d); c.wait(3)
        if W > H: a, b, d = margins(100, high=VH - 104); c.layout("%s 100, warning" % what, a, b, d); c.wait(3)


def drive(port):
    c = Car(port); hold = 2.0 if SELF else 4.0
    try:
        t = time.monotonic()
        while not any(not v[1] for v in c.video):
            c.step()
            if time.monotonic() - t > 60: raise SystemExit("no picture after a minute")
        c.mark("full", lines=UH, cols=USED, left=LEFT, top=TOP); c.wait(hold if SELF else 7)
        (apps if "--apps" in sys.argv else far if "--far" in sys.argv else music if "--music" in sys.argv else native if "--native" in sys.argv else sizes)(c, hold)
        c.layout("full again", (TOP, TOP, LEFT, LEFT), UH, USED); c.wait(hold)
        c.mark("end")
    except SystemExit as e: c.say("STOPPED: %s" % e); c.mark("end")
    finally:
        try:
            c.u.bye()
            while True:
                d = c.u.out()
                if not d: break
                c.s.sendall(d)
            time.sleep(.3)
        except OSError: pass
        c.s.close(); c.w.close()
    with open(os.path.join(OUT, "video.h264"), "wb") as f:
        for _, _, p in c.video: f.write(p)
    json.dump(dict(marks=c.marks, frames=[t for t, conf, _ in c.video if not conf]), open(os.path.join(OUT, "marks.json"), "w")); return c


def stand_in():
    """answers a layout with a screen drawn for it (mock.py), 300 ms later"""
    import av, numpy as np
    from mock import screen
    certs = certificates(os.path.join(REPO, "build", "host", "certs-desk")); l = socket.create_server(("127.0.0.1", 0)); p = Phone(os.path.join(certs, "phone.pem"), os.path.join(certs, "phone.key"))
    enc = av.CodecContext.create("libx264", "w"); enc.width, enc.height, enc.pix_fmt = W, H, "yuv420p"; enc.time_base = __import__("fractions").Fraction(1, 30); enc.options = dict(preset="ultrafast", tune="zerolatency", profile="baseline"); enc.gop_size = 30

    def run():
        s, _ = l.accept(); s.settimeout(.005); opened = False; area = (0, 0, 326, 326); cov = menu = 0; n = 0; due = 0; seen = 0; todo = None; touches = 0; pic = None
        while True:
            try:
                d = s.recv(65536)
                if not d: return
                p.feed(d)
            except (TimeoutError, ConnectionError): pass
            except Exception: return
            now = time.monotonic()
            if p.services and not opened: opened = True; p.open_all(); p.message(1, 0x8001, pb((1, 1), (2, 0)))
            for c, _, k, m in p.got[seen:]:
                if (c, k) == (1, 0x8009):
                    u = unpb(one(m, 1)); g = dict(unpb(one(u, 1))); todo = (now + .3, tuple(g[i] for i in (1, 2, 3, 4)), dict(unpb(one(u, 2, b""))).get(1, 0))
            seen = len(p.got)
            if todo and now >= todo[0]: _, area, cov = todo; todo = None; pic = None; menu = 0
            for a, _, pts in p.touches[touches:]:
                if a == 0 and 0 <= pts[0][0] <= 64: menu = 1; pic = None      # this one counts from the margin it has now
            touches = len(p.touches)
            if opened and now >= due and len(p.services) and p.last(1, 0x8008):
                due = now + 1 / 15
                if pic is None: pic = screen(W, H, area, cov, menu)
                f = av.VideoFrame.from_image(pic); f.pts = n
                for k in enc.encode(f):
                    d = bytes(k)
                    p.data(1, int(now * 1e6) & 0x7FFFFFFF, d)
                n += 1
            if p.out:
                try: s.sendall(p.out)
                except OSError: return
                p.out = b""
    threading.Thread(target=run, daemon=True).start(); return l.getsockname()[1]


if __name__ == "__main__": drive(stand_in() if SELF else 5277)

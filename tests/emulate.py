#!/usr/bin/env python3
"""Runs build/pkg/AAProdigy.exe, the very file for the unit, in an ARM emulator, with the stand-in phone (phone.py) on its cable.

  python tests/emulate.py <1..46, 101..120, 132..155> [-v]     one of the stories below; tests/run.py runs them all at once
  on the processor of an IHU 3.0; with CPU=A15 in the environment on that of a 3.2
  needs: pip install unicorn

Windows CE, Qt, OpenGL ES, the USB driver, the decoder and the car are stand-ins written here from what was read out of the unit's
files. So this shows that the program does what it should with them, not that the unit behaves like them. Time is made up."""
import io
import os
import random
import re
import shutil
import struct
import sys
import time

from PIL import Image
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import *

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tests"))
from phone import Phone, one, pb, unpb  # noqa: E402
import second  # noqa: E402

STORY = sys.argv[1] if len(sys.argv) > 1 else "1"
VERBOSE = "-v" in sys.argv
PKG = os.path.join(HERE, "build", "pkg")
TEST = os.path.join(HERE, "build", "ihu", "test.exe") if STORY in ("106", "107", "113", "119", "135", "139", "140", "141", "149") else None      # python build.py test: with stand-ins for the map's decoder and surface
CPU = os.environ.get("CPU", "A9")                        # A9: the processor of an IHU 3.0; A15: of a 3.2
OUT = os.path.join(HERE, "build", "emulate", CPU + "-" + STORY)
CERTS = os.path.join(HERE, "build", "host", "certs")
UNIT = os.path.join(OUT, "unit")
APP = "\\HDD3\\Qt\\0x000000da\\app\\"
DATA = os.path.join(UNIT, "HDD3", "Qt", "0x000000da", "data")
STUBS, HEAP, HEAP_SIZE, STACKS, STACK, BACK = 0x70000000, 0x20000000, 0x08000000, 0x60000000, 0x100000, 0x700FFF00
R = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
NEVER = float("inf")
rnd = random.Random(int(STORY))

shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.dirname(DATA))
shutil.copytree(PKG, os.path.join(UNIT, "HDD3", "Qt", "0x000000da", "app"))
if (CPU, STORY) != ("A15", "16"): os.makedirs(os.path.join(UNIT, "Temp"))                # memory on the unit: empty after every restart
if STORY not in "14":                                  # those get the certificate from a stick
    os.makedirs(DATA)
    for a, b in (("own.pem", "user-cert.pem"), ("own.key", "user-key.pem")): shutil.copy(os.path.join(HERE, "build", "host", a), os.path.join(DATA, b))

uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
uc.ctl_set_cpu_model({"A9": UC_CPU_ARM_CORTEX_A9, "A15": UC_CPU_ARM_CORTEX_A15}[CPU])
uc.reg_write(UC_ARM_REG_C1_C0_2, uc.reg_read(UC_ARM_REG_C1_C0_2) | (0xF << 20))
uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
u32 = lambda a: struct.unpack("<I", uc.mem_read(a, 4))[0]
i32 = lambda a: struct.unpack("<i", uc.mem_read(a, 4))[0]
s32 = lambda v: v - (1 << 32) if v >> 31 else v
w32 = lambda a, *v: uc.mem_write(a, struct.pack("<%dI" % len(v), *[x & 0xFFFFFFFF for x in v]))


def cstr(a):
    b = b""
    while b"\0" not in b: b += bytes(uc.mem_read(a + len(b), 16))
    return b[:b.index(b"\0")].decode("latin-1")


def wstr(a, n=None):
    out = ""
    while n is None or len(out) < n:
        c = struct.unpack("<H", uc.mem_read(a + 2 * len(out), 2))[0]
        if n is None and not c: break
        out += chr(c)
    return out


wput = lambda a, t: uc.mem_write(a, t.encode("utf-16le") + b"\0\0")

# ---- memory ----
uc.mem_map(HEAP, HEAP_SIZE)
uc.mem_map(STUBS, 0x100000)
uc.mem_map(STACKS, 96 * STACK)
heap_at, sizes, spare = HEAP, {}, {}


def alloc(n):
    global heap_at
    n = max(8, (n + 7) & ~7)
    if spare.get(n):
        a = spare[n].pop(); uc.mem_write(a, b"\0" * n)
    else:
        a, heap_at = heap_at, heap_at + n + 16
        assert heap_at < HEAP + HEAP_SIZE, "out of memory"
        uc.mem_write(a + n, b"\xA5" * 16)                # a fence behind each block
    sizes[a] = n
    return a


def fences():
    return [hex(a) for a, n in sizes.items() if bytes(uc.mem_read(a + n, 16)) != b"\xA5" * 16]


# ---- the program ----
thumb_threads = []                                     # threads begun at Thumb code
exe = open(TEST or (os.path.join(HERE, "build", "ihu", "AAProdigyService.exe") if STORY == "109" else os.path.join(PKG, "AAProdigy.exe")), "rb").read()
pe = struct.unpack_from("<I", exe, 0x3C)[0]
opt = pe + 24
entry, base = struct.unpack_from("<I", exe, opt + 16)[0], struct.unpack_from("<I", exe, opt + 28)[0]
size = (struct.unpack_from("<I", exe, opt + 56)[0] + 0xFFF) & ~0xFFF
uc.mem_map(base, size)
for i in range(struct.unpack_from("<H", exe, pe + 6)[0]):
    vs, va, rs, ro = struct.unpack_from("<4I", exe, opt + struct.unpack_from("<H", exe, pe + 20)[0] + 40 * i + 8)
    uc.mem_write(base + va, exe[ro:ro + min(rs, vs)])
names, by_name = [], {}


def stub(name):
    if name not in by_name:
        by_name[name] = STUBS + 4 * len(names)
        uc.mem_write(by_name[name], b"\x70\x47\x00\xbf")      # bx lr
        names.append(name)
    return by_name[name] | 1


o = base + struct.unpack_from("<I", exe, opt + 104)[0]
while u32(o + 12):
    ilt, iat, k = base + (u32(o) or u32(o + 16)), base + u32(o + 16), 0
    while u32(ilt + 4 * k):
        n = cstr(base + u32(ilt + 4 * k) + 2)
        w32(iat + 4 * k, alloc(32) if n.startswith("?staticMetaObject") else stub(n))
        k += 1
    o += 20

# ---- threads: one runs until it waits ----
now, stop = 1000.0, None
threads, current, stacks = [], None, list(range(96))


class Thread:
    def __init__(self, fn, args, name, reserved=0):
        self.name, self.wake, self.on, self.then, self.reserved = name, now, None, None, reserved or 0x100000
        self.place = stacks.pop(0)
        self.low = STACKS + STACK * self.place
        self.top = self.low + STACK - 64
        uc.mem_write(self.low, b"\xCD" * (STACK - 64))
        for r in R: uc.reg_write(r, 0)
        for r, a in zip(R, args): uc.reg_write(r, a & 0xFFFFFFFF)
        sp = self.top
        for i, a in enumerate(args[4:]): w32(sp + 4 * i, a)
        uc.reg_write(UC_ARM_REG_SP, sp)
        uc.reg_write(UC_ARM_REG_LR, BACK | 1)
        uc.reg_write(UC_ARM_REG_PC, fn)
        self.ctx, self.pc = uc.context_save(), fn

    def used(self):
        b = bytes(uc.mem_read(self.low, STACK - 64))
        return len(b) - (len(b) - len(b.lstrip(b"\xCD")))


def run(t, result=None):
    global current, stop
    current, stop = t, None
    uc.context_restore(t.ctx)
    if result is not None: uc.reg_write(R[0], result & 0xFFFFFFFF)
    try: uc.emu_start(t.pc, BACK)
    except UcError as e:
        print("CRASH in", t.name, e, "pc %x lr %x sp %x" % tuple(uc.reg_read(r) for r in (UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP)))
        raise
    if stop is None:
        t.wake = NEVER
        if t in threads: threads.remove(t); stacks.append(t.place)
        return "ended"
    t.pc = uc.reg_read(UC_ARM_REG_LR)
    t.ctx = uc.context_save()
    return stop


def pause(why, until, on=None, then=None):
    """on: a condition that ends the wait early; then: called at its end, gives what the function returns"""
    global stop
    assert not in_call, "the GUI thread waits in " + why
    stop = why
    current.wake, current.on, current.then = until, on, then
    uc.emu_stop()


in_call = 0


def call(fn, *args):
    """calls a function of the program on the GUI thread, which waits in exec()"""
    global in_call, current
    before, current = current, gui
    uc.context_restore(gui.ctx)
    for r, v in zip(R, args): uc.reg_write(r, v & 0xFFFFFFFF)
    if args[4:]:                                       # the rest on the stack
        sp = (uc.reg_read(UC_ARM_REG_SP) - 4 * len(args)) & ~7; uc.reg_write(UC_ARM_REG_SP, sp)
        for i, a in enumerate(args[4:]): w32(sp + 4 * i, a)
    uc.reg_write(UC_ARM_REG_LR, BACK | 1)
    in_call = 1
    uc.emu_start(fn, BACK)
    in_call = 0; current = before
    return uc.reg_read(R[0])


# ---- the stand-ins ----
files, events, next_handle, locks, last_error = {}, {}, 100, {}, 0
props, links, timers, full_asked, drawn, updates, tiles = {}, {}, {}, [], {}, 0, []
sub_rows = []                                        # every glTexSubImage2D: the texture, its first row, how many
layout = (0, 0, 0, 0, 0, 0, 0)
resume, clock_ahead = 0x32F300, 0                      # by the car or not is the lowest byte, as seen in a car; how far the clock has run ahead of the ticks, in s
mutexes = {}
missing = set()                                        # functions that a GetProcAddress does not find
gl_calls = {}


class Car:
    sound_free, second_free, mic_free, mic_works, mic_flows, listener, hu, night = True, False, True, True, True, 0, 0, 0
    place, place_asked = 0, 0                          # who hears the position; whether it was asked for
    signal, signals = 0, False                         # day or night as the car tells it: 0 not yet, 1 day, 2 night; whether anybody listens
    log, played, mic_open, mic_add, ends = [], {}, 0, [], {}
    mode = 2                                           # of the display; 12: a picture is on the unit's video plane
    view, theme = 2, 0                                 # what the car's menu has the driver display show, and its look
    decodes = False                                    # on an IHU 3.0: the car's own decoder is at work, in another program, so its named events exist


class Usb:                                             # aoap.dll and the bus, as read
    phone, connected, there, ident, known, registered = None, False, False, None, [], None
    # as in the car: a phone nobody wants is DUM0:; the driver's named events wake one listener; the car's own app begins when it hears of a phone
    events, stock_on, stock_first, stolen, place = {}, False, 0, 0, 0
    # and: it empties the driver's list of phones when one goes that it has not reset itself (seen in the car's log of 26 December), and lets go of a phone
    # whose switch-over it was told of, but which it then does not get
    enum_at, delete_at, disable_at, deleted, results, known_first = 0, 0, 0, 0, [], 0
    timeout, size, resets, accessory_resets, stock = 60000, 0x4000, 0, 0, False
    refuses, deaf, back_at = False, False, 0
    view = False                                         # the service's story: the app runs as well
    unheard, reset_at, talk_at = 0, 0, 0                # when an event nobody waits for goes to the car's app; when the accessory was last reset, and read from
    beside = None                                      # a phone in the other socket, DUM3:, which the driver does not care for: a reset does nothing


class Air:                                             # the Wi-Fi network: what the phone's address answers
    gateway, server, phone, open, tried, blocked, silent = "", False, None, False, 0, False, False
    rule, wants, registered, urls = False, None, "", []    # the rule in the firewall; what has to be registered; what is
    server_ip = ""                                     # the address that answers when it is not the gateway (a module in between)
    hop2 = ""                                          # what a time-to-live-2 echo finds (the phone behind the module); "" = no reply


class Decoder:
    comp, cb, state, ports, buffers, inputs, free_out, log, broken, pictures, tallest = 0, 0, 1, {}, {0: [], 1: []}, [], [], [], 0, 0, 4096


def real(path): return os.path.join(UNIT, *[p for p in path.split("\\") if p])
def arg(i): return uc.reg_read(R[i]) if i < 4 else u32(uc.reg_read(UC_ARM_REG_SP) + 4 * (i - 4))


def handle(v):
    global next_handle
    next_handle += 4
    files[next_handle] = v
    return next_handle


def variant(a):
    kind, v = u32(a), u32(a + 4)
    return s32(v) if kind == 1 else wstr(u32(v))


def later(fn, *args):                                  # on a thread of its own, made when nothing else runs
    pending.append((fn, args))


def find_data(a, path, name):
    st = os.stat(os.path.join(path, name))
    d = os.path.isdir(os.path.join(path, name))
    uc.mem_write(a, b"\0" * 560)
    w32(a, 0x10 if d else 0x80); w32(a + 28, 0, st.st_size)
    wput(a + FIND_NAME, name)


FIND_NAME = 40                                         # Windows CE has dwOID in front of the name


black_from = 0                                         # what a phone does with the part of the small view that is hidden


still = None                                           # (m, top, bottom): the decoder's next pictures are picture m again, but for these rows of brightness
def picture(n, w, h, row, rows):
    """what the decoder makes of the n-th picture: every point tells where it is"""
    if still:
        m, top, bottom = still; ya, ua = picture_plain(m, w, h, row, rows); yb, ub = picture_plain(n, w, h, row, rows)
        return ya[:top * row] + yb[top * row:bottom * row] + ya[bottom * row:], ua[:top // 2 * row] + ub[top // 2 * row:bottom // 2 * row] + ua[bottom // 2 * row:]
    return picture_plain(n, w, h, row, rows)
def picture_plain(n, w, h, row, rows):
    y = bytearray(row * rows)
    line = bytes((x * 3 + 7 * n) & 255 for x in range(row))
    if black_from: h = black_from; y[row * h:] = b"\x10" * (len(y) - row * h)
    for i in range(h): y[i * row:(i + 1) * row] = line[i % 64:] + line[:i % 64]
    uv = bytearray(row * rows // 2)
    pair = bytes((x * 5 + n) & 255 for x in range(row))
    for i in range(h // 2): uv[i * row:(i + 1) * row] = pair[2 * (i % 32):] + pair[:2 * (i % 32)]
    return bytes(y), bytes(uv)


VIDEO, unit30 = 0x40000000, None                       # an IHU 3.0: its video memory as the program sees it, and its second processor


def make_30(plane=False, **k):
    """plane: as the unit comes, with its own filters and video plane (graph30.c); otherwise the setting that asks for vdp.c"""
    global unit30
    if STORY not in ("139", "140", "141", "142"): Plane.fails = "DTD1:"      # a unit without that driver: the map goes into the car's own two buffers
    missing.add("libomxr_core.dll"); uc.mem_map(VIDEO, second.SIZE)
    if not plane: os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "a", newline="").write("decoder_30 = 1\r\n")
    unit30 = second.Second(uc.mem_read, uc.mem_write, VIDEO, lambda name: events.__setitem__(Usb.events[name], True), picture, **k)
    return unit30


def omx_state(new):
    Decoder.state = new
    Decoder.log.append(("state", new))
    later(u32(Decoder.cb), Decoder.comp, 0, 0, 0, new, 0)


class Plane:
    """The driver display's plane as DTD.dll and GraphicsLib.dll have it: two addresses in registers, of which `front` says the one that is
    read; memory by its physical address, seen by the program 0x20000000 below; the car's own two buffers, which its navigation goes on
    flipping (nav). The display shows what it reads, so every write is checked: our own memory, whole, and not the piece on show."""
    ROOM, BYTES, APART = 0x130000, 640 * 480 * 4, 0x20000000
    size, number, kind = (640, 480), 2, 2                 # kind of the driver display: 1 is the 8-inch one, 2 the 12.3-inch one
    regs, cars, front = {0x1B6: 0x50000000, 0x1B7: 0x50130000}, [0x50000000, 0x50130000], 0
    regs[0x27D] = 0x20
    pieces, free, objects = {}, [0x50000000 + 0x130000 * i for i in range(2, 8)], {}
    fails, version, frames, calls, looks = "", "11.103", [], [], []
    old, at = False, 0x1B6                              # old: an IHU 3.0, whose object looks different; at: the first of the two registers
    lost = False                                          # its registers hold something else
    wrote = 0                                             # bytes copied into the display's memory

    mapped, goes = False, False

    def map():
        if Plane.mapped: return
        Plane.mapped = True; uc.mem_map(0x30000000, 0xA00000)
        for a in Plane.cars: uc.mem_write(a - Plane.APART, b"\x11" * Plane.BYTES)
    def shown(): return Plane.regs[0x1B6 + Plane.front]
    def whose(): a = Plane.shown(); return "hidden" if Plane.regs[0x27D] & 0xF0 != 0x20 else "car" if a in Plane.cars else "ours" if a in Plane.pieces.values() else "freed"
    def picture(): return bytes(uc.mem_read(Plane.shown() - Plane.APART, Plane.BYTES))
    def read(number):
        if number - Plane.at in (0, 1): return 0x12345670 if Plane.lost else Plane.regs[0x1B6 + number - Plane.at]
        assert Plane.old or number == 0x27D, "register %x" % number
        assert number < 0x280, "register %x" % number
        return Plane.regs[number] if number == 0x27D and not Plane.old else 0x7777
    def nav(): Plane.front ^= 1; Plane.looks.append(Plane.whose())      # the navigation has drawn, into its own memory, and flips

    def write(number, value):
        assert number - Plane.at in (0, 1), "register %x" % number
        number = 0x1B6 + number - Plane.at
        assert value in Plane.cars or value in Plane.pieces.values(), "the display is to read %x" % value
        Plane.regs[number] = value


def on_call(_uc, at, _size, _):
    global updates, last_error
    n = names[(at - STUBS) // 4]
    r = 0
    called.add(n)
    if n == "EnterCriticalSection":
        o = locks.get(arg(0))
        assert o is None or o[0] is current, "%s waits for a lock that %s holds while it sleeps" % (current.name, o[0].name)
        locks[arg(0)] = (current, (o[1] if o else 0) + 1)
        return
    if n == "LeaveCriticalSection":
        o = locks[arg(0)]
        assert o[0] is current
        locks[arg(0)] = (current, o[1] - 1) if o[1] > 1 else None
        return
    if n == "GetTickCount": r = int(now)
    elif n == "LocalAlloc": r = alloc(arg(1))
    elif n == "LocalFree": spare.setdefault(sizes.pop(arg(0)), []).append(arg(0))
    elif n == "memcpy": Plane.wrote += arg(2) if 0x30000000 <= arg(0) < 0x30A00000 else 0; uc.mem_write(arg(0), bytes(uc.mem_read(arg(1), arg(2)))); return
    elif n == "Sleep": return pause("Sleep", now + max(1, arg(0)))
    elif n == "CreateEventW":
        r = handle(None); events[r] = bool(arg(2)); last_error = 0
        if arg(3) and wstr(arg(3)).startswith("AAProdigy_"):     # the app's and its service's own: one for both, and there if either has made it
            name = wstr(arg(3)); last_error = 183 if name in Usb.events or (name == "AAProdigy_view" and Usb.view) else 0
            if name == "AAProdigy_view" and STORY == "109": pass
            elif name in Usb.events: events.pop(r); r = Usb.events[name]
            else: Usb.events[name] = r
        elif arg(3): last_error = 0 if wstr(arg(3)).startswith("AVCDEC") and not Car.decodes else 183; Usb.events[wstr(arg(3))] = r; assert wstr(arg(3)) in ("AOA_DEVICEATTACH_EVENT", "AOA_DATA_RECV_EVENT", "AOA_AOAPCMD_COMPLETE_EVENT") or wstr(arg(3)).startswith("AVCDEC"), "the car's app needs to hear this one"
    elif n == "WaitForMultipleObjects":
        hs = [u32(arg(1) + 4 * i) for i in range(arg(0))]; ms = arg(3); assert not arg(2)

        def which():
            for i, h in enumerate(hs):
                if events[h]: events[h] = False; return i
            return 258
        return pause("Wait", NEVER if ms == 0xFFFFFFFF else now + ms, lambda: any(events[h] for h in hs), which)
    elif n == "EventModify": events[arg(0)] = arg(1) == 3; r = 1; assert arg(1) in (2, 3)
    elif n == "WaitForSingleObject":
        e, ms = arg(0), arg(1)
        if e in mutexes: assert mutexes[e] is None, "a mutex is held while its thread sleeps"; mutexes[e] = current; uc.reg_write(R[0], 0); return

        def end():
            if events[e]: events[e] = False; return 0
            return 258
        return pause("Wait", NEVER if ms == 0xFFFFFFFF else now + ms, lambda: events[e], end)
    elif n == "InitializeCriticalSection": pass
    elif n == "CeGenRandom": uc.mem_write(arg(1), rnd.randbytes(arg(0))); r = 1
    elif n == "GetSystemTime": uc.mem_write(arg(0), struct.pack("<8H", 2026, 12, 6, 26, 9, 5, 7, 0))
    elif n == "CreateMutexW": r = handle("mutex"); mutexes[r] = None; last_error = 0
    elif n == "ReleaseMutex": assert mutexes[arg(0)] is current; mutexes[arg(0)] = None; r = 1
    elif n == "MoveFileW":
        a, b = real(wstr(arg(0))), real(wstr(arg(1)))
        if os.path.exists(a) and not os.path.exists(b): os.rename(a, b); r = 1
    elif n == "GetLocalTime": s = 45015 + clock_ahead + int(now) // 1000; uc.mem_write(arg(0), struct.pack("<8H", 2026, 12, 0, 25 + s // 86400, s // 3600 % 24, s // 60 % 60, s % 60, 0))
    elif n == "CreateFileMappingW":                      # only what the unit has made may be opened; nothing new may stay
        assert arg(0) == 0xFFFFFFFF and arg(2) == 4
        if wstr(arg(5)) == "AAProdigy_hud": assert arg(4) == 4096; Hud.at = Hud.at or alloc(4096); shared["AAProdigy_hud"] = Hud.at
        r = handle(None); maps[r] = shared.get(wstr(arg(5))); last_error = 183 if maps[r] else 0
    elif n == "MapViewOfFile": r = maps[arg(0)]; assert arg(1) == 4 or (arg(1) == 6 and r == Hud.at), "only for reading"
    elif n == "OpenProcess": assert arg(2) == 0x777; r = handle("DIMManager")
    elif n == "CeLoadLibraryInProcess":
        assert files[arg(0)] == "DIMManager"; Hud.loads.append(wstr(arg(1))); Hud.marked = os.path.exists(os.path.join(DATA, "hud.try")); Hud.runs = Hud.loadable; r = 0x5550000 if Hud.loadable else 0; last_error = 193
    elif n.startswith("?GetHeadUpDisplay"): Hud.asked += 1; r = Hud.kind
    elif n == "UnmapViewOfFile": assert arg(0) in shared.values(); r = 1
    elif n == "GetLastError": r = last_error
    elif n == "SetLastError": last_error = arg(0)
    elif n == "GlobalMemoryStatus": w32(arg(0), 32, 40, 512 << 20, 300 << 20, 0, 0, 1 << 30, 900 << 20)
    elif n == "GetDiskFreeSpaceExW": w32(arg(1), 1 << 30, 0); r = 1
    elif n == "GetModuleFileNameW": wput(arg(1), APP + "AAProdigy.exe"); r = len(APP) + 14
    elif n == "MultiByteToWideChar":
        t = cstr(arg(2)).encode("latin-1").decode("utf-8", "replace"); assert len(t) < arg(5); wput(arg(4), t); r = len(t) + 1
    # files
    elif n == "CreateFileW":
        name, w, how = wstr(arg(0)), arg(1) & 0x40000000, arg(4)
        if name == "AOA1:": r = handle("aoa") if not missing & {"AOA1:"} else 0xFFFFFFFF; last_error = 2 if r == 0xFFFFFFFF else 0
        elif name == "DTD1:": r = handle("dtd") if "DTD1:" not in Plane.fails else 0xFFFFFFFF; last_error = 55
        elif name in ("VDP1:", "CPM1:"): r = handle(name) if unit30 and unit30.open(name) else 0xFFFFFFFF; last_error = 0 if r != 0xFFFFFFFF else 55
        elif name.startswith("DUM"):
            there = name == "DUM%d:" % Usb.place and Usb.there and not Usb.connected and not Usb.back_at and not Usb.enum_at
            r = handle("dum") if there else handle("beside") if name == "DUM3:" and Usb.beside else 0xFFFFFFFF; last_error = 0 if r != 0xFFFFFFFF else 55
        else:
            p = real(name)
            try: r = handle(open(p, "rb" if not w else "r+b" if how == 4 and os.path.exists(p) else "w+b"))
            except OSError: r, last_error = 0xFFFFFFFF, 2
    elif n == "ReadFile":
        f = files[arg(0)]
        if f == "aoa": return aoa_read()
        d = f.read(arg(2)); uc.mem_write(arg(1), d); w32(arg(3), len(d)); r = 1
    elif n == "WriteFile":
        f, d = files[arg(0)], bytes(uc.mem_read(arg(1), arg(2)))
        if f == "aoa":
            assert len(d) <= 0x4000, "too much for the driver"
            if Usb.connected and not Usb.deaf: Usb.phone.feed(d); w32(arg(3), len(d)); r = 1
            else: w32(arg(3), 0); last_error = 1167
        elif "note" in Plane.fails and f.name.endswith("plane.own"): w32(arg(3), 0); last_error = 112      # the disk is full
        else: f.write(d); w32(arg(3), len(d)); r = 1
    elif n == "SetFilePointer": files[arg(0)].seek(s32(arg(1)), arg(3)); r = files[arg(0)].tell()
    elif n == "GetFileSize": files[arg(0)].flush() if files[arg(0)].writable() else 0; r = os.fstat(files[arg(0)].fileno()).st_size
    elif n == "FlushFileBuffers": files[arg(0)].flush(); r = 1
    elif n == "CloseHandle":
        f = files.pop(arg(0), None); r = 1
        if f in ("VDP1:", "CPM1:"): unit30.close(f)
        elif hasattr(f, "close"): f.close()
    elif n == "DeleteFileW":
        try: os.remove(real(wstr(arg(0)))); r = 1
        except OSError: pass
    elif n == "CreateDirectoryW":
        try: os.mkdir(real(wstr(arg(0)))); r = 1
        except OSError: pass
    elif n == "GetFileAttributesW":
        p = real(wstr(arg(0))); r = 0xFFFFFFFF if not os.path.exists(p) else 0x10 if os.path.isdir(p) else 0x80
    elif n == "FindFirstFileW":
        d, _, pat = wstr(arg(0)).rpartition("\\")
        d = real(d); pat = pat.rstrip("*").lower()
        got = sorted(f for f in os.listdir(d) if f.lower().startswith(pat)) if os.path.isdir(d) else []
        if not got: r = 0xFFFFFFFF
        else: find_data(arg(1), d, got[0]); r = handle([d, got[1:]])
    elif n == "FindNextFileW":
        d, rest = files[arg(0)]
        if rest: find_data(arg(1), d, rest.pop(0)); r = 1
    elif n == "FindClose": files.pop(arg(0)); r = 1
    elif n == "wsprintfW":
        f, k, out, i = wstr(arg(1)), 2, "", 0
        while i < len(f):
            if f[i] != "%": out += f[i]; i += 1; continue
            j = i + 1
            while f[j] in "0123456789": j += 1
            out += wstr(arg(k)) if f[j] == "s" else ("%" + f[i + 1:j + 1]) % arg(k); k += 1; i = j + 1
        wput(arg(0), out); r = len(out)
    elif n == "CreateThread":
        t = Thread(arg(2), (arg(3),), "thread %d" % len(threads), arg(1)) if False else None
        thumb_threads.extend([hex(arg(2))] if arg(2) & 3 else [])
        born.append((arg(2), arg(3), arg(1), current)); w32(arg(5), 0x500 + len(born)); r = handle(None); born[-1] += (r,)
    elif n == "CeSetThreadPriority": r = 1
    elif n == "CeGetIdleTimeEx": r = int(arg(0) <= 2); w32(arg(1), int(now * (.6 if arg(0) == 1 else .25))) if r else None
    elif n == "AddVectoredExceptionHandler": Car.crash = arg(1); r = 1
    elif n == "LoadLibraryW": name = wstr(arg(0)); r = 0 if name in missing else handle(name); last_error = 126 if not r else 0
    elif n == "GetProcAddressW":
        name = wstr(arg(1)); r = 0 if name in missing else stub(name); asked.add((files.get(arg(0)), name))
    elif n in ("CreateToolhelp32Snapshot",): r = handle([arg(0)])
    elif n in ("Process32First", "Process32Next", "Module32First", "Module32Next"):
        s = files[arg(0)]
        have = (["nk.exe", "QtArbiter.exe", "AAProdigy.exe"] + (["AndroidAuto.exe"] if Usb.stock else []) + (["DIMManager.exe"] if Hud.there else [])) if n[0] == "P" else ["AAProdigy.exe", "Qt5Core.dll"]
        i = 0 if n.endswith("First") else s[1]
        s[1:] = [i + 1]
        if i < len(have):
            a = arg(1); assert u32(a) == (564 if n[0] == "P" else 1076), u32(a); wput(a + (36 if n[0] == "P" else 32), have[i]); r = 1
            if have[i] == "DIMManager.exe": w32(a + 8, 0x777)
    # the driver
    elif n == "DeviceIoControl" and files[arg(0)] in ("VDP1:", "CPM1:"): r = unit30.control(files[arg(0)], *[arg(i) for i in range(1, 6)])
    elif n == "DeviceIoControl" and files[arg(0)] == "dtd":
        code, a = arg(1), arg(2)
        if code == 0x12090003: r = int(wstr(a) == Plane.version and arg(3) == 14)
        elif code == 0x8000000C: assert arg(3) == arg(5) == 4; r = int("read" not in Plane.fails); w32(arg(4), Plane.read(u32(a))); w32(arg(6), 4)
        else:
            assert code == 0x80000008 and arg(3) == 4 + 12 * u32(a) and arg(5) == 16, hex(code)
            old, r = Plane.shown(), int("write" not in Plane.fails)
            if old in Plane.pieces.values() and Plane.frames and STORY in ("22", "25"): assert Plane.picture() == Plane.frames[-1][1], "painted while it was on show"
            for i in range(u32(a) if r else 0): assert u32(a + 12 + 12 * i) == 0xFFFFFFFF; Plane.write(u32(a + 4 + 12 * i), u32(a + 8 + 12 * i))
            if r and Plane.shown() not in Plane.cars:
                assert current is not gui and Plane.shown() != old, "the same buffer again"; Plane.frames.append((now, Plane.picture()))
    elif n == "DeviceIoControl": r = aoa_control(*[arg(i) for i in range(7)])
    elif n in ("FindFirstDevice", "FindNextDevice"):
        a = arg(2) if n == "FindFirstDevice" else arg(1); assert u32(a) == 1584
        names_ = ["AOA1:", "DSK1:", "WAV1:"]; Usb.listed = 0 if n == "FindFirstDevice" else Usb.listed + 1
        if Usb.listed < 3: wput(a + 12, names_[Usb.listed]); r = handle([None, 0]) if n == "FindFirstDevice" else 1
        else: r = 0
    elif n.startswith("?GetCurrentEvent@NUsbBasicSystem"):
        if Usb.event:
            a, (there, vid, pid, serial, h) = arg(1), Usb.event
            uc.mem_write(a, b"\0" * 0x338); w32(a + 0x1C, there); uc.mem_write(a + 0x22, struct.pack("<HH", vid, pid)); wput(a + 0x232, serial); w32(a + 0x334, h); r = 1
    elif n.startswith("?DisableDevice@NUsbBasicSystem"):
        assert arg(1) == Usb.handle and arg(2) == 1
        Usb.resets += 1; r = 1; bus_reset()
    # the network
    elif n in ("WSAStartup", "ioctlsocket", "setsockopt"): pass
    elif n == "IcmpCreateFile": r = 0xA00
    elif n == "IcmpSendEcho":                            # a time-to-live-limited echo: the hop that drops it names itself in the reply
        ttl = uc.mem_read(arg(4), 1)[0]                  # IP_OPTION_INFORMATION.Ttl
        hop = Air.gateway if ttl == 1 else Air.hop2 if ttl == 2 else ""
        if hop: uc.mem_write(arg(5), bytes(int(x) for x in hop.split("."))); w32(arg(5) + 4, 11013); r = 1   # ICMP_ECHO_REPLY: Address, then IP_TTL_EXPIRED_TRANSIT
    elif n == "IcmpCloseHandle": r = 1
    elif n == "WSAGetLastError": r = Air.error
    elif n == "socket": r = 0x900
    elif n == "closesocket": assert arg(0) != 0xFFFFFFFF; Air.open = False
    elif n == "GetAdaptersInfo":
        a = arg(0); assert u32(arg(1)) >= 0x500; uc.mem_write(a, b"\0" * 0x500); w32(a, a + 0x280)
        for at_, ip, gw in ((a, "169.254.1.2", "0.0.0.0"), (a + 0x280, "192.168.43.77" if Air.gateway else "0.0.0.0", Air.gateway or "0.0.0.0")):
            uc.mem_write(at_ + 0x10C, b"WLAN1"); uc.mem_write(at_ + 0x1B0, ip.encode()); uc.mem_write(at_ + 0x1D8, gw.encode()); w32(at_ + 0x1A0, 71)
    elif n == "connect":
        fam, port, *ip = struct.unpack(">HH4B", uc.mem_read(arg(1), 8)); Air.tried += 1; assert fam == 0x200 and port == 5277
        Air.ok = ".".join(map(str, ip)) == (Air.server_ip or Air.gateway) and Air.server
        need = Air.wants is None or Air.registered == Air.wants
        Air.ok = Air.ok and need and Air.rule and not Air.blocked
        r = 0xFFFFFFFF; Air.error = 10035 if need and Air.rule and not Air.blocked else 10013
        if Air.ok: Air.phone, Air.open = new_phone(), True
    elif n == "getsockopt": w32(arg(3), 0 if Air.ok else 10061)
    elif n == "select":
        rd, wr, bad, tv = arg(1), arg(2), arg(3), arg(4)
        for s_ in (rd, wr, bad):
            if s_: assert u32(s_) == 0 or u32(s_ + 4) != 0xFFFFFFFF, "NONE socket in select"

        def end():
            if wr and Air.ok: w32(bad, 0); return 1
            if wr: w32(wr, 0); return 1
            if not Air.open or Air.phone.out: w32(bad, 0); return 1
            return 0
        return pause("select", now + u32(tv) * 1000 + u32(tv + 4) // 1000, lambda: wr or not Air.open or Air.phone.out, end)
    elif n == "recv":
        assert arg(0) != 0xFFFFFFFF
        if not Air.open: r = 0
        else: k = min(arg(2), len(Air.phone.out), rnd.randint(1, 20000)); d, Air.phone.out = Air.phone.out[:k], Air.phone.out[k:]; uc.mem_write(arg(1), d); r = k
    elif n == "send":
        assert arg(0) != 0xFFFFFFFF
        if not Air.open: r, Air.error = 0xFFFFFFFF, 10054
        else: k = min(arg(2), rnd.randint(1, 9000)); Air.silent or Air.phone.feed(bytes(uc.mem_read(arg(1), k))); r = k
    # the decoder
    elif n in ("OMX_Init", "OMX_Deinit", "OMXR_SetLogMode"): pass
    elif n == "OMX_FreeHandle": Decoder.log.append(("freed", Decoder.state, sum(len(b) for b in Decoder.buffers.values())))
    elif n == "OMX_GetHandle":
        assert cstr(arg(1)) == "OMX.RENESAS.VIDEO.DECODER.H264"
        c = Decoder.comp = alloc(0x80); Decoder.cb = arg(3); Decoder.state = 1; Decoder.inputs = []; Decoder.free_out = []; Decoder.buffers = {0: [], 1: []}
        Decoder.ports = {0: [0x60, 0, 0, 0, 4, 2, 0x80000] + [0] * 17, 1: [0x60, 0, 1, 1, 6, 4, 1 << 20] + [0] * 17}
        for off, f in ((0x14, "omx.command"), (0x18, "omx.get"), (0x1C, "omx.set"), (0x38, "omx.allocate"), (0x3C, "omx.free"), (0x40, "omx.empty"), (0x44, "omx.fill")): w32(c + off, stub(f))
        w32(arg(0), c)
        if Decoder.broken: r = 0x80001000
    elif n == "omx.command": assert arg(1) == 0; omx_state(arg(2)) if arg(2) != 2 or Decoder.state == 3 else setattr(Decoder, "want_idle", True)
    elif n in ("omx.get", "omx.set"):
        what, a = arg(1), arg(2)
        if what == 0x01000004: assert u32(a) == 16; w32(a + 8, 2, 0)
        elif what == 0x02000001:
            assert u32(a) == 0x60
            p = Decoder.ports[u32(a + 8)]
            if n == "omx.get": w32(a, *p)
            elif u32(a + 52) > Decoder.tallest: r = 0x80001005
            else:
                p[:] = struct.unpack("<24I", uc.mem_read(a, 96))
                if p[2]: p[6] = p[14] * p[15] * 3 // 2
        elif what == 0x7F005000 and n == "omx.set": assert u32(a + 12) == 0
    elif n == "omx.allocate":
        port, room = arg(2), arg(4)
        b = alloc(0x4C); data = alloc(room); w32(b, 0x4C, 0, data, room); w32(arg(1), b); Decoder.buffers[port].append(b)
        if sum(len(x) for x in Decoder.buffers.values()) == 10 and getattr(Decoder, "want_idle", False): Decoder.want_idle = False; omx_state(2)
    elif n == "omx.free":
        assert Decoder.state == 1, "buffers freed in state %d" % Decoder.state
        b = arg(2); Decoder.buffers[arg(1)].remove(b)
        spare.setdefault(sizes.pop(u32(b + 8)), []).append(u32(b + 8)); spare.setdefault(sizes.pop(b), []).append(b)
    elif n == "omx.fill": assert u32(arg(1) + 0x10) == 0 and Decoder.state == 3, "fill in state %d" % Decoder.state; Decoder.free_out.append(arg(1)); decode()
    elif n == "omx.empty":
        b = arg(1); assert Decoder.state == 3
        Decoder.inputs.append((bytes(uc.mem_read(u32(b + 8), u32(b + 0x10))), u32(b + 0x38) | u32(b + 0x3C) << 32, u32(b + 0x40), b)); decode()
    # Qt
    elif n == "?fromWCharArray@QString@@SA?AV1@PBGH@Z":
        t = wstr(arg(1), arg(2)); a = alloc(2 * len(t) + 2); wput(a, t); w32(arg(0), a); r = arg(0)
    elif n.startswith("?utf16@"): r = u32(arg(0))
    elif n.startswith("?qInstallMessageHandler"): Car.qt_handler = arg(0)
    elif n.startswith("?fromLocalFile"): w32(arg(0), u32(arg(1))); r = arg(0)
    elif n.startswith("?setSource"): props["source"] = wstr(u32(arg(1)))
    elif n == "??0QVariant@@QAA@H@Z": w32(arg(0), 1, arg(1)); r = arg(0)
    elif n == "??0QVariant@@QAA@ABVQString@@@Z": s = alloc(4); w32(s, u32(arg(1))); w32(arg(0), 2, s); r = arg(0)
    elif n.startswith("?setProperty"): props[cstr(arg(1))] = variant(arg(2)); r = 1
    elif n.startswith("?rootObject"): r = 0x7000F000
    elif n.startswith("?connect@"): links[cstr(arg(2))[1:]] = (arg(3), cstr(arg(4))[1:], arg(5)); w32(arg(0), 1); r = arg(0)
    elif n.startswith("?startTimer"): timers[len(timers) + 1] = [arg(1), now + arg(1), arg(0)]; r = len(timers)
    elif n.startswith("?killTimer"): timers[arg(1)][1] = NEVER
    elif n.startswith("?timerId"): r = u32(arg(0))
    elif n.startswith("?update@"): updates += 1
    elif n.startswith("?exec@"): return pause("exec", NEVER)
    elif n == "?getWidgetAttribute@QIVIBuiltInSystemUI@@QBA?AUSystemUI_LayoutInfo@@XZ": w32(arg(1), *layout); r = arg(1)
    elif n.startswith("?requestFullScreenView"): full_asked.append(now)
    elif n.startswith("?requestGetStartUp"): w32(arg(1), resume, 0, 0, 0); r = arg(1)
    elif n.startswith("?registerApp"): tiles.append(wstr(u32(arg(1))))
    elif n.startswith("?type@QEvent"): r = u32(arg(0))
    elif n.startswith("?key@QKeyEvent"): r = u32(arg(0) + 4)
    elif n.startswith("?isAutoRepeat@QKeyEvent"): r = u32(arg(0) + 8)
    # the driver display's plane, see Plane
    elif n in ("NGFX_CreatePixmapSurface", "NGFX_DeletePixmapSurface", "NGFX_GetSurfaceInfo") or "NPrimarySurface@@" in n or "@NSurface@@" in n or "NUGMAccess@@" in n:
        Plane.map(); Plane.calls.append(n)
        if n in Plane.fails: r = 0
        elif n == "NGFX_CreatePixmapSurface":
            assert (arg(0), arg(1)) == (640, 480); r = alloc(0xF8); a = Plane.free.pop(0); Plane.pieces[r] = a; w32(arg(2), 640, 480, 0, a - Plane.APART, a - Plane.APART, 0)
        elif n == "NGFX_DeletePixmapSurface":
            a = Plane.pieces.pop(arg(0)); assert a not in (Plane.regs[0x1B6], Plane.regs[0x1B7]), "memory given back that the display reads"; Plane.free.append(a); r = 1
        elif n == "NGFX_GetSurfaceInfo": assert (arg(0), arg(1)) == (0, 1); w32(arg(2), 640, 480, 0, *[a - Plane.APART for a in Plane.cars], 0)
        elif n.startswith("??0NPrimary"): Plane.objects[arg(0)] = 1; r = arg(0)
        elif n.startswith("??1NPrimary"): Plane.objects.pop(arg(0))
        elif n.startswith("?Open@NPrimary"): assert arg(0) in Plane.objects and (arg(1), arg(2)) == (1, int(Plane.old)); w32(arg(0) + 8, 0x99 if Plane.old else Plane.number); w32(arg(0) + 0x20, *([0, 0] if Plane.old else Plane.cars)); r = 1
        elif n.startswith("?Show@"): assert arg(0) in Plane.objects and arg(1) == (0 if Plane.old else 0xFFFFFFFF); Plane.regs[0x27D] |= 0x20
        elif n.startswith("?GetWidth"): r = Plane.size[0]
        elif n.startswith("?GetHeight"): r = Plane.size[1]
        elif n.startswith("?GetCurrentDisplaying"): r = Plane.cars[Plane.front]; Plane.front ^= Plane.goes      # the navigation flips at the worst moment
        elif n.startswith("?GetCurrent3DRender"): r = Plane.pieces[arg(0)] if arg(0) in Plane.pieces else Plane.cars[Plane.front ^ 1]
        elif n.startswith("?Open@NUGM"): assert arg(1) in Plane.pieces.values() and arg(2) == Plane.BYTES; w32(arg(3), arg(1) - Plane.APART); r = 1
        elif n.startswith("?Close@NUGM"): r = 1
        elif n.startswith("??0NUGM"): r = arg(0)
        else: assert n.startswith("??1NUGM"), n
    elif n == "VirtualQuery" and STUBS <= arg(0) < STUBS + 0x100000: a = arg(0) & ~0xFFF; w32(arg(1), a, STUBS, 0x20, 0x1000, 0x1000 if a < STUBS + 0x20000 else 0x10000, 0x20, 0x20000); r = 28      # a library, 0x20000 bytes long
    elif n == "VirtualQuery":
        a = arg(0) & ~0xFFF
        hit = next(((lo, hi) for lo, hi, _ in uc.mem_regions() if lo <= a <= hi), None)
        if not hit: r = 0
        else:
            lo, hi = hit
            w32(arg(1), a, lo, 4, (hi + 1) - a, 0x1000, 4 if "VirtualQuery" not in Plane.fails else 2, 0x20000)
            r = 28
    # OpenGL ES
    elif n.startswith("gl"):
        gl_calls[n] = gl_calls.get(n, 0) + 1
        if n in ("glGetShaderiv", "glGetProgramiv"): w32(arg(2), 1)
        elif n == "glGetIntegerv": w32(arg(1), *((0, 0, 768, 1024) if arg(0) == 0x0BA2 else (4,) if arg(0) == 0x0CF5 else (7,)))
        elif n == "glGetVertexAttribiv": w32(arg(2), 0)
        elif n in ("glCreateShader", "glCreateProgram"): r = 5
        elif n == "glGetUniformLocation": r = {"y": 1, "c": 2, "part": 3, "a": 4, "b": 5, "r": 6}[cstr(arg(1))]
        elif n == "glUniform2fv": drawn[("at", arg(0))] = struct.unpack("<2f", uc.mem_read(arg(2), 8))
        elif n in ("glEnable", "glDisable") and arg(0) == 0x0BE2: drawn["blend"] = n == "glEnable"
        elif n == "glBlendFuncSeparate": drawn["mix"] = tuple(arg(i) for i in range(4))
        elif n == "glGenTextures": w32(arg(1), 11, 12)
        elif n == "glBindTexture": drawn["bound"] = arg(1)
        elif n == "glTexImage2D": drawn[drawn["bound"]] = (arg(3), arg(4), arg(6), bytes(uc.mem_read(arg(8), arg(3) * arg(4) * (2 if arg(6) == 0x190A else 1))))
        elif n == "glTexSubImage2D":                       # rows of the texture that is there: what the test looks at is the whole of it, as OpenGL would hold it
            k = 2 if arg(6) == 0x190A else 1; part = bytes(uc.mem_read(arg(8), arg(4) * arg(5) * k)); old = drawn.get(drawn["bound"]); sub_rows.append((drawn["bound"], arg(3), arg(5)))
            if old and (arg(2), arg(4), arg(6)) == (0, old[0], old[2]) and arg(3) + arg(5) <= old[1]: drawn[drawn["bound"]] = (old[0], old[1], old[2], old[3][:arg(3) * old[0] * k] + part + old[3][(arg(3) + arg(5)) * old[0] * k:])
            else: drawn[drawn["bound"]] = (arg(4), arg(5), arg(6), part)
        elif n == "glViewport": drawn["last"] = tuple(arg(i) for i in range(4))
        elif n == "glDrawArrays": drawn["at"] = drawn["last"]; drawn["mixed"] = drawn.get("mix") if drawn.get("blend") else None
    # sound: played at the speed of the clock
    elif n == "waveOutOpen": w32(arg(0), 77); f = struct.unpack("<HHI", uc.mem_read(arg(2), 8)); Car.rate, Car.out = f[2], arg(1); Car.log.append(("open", arg(1), f[2])); Car.played.setdefault(arg(1), bytearray())
    elif n in ("waveOutPrepareHeader", "waveInPrepareHeader", "waveOutUnprepareHeader", "waveInUnprepareHeader", "waveInStart", "waveInReset"): pass
    elif n == "waveOutReset": wave_done.clear()
    elif n == "waveOutWrite":
        a, length = u32(arg(1)), u32(arg(1) + 4)
        Car.played[Car.out] += bytes(uc.mem_read(a, length))
        Car.ends[0] = max(Car.ends.get(0, 0), now) + length / 4 / Car.rate * 1000
        wave_done.append((Car.ends[0], arg(1)))
    elif n == "waveOutClose": Car.log.append(("close",))
    elif n == "waveInOpen":
        if Car.mic_works: w32(arg(0), 78); Car.mic_open = 1; Car.log.append(("mic", arg(1))); Car.mic_at = now
        else: Car.log.append(("mic fails", arg(1))); r = 4
    elif n == "waveInClose": Car.mic_open = 0; Car.mic_add.clear()
    elif n == "waveInAddBuffer": Car.mic_add.append(arg(1))
    # the firewall, and the unit's network framework
    elif n == "FwpmEngineOpen0": assert u32(arg(3) + 24) == 1, "not a dynamic session"; w32(arg(4), 0x6000)
    elif n == "FwpmSubLayerAdd0": assert uc.mem_read(arg(1) + 40, 2) == b"\xff\xff"
    elif n == "FwpmFilterAdd0":
        a, c = arg(1), u32(arg(1) + 84)
        assert (u32(a + 24), u32(a + 80), u32(a + 88)) == (8, 2, 0x1002) and (u32(c + 20), u32(c + 24)) == (1, 6) and (u32(c + 28 + 20), u32(c + 28 + 24)) == (2, 5277), "the rule"
        Air.rule = True; w32(arg(3), 9, 0)
    elif n == "?GetInstance@QVICIFStreamCore@@SAPAV1@XZ": r = 0x7000F200
    elif n.startswith("?SetOnEventCallback@QVICIFStreamCore"): assert current is gui; Air.cb = arg(1); r = 1
    elif n.startswith("?SetOffEventCallback@QVICIFStreamCore"): r = 1
    elif n.startswith("?RequestStreamConnection"): t = arg(1); Air.url = bytes(uc.mem_read(u32(t), u32(t + 4))).decode(); Air.urls.append(Air.url); assert (arg(2), arg(3)) == (1, 0); r = 1
    elif n.startswith("?RequestStreamControl"): Air.registered = "" if arg(1) else Air.url; r = 1
    # the driver display, and the unit's QImage
    elif n == "?Initialize@QVICIFBuiltInDIM@@QAAXXZ": assert arg(0) == 0x7000F100; Dim.ready = True
    elif n.startswith("?RequestSetNowPlayingInfo@QVICIFBuiltInDIM"):
        assert Dim.ready and arg(0) == 0x7000F100, "not begun"
        s = []
        for i in range(1, 6): t = arg(i); assert u32(t), "the unit refuses an address of 0"; n = u32(t + 4); b = bytes(uc.mem_read(u32(t), n or 1)); assert b.find(0) == len(b) - 1, "the car copies %d bytes and reads on to a 0: %r" % (n, b); s.append(b[:-1].decode())
        r = int(Dim.takes); Dim.asked.append(now)
        if r: Dim.shown.append((now, s[:4], s[4], open(real(s[4]), "rb").read() if s[4] else b""))
    # writing drawn by the unit's Qt, src/words.c. Only by the page's thread
    elif n == "?fromUtf8@QString@@SA?AV1@PBDH@Z": t = bytes(uc.mem_read(arg(1), 200)).split(b"\0")[0].decode("utf-8"); a = alloc(2 * len(t) + 2); wput(a, t); w32(arg(0), a); r = arg(0)
    elif n == "??0QImage@@QAA@HHW4Format@0@@Z": assert current is gui and arg(3) == 6; Ink.size = arg(1), arg(2); Ink.at = Ink.at or alloc(arg(1) * arg(2) * 4); Ink.alive += 1; r = arg(0)
    elif n == "?fill@QImage@@QAAXI@Z": assert arg(1) == 0; uc.mem_write(Ink.at, bytes(Ink.size[0] * Ink.size[1] * 4))
    elif n == "?constBits@QImage@@QBAPBEXZ": r = Ink.at
    elif n == "?bytesPerLine@QImage@@QBAHXZ": r = Ink.size[0] * 4
    elif n == "??0QFont@@QAA@ABVQString@@HH_N@Z": Ink.font = wstr(u32(arg(1))); Ink.alive += 1; r = arg(0)
    elif n == "?setPixelSize@QFont@@QAAXH@Z": Ink.high = arg(1)
    elif n in ("??0QFontMetrics@@QAA@ABVQFont@@@Z", "??0QPainter@@QAA@PAVQPaintDevice@@@Z"): Ink.alive += 1; r = arg(0)
    elif n in ("??1QFont@@QAA@XZ", "??1QFontMetrics@@QAA@XZ", "??1QPainter@@QAA@XZ"): Ink.alive -= 1
    elif n == "??0QColor@@QAA@W4GlobalColor@Qt@@@Z": assert arg(1) in (3, 19); r = arg(0)
    elif n.startswith("?elidedText@QFontMetrics@@"): w32(arg(1), u32(arg(2))); assert arg(3) == 1; r = arg(1)
    elif n in ("?setFont@QPainter@@QAAXABVQFont@@@Z", "?setPen@QPainter@@QAAXABVQColor@@@Z"): pass
    elif n == "?drawText@QPainter@@QAAXHHABVQString@@@Z":
        Ink.drawn.append((wstr(u32(arg(3))), Ink.high)); assert arg(1) == 0 and Ink.font == "VolvoSansGlobal Medium"
        for y in range(arg(2) - 45, arg(2)): uc.mem_write(Ink.at + y * Ink.size[0] * 4, b"\xff" * 600)
    elif n == "??0QImage@@QAA@XZ": Dim.image = None; w32(arg(0), 0x51, 0x52, 0x53); r = arg(0)
    elif n.startswith("?loadFromData@QImage"):
        try: Dim.image = Image.open(io.BytesIO(bytes(uc.mem_read(arg(1), arg(2))))).convert("RGB"); Dim.points = Dim.image.load(); r = 1
        except OSError: r = 0
    elif n == "?width@QImage@@QBAHXZ": r = Dim.image.width
    elif n == "?height@QImage@@QBAHXZ": r = Dim.image.height
    elif n.startswith("?pixel@QImage"): c = Dim.points[arg(1), arg(2)]; r = 0xFF000000 | c[0] << 16 | c[1] << 8 | c[2]
    elif n == "??1QImage@@UAA@XZ": Dim.freed += 1
    # the driver display's map: tests/cluster_stub.c
    elif n == "test_dec_open": assert not Map.dec; Map.dec = r = int(Map.can_open)
    elif n == "test_dec_close": assert Map.dec; Map.dec = 0; Map.log.append("dec closed")
    elif n == "test_dec_push":
        assert Map.dec; d = bytes(uc.mem_read(arg(0), arg(1))); Map.got.append(d); Map.by = current
        v = Map.answers.pop(0) if Map.answers else 1
        return pause("the map's decoder", now + Map.takes, lambda: False, lambda: v)
    elif n == "test_out_open": assert Map.by is current and not Map.out; Map.out = r = 1
    elif n == "test_out_draw": assert Map.out and Map.by is current; Map.drawn.append([arg(i) for i in range(4)]); Map.last.append(len(Map.got)); v = int(Map.can_draw); return pause("the driver display", now + Map.draws, lambda: False, lambda: v)
    elif n == "test_out_close": assert Map.out and Map.by is current; Map.out = 0; Map.log.append("out closed")
    # QtVictoriaIF, AppSettingLib
    elif n.startswith("?GetInstance@QVICIF"): r = 0x7000F100
    elif n.startswith("?SetOnEventCallback@QVICIFLocation"): Car.place = arg(1); r = 1
    elif n.startswith("?RequestGNSSData@QVICIFLocation"): Car.place_asked = arg(1); r = 1
    elif n.startswith("?SetOnEventCallback"): Car.listener = arg(1); r = 1
    elif n.startswith("?AddEventCallback@QVICIFHUInfo"): Car.hu = arg(1); r = 1
    elif n.startswith(("?RequestAudioOutputE", "?RequestAudioOutputI", "?RequestAudioInputE")):       # it asks the listener, on the same thread, before it returns
        if "InputE" in n: Car.log.append(("claims", "microphone"))
        slot, yes = (4, Car.sound_free) if "OutputE" in n else (1, Car.second_free) if "OutputI" in n else (10, Car.mic_free)
        uc.reg_write(R[0], Car.listener); uc.reg_write(R[1], int(yes)); uc.reg_write(UC_ARM_REG_PC, u32(u32(Car.listener) + 4 * slot))
        return
    elif n.startswith("?RequestStartNoiseCanceler"): Car.log.append(("mode", "microphone")); r = 1
    elif n.startswith("?ReleaseAudio"): Car.log.append(("gives", n[13:25])); r = 1
    elif n.startswith("?GetWaveDeviceId"): w32(arg(2), 5 if arg(1) == 4 else 20 + arg(1)); r = 1
    elif n.startswith("?RequestSetMuteStatus"): Car.log.append(("mute", arg(1))); r = 1
    elif n.startswith("?ReportStoppedOut"): Car.log.append(("stopped",)); r = 1
    elif n.startswith("?GetNightMode"): r = Car.night
    elif n == "?Initialize@QVICIFCarSignal@@QAAXXZ":
        assert arg(0) == 0x7000F100 and not Car.signals
        Car.signals = True
    elif n == "?GetInfo@QVICIFCarSignal@@QBA?AUQVICIF_CarSignal_Info@@XZ":
        assert arg(0) == 0x7000F100 and Car.signals
        r = arg(1)
        uc.mem_write(r, struct.pack("<10I", Car.signal, 0, 0, 4, 2, 2, 0, 0, 0, 0))
    elif n.startswith("?GetCombinedInstrument"): r = Plane.kind
    elif n.startswith("?GetDriverDisplayBackGround"): r = Car.view
    elif n.startswith("?GetDriverDisplaySkin"): r = Car.theme
    elif n.startswith("?GetMonitorMode"): r = Car.mode
    elif n.startswith("??0"): r = arg(0)
    uc.reg_write(R[0], r & 0xFFFFFFFF)


class Map: dec, out, can_open, can_draw, takes, draws, got, drawn, last, answers, log, by = 0, 0, True, True, 5, 0, [], [], [], [], [], None
class Hud:                                               # the car's head-up display, and the helper that DIMManager.exe is given (hud/helper.c); the helper itself is not run here
    kind, there, loadable, runs, at, asked, loads, marked, answers, state = 0, True, True, False, 0, 0, [], False, True, 2

    def live():                                          # a round of it
        if Hud.runs and Hud.at and u32(Hud.at) == 0x48554431:
            if Hud.answers: w32(Hud.at + 8, u32(Hud.at + 8) + 1, Hud.state)
            w32(Hud.at + 44, (2 if Hud.turn()["arrow"] else 1) if Hud.state == 2 and Hud.turn()["active"] else 0)

    def turn():                                          # as in hud/wire.h
        v = struct.unpack("<2I9i12s12s12s64s64s128s256s", uc.mem_read(Hud.at + 56, 592)); t = lambda b: b.decode("utf-16le").split("\0")[0]
        assert not u32(Hud.at + 52) & 1
        return dict(zip(("active", "turn", "arrow", "symbol", "direction", "keep_left", "link", "plot", "route", "lanes", "left"), v), open=list(v[11]), take=list(v[12]), best=list(v[13]), label=t(v[14]), far=t(v[15]), road=t(v[16]), line=t(v[17]))


class Dim: ready, takes, asked, shown, image, points, freed = False, True, [], [], None, None, 0
class Ink: at, size, alive, drawn, font, high = 0, (0, 0), 0, [], "", 0


born, asked, wave_done, pending, called = [], set(), [], [], set()
uc.hook_add(UC_HOOK_CODE, on_call, begin=STUBS, end=STUBS + 0xEFFF)


# ---- the decoder ----
def decode():
    while Decoder.inputs and Decoder.free_out:
        parts, end = [], False
        for i, (d, ts, flags, b) in enumerate(Decoder.inputs):
            parts.append(d)
            if flags & 0x10: end = True; break
        if not end: return
        done, Decoder.inputs = Decoder.inputs[:i + 1], Decoder.inputs[i + 1:]
        for *_, b in done: later(u32(Decoder.cb + 4), Decoder.comp, 0, b)
        Decoder.log.append(("picture", b"".join(parts), done[0][1]))
        b, p = Decoder.free_out.pop(0), Decoder.ports[1]
        y, uv = picture(Decoder.pictures, p[12], p[13], p[14], p[15])
        Decoder.pictures += 1
        uc.mem_write(u32(b + 8), y + uv); w32(b + 0x10, len(y + uv)); w32(b + 0x40, 0x10)
        later(u32(Decoder.cb + 8), Decoder.comp, 0, b)


# ---- the cable ----
def aoa_read():
    buf, n, got = arg(1), arg(2), arg(3)
    if not Usb.connected:
        global last_error
        last_error = 0; w32(got, 0); return pause("read", now + max(1, Usb.timeout), lambda: False, lambda: 0)

    def end():
        global last_error
        d = b""
        if Usb.stock_on and Usb.phone.out: k = min(8, len(Usb.phone.out)); Usb.phone.out = Usb.phone.out[k:]; Usb.stolen += k      # the car's app was quicker
        elif "AOA_DATA_RECV_EVENT" in Usb.events and Usb.phone.out: events[Usb.events["AOA_DATA_RECV_EVENT"]] = True
        if Usb.connected and not Usb.deaf: k = min(n, 16384, rnd.randint(1, 16384)) * (len(Usb.phone.out) >= Usb.size); d, Usb.phone.out = Usb.phone.out[:k], Usb.phone.out[k:]
        uc.mem_write(buf, d); w32(got, len(d)); last_error = 0
        return int(bool(d))                            # nothing within the time: failed, with error 0
    pause("read", now + Usb.timeout, lambda: not Usb.connected or (len(Usb.phone.out) >= max(1, Usb.size) and not Usb.deaf), end)


def known_phone(serial="R58M12345", vid=0x04E8):
    return struct.pack("<IHHHH", 0x100, 0x11, vid, 0, 0x409).ljust(0x20C, b"\0") + serial.encode("utf-16le").ljust(256, b"\0")


def listed(): return any(k[6:8] == struct.pack("<H", Usb.ident[0]) and k[0x20C:].decode("utf-16le").split("\0")[0] == Usb.ident[2] for k in Usb.known)


def bus_reset():
    """the phone is away for a moment; the car's app sees one go that it did not reset"""
    Usb.enum_at = now + 350
    if Usb.stock: Usb.delete_at = now + 60


def usb_time():
    if Usb.unheard and now >= Usb.unheard:               # this app has the event, but does not wait for it: the car's own app is the one that hears
        Usb.unheard = 0; h = Usb.events["AOA_DEVICEATTACH_EVENT"]
        if events[h]: events[h] = False; Usb.stock_on = Usb.stock
    if Usb.delete_at and now >= Usb.delete_at: Usb.delete_at = 0; Usb.deleted += bool(Usb.known); Usb.known = []
    if Usb.enum_at and now >= Usb.enum_at:
        Usb.enum_at = 0
        if Usb.there and listed() and not Usb.refuses:       # the driver takes it and asks it to become an accessory
            Usb.back_at = now + 1150; Usb.results.append(0); h = Usb.events.get("AOA_AOAPCMD_COMPLETE_EVENT")
            if h: events[h] = True
            elif Usb.stock: Usb.disable_at = now + 10000
        elif Usb.there and Usb.stock: Usb.delete_at = now + 60
    if Usb.disable_at and now >= Usb.disable_at:
        Usb.disable_at = 0; Usb.known = []
        if Usb.connected: Usb.connected = False; Usb.enum_at = now + 350


def attach():
    """the driver has a phone in accessory mode, and sets its event: this app hears it if it listens, else the car's own"""
    Usb.connected = Usb.there
    if not Usb.there: return
    h = Usb.events.get("AOA_DEVICEATTACH_EVENT")
    if Usb.stock_first or not h: Usb.stock_first = max(0, Usb.stock_first - 1); Usb.stock_on = Usb.stock
    else: events[h] = True; Usb.unheard = now + 50


def aoa_control(_h, code, inp, _n, out, out_n, got):
    global last_error
    if files[_h] in ("dum", "beside"):
        if code == 0x0022200C:
            assert out_n == 0x352; vid, pid, serial = Usb.ident if files[_h] == "dum" else Usb.beside; b = bytearray(0x352); b[0x42:0x46] = struct.pack("<HH", vid, pid); b[0x4C] = 1
            b[0x252:0x252 + 2 * len(serial)] = serial.encode("utf-16le"); uc.mem_write(out, bytes(b)); w32(got, 0x352)
        elif code == 0x00222008: assert u32(inp) == 1 and _n == 4; Usb.resets += 1; bus_reset() if files[_h] == "dum" else None
        elif code == 0x00222004: assert out_n == 0x40; wput(out, "02&01" if files[_h] == "dum" else "03&01")
        else: raise AssertionError(hex(code))
        return 1
    if code == 0x80002008:
        if not Usb.results: last_error = 31; return 0
        uc.mem_write(out, struct.pack("<IHHHH", Usb.results.pop(0), 0x3F, Usb.ident[0], Usb.ident[1], 0x409)); w32(got, 0x30C)
    elif code == 0x80002024: w32(out, int(Usb.connected))
    elif code == 0x8000201C: Usb.timeout = u32(inp); Usb.talk_at = Usb.talk_at or now
    elif code == 0x80002020: Usb.size = u32(inp)
    elif code == 0x80002018: pass
    elif code == 0x80002010: uc.mem_write(out, struct.pack("<4H", len(Usb.known), 20, 0, 0))
    elif code == 0x80002014: uc.mem_write(out, b"".join(Usb.known)); w32(got, 0x30C * len(Usb.known))
    elif code == 0x80002000:
        Usb.registered = bytes(uc.mem_read(inp, 0x30C))
        if Usb.registered not in Usb.known: Usb.known.append(Usb.registered)
    elif code == 0x00222008: Usb.accessory_resets += 1; Usb.reset_at, Usb.talk_at = now, 0; Usb.connected = Usb.stock_on = False; Usb.phone.out = b""; Usb.enum_at = now + 350
    else: last_error = 87; return 0
    return 1


def plug(phone, serial="R58M12345", vid=0x04E8):
    Usb.phone, Usb.there, Usb.ident = phone, True, (vid, 0x6860, serial)
    Usb.enum_at = now + 350


def unplug():
    if Usb.stock and not Usb.connected: Usb.delete_at = now + 60
    Usb.connected = Usb.there = Usb.stock_on = False


# ---- Qt's side of the signals: the slot is found by name in the program's hand-written meta-object, as Qt does it ----
def slot_id(receiver, name):
    meta = call(u32(u32(receiver)), receiver)
    strings, data = u32(meta + 4), u32(meta + 8)
    text = lambda i: bytes(uc.mem_read(strings + 16 * i + i32(strings + 16 * i + 12), i32(strings + 16 * i + 4))).decode()
    count, at = u32(data + 16), u32(data + 20)
    for i in range(count):
        if text(u32(data + 4 * (at + 5 * i))) + "()" == name: return i, u32(meta + 12)
    raise SystemExit("no slot " + name)


ids = {}


def emit(signal, *values):
    receiver, slot, _how = links[signal]
    if signal not in ids: ids[signal] = slot_id(receiver, slot)
    a = SCRATCH
    w32(a, 0, *[a + 64 + 4 * i for i in range(len(values))])
    if values: w32(a + 64, *values)
    call(ids[signal][1], receiver, 0, ids[signal][0], a)


def advance(ms):
    """lets the unit run for this long"""
    global now, updates
    end = now + ms
    while True:
        while pending: threads.append(Thread(*pending.pop(0), "callback"))
        while born:
            fn, a, reserve, by, h = born.pop(0)
            t = Thread(fn, (a,), "thread %d" % (100 + len(all_threads)), reserve); threads.append(t); all_threads.append(t)
        usb_time()
        if Usb.back_at and now >= Usb.back_at: Usb.back_at = 0; attach(); Usb.phone = Usb.phone if Usb.phone.stage == "greeting" else new_phone()
        for x in [x for x in wave_done if x[0] <= now]: wave_done.remove(x); w32(x[1] + 16, u32(x[1] + 16) | 1)
        if Car.mic_open and Car.mic_add and Car.mic_flows and now >= Car.mic_at + 64:
            Car.mic_at += 64; b = Car.mic_add.pop(0); uc.mem_write(u32(b), struct.pack("<1024h", *[(i * 9) % 2000 - 1000 for i in range(1024)])); w32(b + 8, 2048); w32(b + 16, 1)
        ran = False
        for t in list(threads):
            if t.wake <= now or (t.on and t.on()):
                then, t.on, t.then = t.then, None, None
                run(t, then() if then else None); ran = True
        for i, t in list(timers.items()):
            if t[1] <= now:
                t[1] = now + t[0]; w32(SCRATCH + 128, i); call(u32(u32(t[2]) + 4 * TIMER_EVENT), t[2], SCRATCH + 128)
        if updates: updates = 0; emit("afterRendering()"); emit("frameSwapped()")
        for f in every: f()
        if ran and any(t.wake <= now or (t.on and t.on()) for t in threads) or born or pending: continue
        if now >= end: return
        soon = [end] + [t.wake for t in threads if t.wake > now] + [t[1] for t in timers.values() if t[1] > now] + [x[0] for x in wave_done]
        soon += [t for t in (Usb.back_at, Usb.enum_at, Usb.delete_at, Usb.disable_at, Usb.unheard) if t]
        if Car.mic_open and Car.mic_flows: soon.append(Car.mic_at + 64)
        now = max(now + .01, min(soon))


def until(what, ms=20000):
    end = now + ms
    while now < end:
        if what(): return True
        advance(50)
    return bool(what())


def place(state):
    global layout
    layout = {2: (0, 0, 0, 0, 0, 0, 2), 3: (8, 320, 748, 576, 8, 499, 3), 4: (10, 56, 748, 856, 10, 56, 4)}[state]
    emit("notifyWillSetWidgetState()"); advance(100); emit("notifyDidSetWidgetState()")


def window_event(kind, key=0, again=0):
    shell = links["finger(int,int,int,int)"][0]
    w32(SCRATCH + 192, kind, key, again)
    return call(u32(u32(shell) + 4 * 5), shell, 0x7000F000, SCRATCH + 192) & 0xFF


def tell_car(slot, *a, who=None):
    l = who or Car.listener
    call(u32(u32(l) + 4 * slot), l, *a)


SHARED = os.path.join(UNIT, "HDD3", "homebrew", "logs", "AAProdigy")


shared, maps = {}, {}


def unit_memory(name, n):
    """as NProcSharedMemory makes it: its size first, then what a program gets to see. Returns the address of that"""
    a = shared[name] = alloc(n + 4); w32(a, n); return a + 4


def hmi_call(who, *words):
    """HMIManager calls a function of a program: written word by word over the call before; the memory keeps it"""
    a = shared["UI_FUNCDB_QUEUE_FUNCTION_%02d" % who] + 4
    w32(a + 4, 0, 0)
    for i, v in enumerate(words): w32(a + 16 + 4 * i, v); w32(a + 4, 4 * i + 4); yield
    w32(a + 4, 0, 0)


def the_log():
    d = os.path.join(DATA, "logs")
    return "".join(open(os.path.join(d, f), encoding="latin-1", newline="").read() for f in sorted(os.listdir(d)) if f.endswith(".log"))


TIMER_EVENT, SCRATCH, every, all_threads, fails = 6, alloc(256), [], [], []
new_phone = lambda: Phone(os.path.join(CERTS, "phone.pem"), os.path.join(CERTS, "phone.key"))


def check(what, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (detail,)))
    if not ok: fails.append(what)


# ---- the stories ----
def video(p, i, n=3000, config=False):
    if config: p.message(1, 1, b"\0\0\0\1\x67SPS\0\0\0\1\x68PPS")
    p.data(1, i * 33333, b"\0\0\0\1" + (b"\x65" if config else b"\x41") + bytes([i & 255]) * n)


def session(p, wait=30000):
    """as a phone does it: up to pictures"""
    ok = until(lambda: p.stage == "encrypted" and p.services, wait)
    if not ok: return False
    p.open_all()
    if not until(lambda: p.last(1, 0x8008) == [(1, 1), (2, 0)] or p.last(1, 0x8008) == [(1, 1), (2, 1)]): return False
    p.message(1, 0x8001, pb((1, 1), (2, 0)))
    video(p, 0, 700000, config=True)                    # larger than one input buffer
    return until(lambda: p.acks.get(1, 0) >= 2)


def expected(n, w, h, row, rows, x, cw):
    y, uv = picture(n, w, h, row, rows)
    return b"".join(y[i * row + x:i * row + x + cw] for i in range(h)), b"".join(uv[i * row + x:i * row + x + cw] for i in range(h // 2))


def start(state=3, new=False):
    global layout, gui
    if not new:                                          # the stories are told with turn by turn and roundabouts ours, as before 3.4.11: a unit that has had its new values
        os.makedirs(DATA, exist_ok=True); f = os.path.join(DATA, "settings.txt"); t = open(f, newline="").read() if os.path.exists(f) else ""
        if "defaults" not in t: open(f, "w", newline="").write(t + "defaults = 2\r\n")
    layout = (8, 320, 748, 576, 8, 499, 3) if state == 3 else (0, 0, 0, 0, 0, 0, state)
    cmd = alloc(256); wput(cmd, '0x00000004 0x000000da "" "" 0:3:1:0:0x0a:2')
    gui = Thread(base + entry, (1, 0, cmd), "GUI"); all_threads.append(gui)
    check("start-up reaches the event loop", run(gui) == "exec")
    check("the page is the app's own", props["source"].endswith("\\app\\qml\\main.qml"))


def story_1():
    """a new unit, a phone is plugged in, everything is used"""
    os.makedirs(os.path.join(UNIT, "UH1"))
    start(); advance(3000)
    check("it asks for full screen by itself, once", len(full_asked) == 1)
    place(4); advance(500)
    check("the built-in certificate is ready at once, with no stick", props["identity"] == 1, props.get("identity"))
    check("it asks for a phone", props["head"] == "Connect your phone", props.get("head"))
    check("with none there, the log lists what the unit has", "the unit's 3 devices: AOA1: DSK1: WAV1:" in the_log())
    # a stick may still bring your own certificate, which takes over from the built-in one
    check("nothing is put on a stick that has nothing for us", not os.listdir(os.path.join(UNIT, "UH1")), os.listdir(os.path.join(UNIT, "UH1"))); shutil.rmtree(os.path.join(UNIT, "UH1")); advance(6000)
    d = os.path.join(UNIT, "UH1", "AAProdigy"); os.makedirs(d)
    for a, b in (("unit-zone.pem", "headunit.crt"), ("unit.key", "headunit.key")): shutil.copy(os.path.join(CERTS, a), os.path.join(d, b))
    check("a stick's own certificate is taken over", until(lambda: os.path.exists(os.path.join(DATA, "user-key.pem")), 12000) and props["identity"] == 1, props["identity"]); advance(1500)
    check("it still asks for a phone", props["head"] == "Connect your phone", props.get("head"))
    p = new_phone(); plug(p)
    check("the phone is registered as the driver wants it, and reset", until(lambda: Usb.connected) and Usb.resets == 1 and struct.unpack("<IHHHH", Usb.registered[:12]) == (0x100, 0x11, 0x04E8, 0, 0x409)
          and Usb.registered[0x20C:].decode("utf-16le").rstrip("\0") == "R58M12345", (Usb.resets, Usb.registered))
    check("the whole way to the first picture", session(p), (p.stage, the_log()[-1500:]))
    check("the certificate is kept", os.path.getsize(os.path.join(DATA, "user-key.pem")) > 1000)
    seen = [x for x in Decoder.log if x[0] == "picture"]
    check("the decoder gets settings and picture as one", len(seen) == 1 and seen[0][1].startswith(b"\0\0\0\1\x67SPS\0\0\0\1\x68PPS\0\0\0\1\x65") and len(seen[0][1]) == 700005 + 16, [len(x[1]) for x in seen])
    advance(200)
    y, uv = expected(0, 1280, 720, 1280, 736, 326, 628)
    check("the part between the margins fills the full screen", drawn.get("at") == (10, 1024 - 56 - 856, 748, 856), drawn.get("at"))
    check("point for point", drawn[11] == (628, 720, 0x1909, y) and drawn[12] == (314, 360, 0x190A, uv), {k: v[:3] for k, v in drawn.items() if k in (11, 12)})
    check("the page makes room", props["projecting"] == 1)
    global still                                         # a picture is given to OpenGL only in the rows that are other than before
    still = (Decoder.pictures - 1, 0, 0); sub_rows.clear(); video(p, 1, 2000); advance(300)
    check("the same picture once more: nothing of it is given to OpenGL anew, and it stays whole", not sub_rows and drawn[11] == (628, 720, 0x1909, y) and Decoder.pictures == 2, (sub_rows, Decoder.pictures))
    still = (0, 100, 140); video(p, 2, 2000); advance(300); y2, uv2 = expected(2, 1280, 720, 1280, 736, 326, 628)
    check("one that differs in forty rows: those and no others, the brightness and the colours", sorted(sub_rows) == [(11, 100, 40), (12, 50, 20)], sub_rows)
    check("and the textures hold all of it", drawn[11] == (628, 720, 0x1909, y2) and drawn[12] == (314, 360, 0x190A, uv2))
    still = None; sub_rows.clear(); video(p, 3, 2000); advance(300); check("another picture altogether: all of it", sorted(sub_rows) == [(11, 0, 720), (12, 0, 360)], sub_rows)
    advance(300); emit("finger(int,int,int,int)", 0, 1, 5000, 5000); advance(40); video(p, 4, 2000); advance(300); emit("finger(int,int,int,int)", 1, 1, 5000, 5000); advance(2500); said = open(os.path.join(DATA, "logs", "view-0001.log"), errors="replace").read(); m = re.search(r"a finger on a still picture: the phone's next picture came (\d+) ms later, and was on the screen (\d+) ms after that", said)
    check("the way of a picture is measured: from a finger on a still picture to the phone's next one, and from there to the screen", m and 30 <= int(m.group(1)) <= 80 and int(m.group(2)) <= 200, said[-400:]); p.touches.clear()
    # 10 seconds of pictures, music and the phone's clock
    i, music, t0 = 0, rnd.randbytes(1920 * 4), now
    p.message(0, 18, pb((1, 1))); until(lambda: p.last(0, 19)); check("music: the car gives its sound", p.last(0, 19) == [(1, 1), (2, 0)])
    p.message(4, 0x8001, pb((1, 1), (2, 0)))
    tone = struct.pack("<3840h", *[v for k in range(1920) for v in (8000 if k % 96 < 48 else -8000,) * 2])
    base_pics = Decoder.pictures

    def flow():
        nonlocal i, sent
        while now - t0 > i * 33.3: i += 1; video(p, i, rnd.randint(500, 30000))
        while now - t0 > sent * 40: sent += 1; p.data(4, sent * 40000, tone)
    sent = 0; every.append(flow); advance(6000)
    check("six seconds of pictures: %d came, %d decoded, %d drawn, none left out" % (i, Decoder.pictures - base_pics, gl_calls["glDrawArrays"]), Decoder.pictures - base_pics >= i - 3 and p.acks[1] >= i and gl_calls["glDrawArrays"] > i * .8)
    s = struct.unpack("<%dh" % (len(Car.played[5]) // 2), Car.played[5]); loud = sum(abs(v) == 8000 for v in s) / 2 / 48000
    check("music on the device the car names, %.1f s of it without a hole" % loud, Car.log[:2] == [("open", 5, 48000), ("mute", 0)] and loud > 5.4, Car.log)
    p.message(5, 0x8001, pb((1, 2), (2, 0))); n0 = len(Car.played[5])
    for k in range(10): p.data(5, k * 20000, struct.pack("<320h", *[0] * 320))
    advance(450)
    s = struct.unpack("<%dh" % ((len(Car.played[5]) - n0) // 2), Car.played[5][n0:]); low = min(abs(v) for v in s if v)
    check("the music is softer while directions are spoken (%d of 8000)" % low, low < 4000)
    # the car's own source for directions, chosen where the car's library for it is not as it was read: speech is mixed as before
    emit("command(int,int)", 22, 1); advance(800); n0 = len(Car.played[5])
    for k in range(10): p.data(5, (20 + k) * 20000, struct.pack("<320h", *[3000] * 320))
    advance(600); s = struct.unpack("<%dh" % ((len(Car.played[5]) - n0) // 2), Car.played[5][n0:])
    check("voice on its own volume, where the car has no way for it: said so, kept, and the directions are in the mix as ever", "[guide] the car's own source for directions is not used" in the_log()
          and "guidance_source = 1" in open(os.path.join(DATA, "settings.txt")).read() and props["voiceSource"] == 1 and max(s, default=0) > 1500, (max(s, default=0), the_log()[-600:]))
    emit("command(int,int)", 22, 0); advance(1700)
    def said(at):                                         # the loudest of what is played while a direction of 3000 is spoken over the music
        n0 = len(Car.played[5])
        for k in range(10): p.data(5, (at + k) * 20000, struct.pack("<320h", *[3000] * 320))
        advance(600); return max(struct.unpack("<%dh" % ((len(Car.played[5]) - n0) // 2), Car.played[5][n0:]), default=0)
    check("the voice volume as it comes: 175%", props["voiceVolume"] == 175, props["voiceVolume"]); emit("command(int,int)", 23, 100); advance(1700)
    plain = said(40); emit("command(int,int)", 23, 200); advance(1700); loud = said(140); emit("command(int,int)", 23, 100); advance(1700)
    check("the voice volume at 200%%: a direction is twice as loud in the mix (%d, then %d)" % (plain, loud), 2000 < loud - plain < 4000 and "voice_volume = 100" in open(os.path.join(DATA, "settings.txt")).read(), (plain, loud))
    # fingers
    emit("finger(int,int,int,int)", 0, 1, 5000, 5000); emit("finger(int,int,int,int)", 0, 2, 0, 10000); emit("finger(int,int,int,int)", 2, 1, 4000, 5000); emit("finger(int,int,int,int)", 3, 0, 0, 0)
    emit("finger(int,int,int,int)", 1, 1, 4000, 5000); emit("finger(int,int,int,int)", 1, 2, 0, 9000); advance(200)
    check("two fingers", p.touches == [(0, 0, [(314, 360, 0)]), (5, 1, [(314, 360, 0), (0, 719, 1)]), (2, 0, [(251, 360, 0), (0, 719, 1)]), (6, 0, [(251, 360, 0), (0, 719, 1)]), (1, 0, [(0, 719, 1)])], p.touches)      # an up is told where the finger was last seen
    check("the car's buttons", window_event(6, 0x01000083) and window_event(7, 0x01000083) and window_event(7, 0x01000086)); advance(100)
    check("reach the phone once each", p.keys == [(87, 1), (87, 0), (85, 1), (85, 0)], p.keys)
    advance(400); state_then = ", state 4, window shown, focus not told, sound ours, phone connected, picture on: "
    check("the diagnostic version writes down what came of each", all(t in the_log() for t in ("[keys] 1000083 down" + state_then + "sent to the phone", "[keys] 1000083 up" + state_then + "the end of that press, nothing more to send", "[keys] 1000086 up" + state_then + "sent to the phone at its end")), the_log()[-1500:])
    check("what the window is told about itself, and a key of another kind, are written down and left alone", not window_event(9) and not window_event(8) and not window_event(6, 0x01000061) and not window_event(7, 0x01000061)); advance(400)
    check("with the focus as the window was told", all(t in the_log() for t in ("[keys] the window has lost the focus, state 4", "[keys] the window has the focus, state 4", "[keys] 1000061 down, state 4, window shown, focus yes, sound ours, phone connected, picture on: not a button of ours, left alone")) and p.keys == [(87, 1), (87, 0), (85, 1), (85, 0)], (p.keys, the_log()[-1500:]))
    told = lambda: the_log().count("told as a repeat, not sent")
    check("repeats are taken and not sent", all(window_event(6, 0x01000083, 1) for _ in range(25))); advance(1200); n = told(); window_event(6, 0x01000083, 1); advance(400)
    check("of them 20 are written down, then one a second", (n, told()) == (20, 21) and p.keys == [(87, 1), (87, 0), (85, 1), (85, 0)], (n, told(), p.keys))
    window_event(6, 0x01000061); [window_event(6, 0x01000083, 1) for _ in range(3)]; advance(400)
    check("and all again after a key that is none", told() == 24, told())
    # microphone, driving, night
    p.message(7, 0x8005, pb((1, 1), (4, 2))); advance(1500)
    check("the microphone is heard: %d bytes" % len(p.mic), len(p.mic) >= 2048 * 15 and ("mic", 20) in Car.log and p.mic[:2048] == struct.pack("<1024h", *[(k * 9) % 2000 - 1000 for k in range(1024)]))
    p.message(7, 0x8005, pb((1, 0))); advance(300); check("and closed", not Car.mic_open)
    drive = lambda: [one(unpb(one(m, 13)), 1) for c, _, k, m in p.got if (c, k) == (3, 0x8003) and one(m, 13) is not None]
    check("standing until the car speaks: it says nothing as long as it stands", drive() == [0], drive())
    tell_car(2, 3, 1, who=Car.hu); advance(100); tell_car(2, 1, 0, who=Car.hu); advance(100); check("driving, then standing", drive() == [0, 27, 0], drive())
    dark = lambda: one(unpb(one(p.last(3, 0x8003), 10)), 1)
    Car.night = 1; advance(2500); check("night, by the value the unit has stored", dark() == 1)
    Car.signal = 1; advance(2500); check("the car's signal says day: it counts for more than the stored value", dark() == 0)
    bars = lambda: [one(unpb(one(m, 1)), 4) for c, _, k, m in p.got if (c, k) == (1, 0x8009)]      # the theme for the phone's own bars and menus: 1 light, 2 dark
    Car.night = 0; Car.signal = 2; advance(2500); check("evening: the signal says night, the stored value never does", dark() == 1); advance(4000)
    check("its bars stay as they were when it connected: asked for another theme in a running picture, a phone said nothing more", 2 not in bars() and "the phone is asked to draw its bars" not in the_log(), bars())
    Car.signal = 1; advance(2500); check("morning", dark() == 0); advance(4000); check("and in the morning", 2 not in bars(), bars())
    check("the phone was offered the theme \"automatic\" at the start, named and not left out: it is to go by the night sensor itself", one(unpb(dict(unpb(one(p.services[1][1], 4)))[11]), 4) == 0, p.services[1])
    check("both are in the log", "[car] night (signal 2, stored 0)" in the_log() and "[car] day (signal 1, stored 0)" in the_log())
    # the car takes the sound
    n0 = len(Car.played[5]); Car.sound_free = False; tell_car(6, 0); advance(300); n1 = len(Car.played[5]); advance(500)
    check("another source: silent at once, the car and the phone are told", n1 - n0 < 48000 * 4 * .15 and len(Car.played[5]) == n1 and Car.log[-2:] == [("close",), ("stopped",)] and p.last(0, 19) == [(1, 3), (2, 1)], (Car.log[-2:], p.last(0, 19)))
    Car.sound_free = True; tell_car(6, 1); advance(500); check("and back again", p.last(0, 19) == [(1, 1), (2, 1)] and len(Car.played[5]) > n1)
    # away and back
    f = len([1 for c, _, k, m in p.got if (c, k) == (1, 0x8008)]); n = gl_calls["glDrawArrays"]; place(3); advance(400)
    check("made small: over the whole width, and the phone keeps the screen", drawn.get("at") == (8, 1024 - 499 - 397, 748, 397) and len([1 for c, _, k, m in p.got if (c, k) == (1, 0x8008)]) == f, drawn.get("at"))
    check("the page knows where, and where its buttons are", [props[k] for k in ("viewX", "viewY", "viewWidth", "viewHeight", "knobSize", "knobY", "gearX", "fullX")] == [8, 499, 748, 397, 76, 511, 580, 668], props)
    check("at the same scale as in full screen", drawn[("at", 3)][0] == 1 and abs(drawn[("at", 3)][1] - 397 / 856) < .0002, drawn[("at", 3)])
    check("with holes for the buttons, and Qt's blending put back", (drawn[("at", 4)], drawn[("at", 5)], drawn[("at", 6)]) == ((618, 1024 - 549), (706, 1024 - 549), (37, 0)) and drawn["mixed"] == (1, 0x303, 1, 0x303) and not drawn["blend"] and drawn["mix"] == (7, 7, 7, 7), drawn)
    margins = lambda: [unpb(one(unpb(one(m, 1)), 1)) for c, _, k, m in p.got if (c, k) == (1, 0x8009)]
    check("the phone is asked to fit into it: 332 of 720 lines, the sides as they were", margins()[-1:] == [[(1, 0), (2, 388), (3, 326), (4, 326)]] and len([m for m in margins() if m[1] == (2, 388)]) == 1, margins())
    t = len(p.touches); emit("finger(int,int,int,int)", 0, 1, 5000, 9990); emit("finger(int,int,int,int)", 1, 1, 5000, 9990); advance(200); check("a finger at its lower edge", p.touches[t:] == [(0, 0, [(314, 331, 0)]), (1, 0, [(314, 331, 0)])], p.touches[t:])
    advance(1500); check("the log says that this phone did not", "332 of 720 lines: the phone still draws below it" in the_log())
    global black_from
    black_from = 332; advance(4500); check("and when it does", "332 of 720 lines: the phone has laid itself out for it" in the_log()); black_from = 0
    advance(500); check("it goes on moving", gl_calls["glDrawArrays"] > n + 1, (n, gl_calls["glDrawArrays"]))
    place(2); advance(400); check("away from the screen the phone stops sending pictures", p.last(1, 0x8008) == [(1, 2), (2, 1)], p.last(1, 0x8008))
    n = gl_calls["glDrawArrays"]; advance(500); check("and none is drawn", gl_calls["glDrawArrays"] == n)
    p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); advance(400); check("but the next turn is shown", (props["turn"], props["sign"], props["guiding"]) == ("Main Street", 2, 1), props.get("turn"))
    p.message(9, 0x8005, pb((1, 350))); p.message(10, 0x8003, pb((1, "Secret Söng"), (2, "Secret Band"))); p.message(10, 0x8001, pb((1, 2))); advance(400)
    check("how far, and the song", (props["distance"], props["songTitle"], props["songArtist"], props["playing"]) == ("350 m", "Secret Söng", "Secret Band", 1), props)
    k0 = len(p.keys); emit("command(int,int)", 10, 87); emit("command(int,int)", 10, 3); advance(100); check("its buttons reach the phone, and only those", p.keys[k0:] == [(87, 1), (87, 0)], p.keys[k0:])
    check("the decoder has proved itself: its marker is gone", not os.path.exists(os.path.join(DATA, "decoder.try")))
    m0 = len(margins()); place(4); advance(600); check("large again: the phone may use all of it", margins()[-1] == [(1, 0), (2, 0), (3, 326), (4, 326)] or len(margins()) == m0, margins()); check("it comes back, large", p.last(1, 0x8008) == [(1, 1), (2, 1)] and gl_calls["glDrawArrays"] > n and drawn.get("at") == (10, 1024 - 56 - 856, 748, 856), drawn.get("at"))
    p.message(1, 0x8007, pb((1, 0), (2, 2), (3, 1))); advance(400); check("the phone's way out leads to the page", props["projecting"] == 0 and p.last(1, 0x8008)[0] == (1, 2))
    emit("command(int,int)", 2, 0); advance(300); check("and the button back", p.last(1, 0x8008)[0] == (1, 1))
    every.clear(); unplug(); advance(3000)
    check("unplugged: it says so and waits", props["connected"] == 0 and props["head"] == "Connect your phone", (props["connected"], props["head"]))
    check("the decoder is given back: %s" % (Decoder.log[-1],), Decoder.log[-1] == ("freed", 1, 0))
    p = new_phone(); plug(p); check("the next time as well", session(p))
    advance(6000)
    stick = [f for _, _, f in os.walk(os.path.join(UNIT, "UH1"))]; check("nothing is written to a stick", sorted(sum(stick, [])) == ["headunit.crt", "headunit.key"], stick)
    a, b = (open(f, "rb").read() for f in (os.path.join(DATA, "logs", "view-0001.log"), os.path.join(UNIT, "HDD3", "homebrew", "logs", "AAProdigy", "view.log")))
    check("the shared log has all of it (%d and %d bytes)" % (len(b), len(a)), a[-3000:] in b and len(b) >= len(a))
    s = open(os.path.join(SHARED, "view.log"), "rb").read(); first, _, rest = s.partition(b"\r\n")
    check("the shared log has a first line like every app's", first == b"==== AAProdigy view, 2026-12-26 09:05:07 UTC by the unit's clock, 1 s after the unit started", first)
    check("and the same lines (%d of %d bytes)" % (len(rest), len(a)), a.endswith(rest[-2000:]) and len(rest) > len(a) * .8)
    private = [w for w in (b"R58M12345", b"Secret", b"Main Street", b"Pixel", b"Google", b"test head unit", b"test phone", b"PRIVATE", b"11:22:33") if w in s or w in a]
    check("nothing private in either", not private, private)


def story_2():
    """phones that refuse, are silent, or are held by the car's own app"""
    start(); place(4); advance(1000)
    p = Phone(os.path.join(CERTS, "phone.pem"), os.path.join(CERTS, "phone.key"), trusts=os.path.join(CERTS, "authority.pem"))
    globals()["new_phone"] = lambda: Phone(os.path.join(CERTS, "phone.pem"), os.path.join(CERTS, "phone.key"), trusts=os.path.join(CERTS, "authority.pem"))
    plug(p); until(lambda: props.get("stage") == 8, 30000)
    check("a phone that does not trust us: said on the screen", props["stage"] == 8 and "did not accept" in props["detail"], props.get("detail"))
    advance(12000); check("tried once more by itself, then not again", Usb.accessory_resets == 1 and "waiting for the button" in the_log(), Usb.accessory_resets)
    emit("command(int,int)", 1, 0); advance(8000); check("the button tries again", Usb.accessory_resets >= 2, Usb.accessory_resets)
    unplug(); advance(1500)
    globals()["new_phone"] = lambda: Phone(os.path.join(CERTS, "phone.pem"), os.path.join(CERTS, "phone.key"))
    Usb.stock = True; p = new_phone(); p.silent = True; n = Usb.resets; plug(p); advance(2500)
    check("with the car's own app running, it gets the first go", Usb.resets == n)
    until(lambda: props["stage"] == 1); until(lambda: props["stage"] == 8, 40000)
    check("a phone that does not answer: said, and not blamed on the other app, which was kept out", "no answer" in props["detail"] and not Usb.stock_on, props["detail"]); Usb.stock = False
    Usb.deaf = True; advance(60000); check("a phone that takes nothing does not hang it", "takes no data" in the_log() or props["stage"] in (1, 8), props["stage"])


def story_3():
    """nothing of the unit is as expected, with the test decoder (story 110 has the unit's filters missing)"""
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("decoder_30 = 1\r\n")
    missing.update({"libomxr_core.dll", "QtVictoriaIF.dll", "AppSettingLib.dll", "toolhelp.dll", "memcpy", "CeSetThreadPriority", "waveInOpen"})
    start(); place(4); advance(2500)
    check("it stays up without the unit's libraries", props["head"] == "Connect your phone")
    Usb.phone, Usb.there, Usb.connected, p = new_phone(), True, True, None; Usb.ident = (0x04E8, 0x6860, "R58M12345"); Usb.known = [known_phone()]
    p = Usb.phone
    check("a phone that the car has switched over is taken as it is, sound refused", session(p))
    check("no decoder: said on the screen", until(lambda: props.get("videoBad") == 1), props.get("videoBad"))
    check("and tried once more at 480", until(lambda: props.get("resolution") == 480) and until(lambda: Usb.phone is not p and Usb.connected, 30000), props.get("resolution"))
    p = Usb.phone; check("without waiting for a button", session(p), (p.stage, the_log()[-1500:]))
    p.message(0, 18, pb((1, 1))); advance(300); check("no sound: the phone is told so", p.last(0, 19) == [(1, 3), (2, 0)])
    for i in range(30): video(p, i)
    advance(500); check("pictures are still acknowledged, so the session lives", p.acks[1] == 32, p.acks)
    p.message(10, 0x8003, pb((1, "Secret"))); advance(500); check("no driver display: said once, and it goes on", the_log().count("the driver display cannot be reached") == 1 and props["songTitle"] == "Secret")
    t = the_log(); check("every missing piece is in the log", all("%s cannot be loaded" % m in t for m in ("libomxr_core.dll", "QtVictoriaIF.dll", "AppSettingLib.dll", "toolhelp.dll")) and "there is no waveInOpen" in t)
    # a crash
    rec, ctx, info = alloc(80), alloc(80), alloc(8)
    for code, flags in ((0xE06D7363, 0), (0x80000001, 0), (0xC0000005, 2)):
        w32(rec, code, flags, 0, 0x12345, 2, 0, 0x44); w32(ctx, *range(1, 14), 7, SCRATCH, 0x777, 0x888, 0x1F); w32(info, rec, ctx)
        call(Car.crash, info)
    check("non-fatal and unwinding exceptions are ignored", "[crash]" not in the_log(), the_log()[-400:])
    w32(rec, 0xC0000005, 0, 0, 0x12345, 2, 0, 0x44); w32(ctx, *range(1, 14), 7, 0xDEADBEEC, 0x777, 0x888, 0x1F); w32(info, rec, ctx)
    call(Car.crash, info); check("a crash with unmapped sp is still written down safely", "[crash] code c0000005 at 12345, address 0 44" in the_log() and "sp=deadbeec" in the_log(), the_log()[-600:])
    w32(rec, 0xC0000005, 0, 0, 0x12345, 2, 0, 0x44); w32(ctx, *range(1, 14), 7, SCRATCH, 0x777, 0x888, 0x1F); w32(info, rec, ctx)
    call(Car.crash, info); check("a crash is written down at once", "[crash] code c0000005 at 12345, address 0 44" in the_log() and "pc=888" in the_log(), the_log()[-600:])


def story_4():
    """directions while the radio plays; other settings from a stick; an identity from it"""
    d = os.path.join(UNIT, "UH7", "AAProdigy"); os.makedirs(d)
    open(os.path.join(d, "settings.txt"), "w", newline="").write("; mine\r\nresolution = 1080\r\nfps=60\r\nsize = 125\r\nnonsense = 4\r\nmicrophone = 7\r\nkeep_pictures = 1\r\nprotocol = 6\r\ndriver_display_map = 0\r\nbluetooth_address = 00:11:22:33:44:55\r\n")
    for a, b in (("unit-ec.pem", "identity-cert.pem"), ("unit-ec.key", "identity-key.pem")): shutil.copy(os.path.join(CERTS, a), os.path.join(d, b))
    Car.sound_free, Car.second_free = False, True
    start(); place(4); advance(4000)
    p = Phone(os.path.join(CERTS, "phone.pem"), os.path.join(CERTS, "phone.key"), trusts=os.path.join(CERTS, "authority.pem")); plug(p)
    check("the identity from the stick is shown to the phone, and taken", session(p), (p.stage, props["detail"]))
    v = dict(unpb(one(p.services[1][1], 4)))
    check("the settings as well", (v[1], v[2], v[3], v[5]) == (3, 1, 976, 252) and one(p.services[8][1], 1) == b"00:11:22:33:44:55" and p.asked == 6, v)
    advance(300); y, uv = expected(0, 1920, 1080, 1920, 1088, 488, 944)
    check("1080 points: the right part", drawn[11] == (944, 1080, 0x1909, y) and drawn[12] == (472, 540, 0x190A, uv), {k: v[:3] for k, v in drawn.items() if k in (11, 12)})
    p.message(0, 18, pb((1, 1))); advance(1000); check("the radio plays on: no music", p.last(0, 19) == [(1, 3), (2, 0)] and not Car.played, p.last(0, 19))
    p.message(0, 18, pb((1, 3))); advance(600); check("but directions may be spoken", p.last(0, 19) == [(1, 7), (2, 0)], p.last(0, 19))
    p.message(5, 0x8001, pb((1, 2), (2, 0)))
    t = struct.pack("<320h", *[5000] * 320)
    for k in range(50): p.data(5, k * 20000, t)
    advance(1500); p.message(5, 0x8002); p.message(0, 18, pb((1, 4))); advance(2500)
    s = struct.unpack("<%dh" % (len(Car.played.get(23, b"")) // 2), Car.played.get(23, b"")); n = sum(v == 8750 for v in s) / 2 / 48000      # 5000 at the voice volume as it comes, 175%
    check("on the second output, %.2f of 1.00 s" % n, .93 < n < 1.03 and not Car.played.get(5))
    check("which is given back", Car.log[-1] == ("gives", "OutputInfota"), Car.log[-3:])
    # spoken over the radio, and then the music is ours, without the phone having given the first back
    p.message(0, 18, pb((1, 3))); advance(600); given = Car.log.count(("gives", "OutputInfota")); Car.sound_free = True
    p.message(0, 18, pb((1, 1))); advance(1500); check("music after a direction: the second output is given back", p.last(0, 19) == [(1, 1), (2, 0)] and Car.log.count(("gives", "OutputInfota")) == given + 1, Car.log[-4:])
    t = the_log(); check("mistakes in the settings are named", "nonsense is not known" in t and "microphone = 7 is not possible" in t)
    emit("command(int,int)", 3, 480); check("a setting changed by hand is kept", "resolution = 480" in open(os.path.join(DATA, "settings.txt")).read())


def story_5():
    """a decoder that gives up, floods, lots of short sessions"""
    start(); place(4); advance(1000)
    p = new_phone(); plug(p); check("up", session(p))
    shell = Decoder.comp
    for k in range(25): later(u32(Decoder.cb), shell, 0, 1, 0x8000100A, 0, 0)
    advance(100); video(p, 1); n = Decoder.pictures; ok = until(lambda: "the decoder is started anew" in the_log(), 3000)
    advance(500); check("a decoder full of errors is started anew, and the phone sends a whole picture", ok and [m[0] for c, _, k, m in p.got if (c, k) == (1, 0x8008)][-2:] == [(1, 2), (1, 1)])
    n, a = Decoder.pictures, p.acks[1]; [(video(p, 3 + k), advance(40)) for k in range(5)]; advance(300); check("a picture that needs those before it is not given to the new decoder, but answered for", Decoder.pictures == n and p.acks[1] == a + 5, (Decoder.pictures - n, p.acks[1] - a))
    k = len([1 for c, _, k, m in p.got if (c, k) == (1, 0x8008)]); advance(1900); video(p, 9); advance(200); check("and the phone is asked again when none comes", len([1 for c, _, i, m in p.got if (c, i) == (1, 0x8008)]) == k + 2)
    video(p, 2, config=True); advance(300); check("it decodes again", Decoder.pictures == n + 1, Decoder.pictures - n)
    for k in range(130): video(p, 10 + k); advance(33)
    check("the faster way to copy a picture is found out", the_log().count("60 pictures were taken over in") == 1)
    for k in range(300): p.data(4, k, rnd.randbytes(3840 * 2)); video(p, k, 2000)
    advance(4000); check("a flood of pictures and sound is survived", props["stage"] == 6 and p.acks[1] > 100, p.acks)
    for k in range(6):
        unplug(); advance(rnd.randint(300, 1500)); p = new_phone(); plug(p); advance(rnd.randint(1, 4000))
    ok = until(lambda: Usb.connected and Usb.phone.stage == "encrypted", 20000); p = Usb.phone
    check("cable in and out six times, then a session", ok and session(p), (p.stage, props["head"]))


def story_6():
    """half an hour"""
    start(); place(4); advance(1000)
    p = new_phone(); plug(p); check("up", session(p))
    n, h0 = 0, None
    for minute in range(30):
        for k in range(4): video(p, n, 9000); n += 1; p.data(4, n, rnd.randbytes(7680)); advance(250)
        advance(59000)
        if minute == 8: h0 = heap_at
    check("still running after %d minutes" % (now / 60000), props["stage"] == 6 and Usb.connected)
    check("no memory is lost: %d kB more" % ((heap_at - h0) >> 10), heap_at - h0 < 64 << 10)
    b = os.path.getsize(os.path.join(DATA, "logs", "view-0001.log")); check("the log grows slowly: %d kB" % (b >> 10), b < 1 << 20)


def story_7():
    """no cable at all: the phone's hotspot and its head unit server"""
    start(); place(4); advance(5000)
    check("no network: it asks for cable or hotspot", "hotspot" in props["detail"], props["detail"])
    Air.gateway = "192.168.43.1"; advance(6000)
    check("the phone is there but its server is off: said, with what to do", "Start head unit server" in props["detail"] and Air.rule and not Air.urls, props["detail"])
    Air.server = True; ok = until(lambda: Air.open, 8000)
    check("the whole way to the first picture, without a cable", ok and session(Air.phone) and not Usb.registered, (props["head"], the_log()[-1500:]))
    p = Air.phone; advance(200); y, uv = expected(0, 1280, 720, 1280, 736, 326, 628)
    check("the picture is right", drawn[11] == (628, 720, 0x1909, y) and drawn[12] == (314, 360, 0x190A, uv))
    for i in range(1, 60): video(p, i, 60000); advance(33)
    advance(1000); check("large pictures keep coming: %s acknowledged" % p.acks[1], p.acks[1] == 61)
    emit("finger(int,int,int,int)", 0, 1, 5000, 5000); emit("finger(int,int,int,int)", 1, 1, 5000, 5000); advance(100); check("touch", len(p.touches) == 2, p.touches)
    Air.open = False; advance(300); check("out of reach: said, until the next try", props["stage"] == 7 and props["head"] == "Disconnected", (props["stage"], props["head"]))
    ok = until(lambda: Air.open and Air.phone is not p, 8000); p = Air.phone; check("and connected again by itself", ok and session(p))
    p.message(0, 15, pb((1, 1))); advance(600); Air.open = False; n = Air.tried; advance(15000)
    check("ended on the phone: it is left in peace", Air.tried == n and props["stage"] == 7, (Air.tried, n))
    emit("command(int,int)", 1, 0); ok = until(lambda: Air.open, 8000); check("until the button", ok and session(Air.phone))
    Air.open = False; Air.silent = True; ok = until(lambda: "Stop head unit server" in props["detail"], 45000)
    check("a phone that takes the connection and is silent: said, with what to do", ok and "own Android Auto" not in props["detail"], props["detail"])
    n = Air.tried; advance(20000); check("which stays there, and the phone is left in peace", "Stop head unit server" in props["detail"] and Air.tried == n, props["detail"])
    Air.silent = False; Air.open = False; emit("command(int,int)", 1, 0); ok = until(lambda: Air.open, 8000); check("after that it goes on", ok and session(Air.phone))
    Air.open = Air.server = False; advance(5000); p = new_phone(); plug(p); check("a cable goes first when there is one", until(lambda: Usb.connected) and session(p))
    unplug(); Air.blocked = True; advance(9000); check("a firewall is named", "firewall" in the_log() and Air.urls[:2] == ["https://192.168.43.1:443/", "http://192.168.43.1:5277/"], Air.urls)
    Air.blocked = False; Air.open = Air.server = False; Air.urls = []
    Air.gateway, Air.server_ip, Air.hop2, Air.server = "198.18.32.1", "10.60.134.80", "10.60.134.80", True   # a module: its gateway is all the unit sees; the phone is two hops out, at an address no guess would find
    check("a module hides the phone: the unit discovers it two hops out", until(lambda: Air.open, 9000) and session(Air.phone), the_log()[-800:])
    Air.open = Air.server = False; advance(6000)                                      # the session ends; nothing reconnects in the gap
    Air.server_ip, Air.hop2, Air.server = "192.168.43.1", "", True                    # next time the trace finds nothing, but a known hotspot gateway still reaches it
    check("and if the trace finds nothing, a known hotspot gateway still reaches it", until(lambda: Air.open, 20000) and session(Air.phone))
    Air.open = Air.server = False; unplug(); advance(20000); n, t0 = Air.tried, now; advance(20000); check("nobody there: one guess in a round, so no more than one address in 3 s", 2 <= Air.tried - n <= 7, Air.tried - n)
    p = new_phone(); plug(p); t0 = now; check("and a cable is seen as soon as before", until(lambda: Usb.connected, 6500) and session(p), now - t0); unplug()
    check("no address in the log", "192.168" not in the_log() and "198.18" not in the_log() and "10.60" not in the_log() and "WLAN1" not in the_log())


def story_8():
    """a firewall that wants the address registered; and the last run ended while the decoder was starting"""
    open(os.path.join(DATA, "decoder.try"), "w").write("1")
    Air.gateway, Air.server, Air.wants = "192.168.43.1", True, "http://192.168.43.1:5277/"
    start(); place(4)
    check("the second way opens it", until(lambda: Air.open, 30000) and Air.urls == ["https://192.168.43.1:443/", "http://192.168.43.1:5277/"], Air.urls)
    p = Air.phone; session(p); advance(500)
    check("the decoder is left alone, and the page says so", props["videoBad"] == 2 and not Decoder.log, (props.get("videoBad"), Decoder.log))
    for i in range(20): video(p, i)
    advance(500); check("the session lives all the same", p.acks[1] >= 20 and props["stage"] == 6, p.acks)
    emit("command(int,int)", 9, 0); advance(600); check("the user wants it: the phone is asked for a whole picture", [m[0] for c, _, k, m in p.got if (c, k) == (1, 0x8008)][-2:] == [(1, 2), (1, 1)])
    video(p, 30, config=True); advance(500)
    check("and there it is, the marker with it", props["videoBad"] == 0 and Decoder.pictures >= 1 and os.path.exists(os.path.join(DATA, "decoder.try")), (props["videoBad"], Decoder.pictures))
    for i in range(200): video(p, 31 + i); advance(33)
    check("which goes after a few seconds", not os.path.exists(os.path.join(DATA, "decoder.try")))
    emit("command(int,int)", 1, 0); ok = until(lambda: Air.phone is not p and Air.open, 20000)
    check("a new start: goodbye is said, then it goes on by itself", ok and p.last(0, 15) == [(1, 1)] and session(Air.phone), p.last(0, 15))
    check("no address in the log", "192.168" not in the_log())


def story_9():
    """a decoder that takes pictures and gives none; a stick with files that do not fit"""
    d = os.path.join(UNIT, "UH1", "AAProdigy"); os.makedirs(d)
    for a, b in (("unit.pem", "headunit.crt"), ("phone.key", "headunit.key")): shutil.copy(os.path.join(CERTS, a), os.path.join(d, b))
    start(); place(4); check("a key of another certificate: said", until(lambda: props.get("identity") == 2), props.get("identity"))
    shutil.rmtree(os.path.join(UNIT, "UH1")); advance(6000); os.makedirs(d)
    for a, b in (("unit.pem", "headunit.crt"), ("unit.key", "headunit.key")): shutil.copy(os.path.join(CERTS, a), os.path.join(d, b))
    check("the right one: taken", until(lambda: props["identity"] == 1, 12000)); advance(1500)
    globals()["decode"] = lambda: [later(u32(Decoder.cb + 4), Decoder.comp, 0, Decoder.inputs.pop(0)[3]) for _ in list(Decoder.inputs)]
    p = new_phone(); plug(p); check("up", until(lambda: p.stage == "encrypted" and p.services, 20000)); p.open_all(); until(lambda: p.last(1, 0x8008)); p.message(1, 0x8001, pb((1, 1), (2, 0)))
    video(p, 0, config=True)
    for i in range(200): video(p, i + 1); advance(33)
    check("after six seconds without one: 480 and once more", until(lambda: props["resolution"] == 480 and Usb.phone is not p and Usb.phone.stage == "encrypted", 30000), props["resolution"])
    p = Usb.phone; until(lambda: p.services); check("which the phone is told", dict(unpb(one(p.services[1][1], 4)))[1] == 1)
    p.open_all(); until(lambda: p.last(1, 0x8008)); p.message(1, 0x8001, pb((1, 1), (2, 0))); video(p, 0, config=True)
    for i in range(200): video(p, i + 1); advance(33)
    advance(5000); check("then the page says it, and the session stays", props["videoBad"] == 1 and props["stage"] == 6 and Usb.phone is p, (props["videoBad"], props["stage"]))


def story_10():
    """what the car of 26 December did: a phone that was plugged in before, the car's own app that has it already, a driver that says nothing for long"""
    Usb.stock, Usb.place = True, 3; p = new_phone(); plug(p); start(); place(4)
    check("a phone that was plugged in before the app was opened is found, and switched over", until(lambda: Usb.connected, 15000) and Usb.resets == 1 and session(p), (Usb.resets, Usb.deleted, props["head"], the_log()[-1500:]))
    check("although the car's app deletes it from the driver's list as soon as it is reset", Usb.deleted >= 1 and listed(), Usb.deleted)
    check("the car's own app has not begun, and has taken nothing", not Usb.stock_on and not Usb.stolen)
    for i in range(30): video(p, i); advance(33)
    advance(500); check("pictures come", p.acks[1] >= 30, p.acks)
    advance(15000); check("the car's app does not cut it off later", Usb.connected and props["stage"] == 6 and Usb.phone is p, (Usb.connected, props["stage"]))
    unplug(); advance(4000); check("taken out: said", props["head"] == "Connect your phone", props["head"])
    # quiet for longer than ten seconds
    p = new_phone(); p.silent = True; plug(p); ok = until(lambda: Usb.connected and props["stage"] == 1, 15000); advance(14000)
    check("a phone that says nothing for 14 s is waited for", ok and props["stage"] == 1 and Usb.connected and "read failed" not in the_log(), (props["stage"], props["detail"]))
    unplug(); advance(4000)
    # the car's app was quicker, twice
    Usb.stock_first = 2; n = Usb.accessory_resets; plug(new_phone())
    ok = until(lambda: Usb.accessory_resets == n + 2 and Usb.connected, 60000); p = Usb.phone
    check("two readers on one phone are noticed, and it is connected anew until they are not", ok and session(p) and Usb.stolen > 0, (Usb.accessory_resets - n, Usb.stolen, the_log()[-2500:]))
    check("no serial number in the log", "R58M12345" not in the_log())


def story_11():
    """the car's own app has the phone, and shows its picture, when this one is opened"""
    Usb.stock = Usb.stock_on = True; p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]; p.out = rnd.randbytes(8235)
    start(); place(4); ok = until(lambda: Usb.accessory_resets == 1 and Usb.connected, 15000)
    check("the phone is connected anew, and the car's app is out", ok and not Usb.stock_on, (Usb.accessory_resets, Usb.stock_on))
    p = Usb.phone
    check("then it is ours at the first try", session(p) and Usb.accessory_resets == 1 and not Usb.stolen, (p.stage, Usb.stolen, the_log()[-2500:]))
    emit("command(int,int)", 1, 0); ok = until(lambda: Usb.phone is not p and Usb.connected, 20000); check("a new start works too", ok and session(Usb.phone))


def story_12():
    """the voice button on the steering wheel: HMIManager tells the car's own app, and this one reads along"""
    AA, VOICE = 0x210000, 3
    def program(i, name):
        wput(info + 0x88 + 128 * i, name); q = unit_memory("UI_FUNCDB_QUEUE_FUNCTION_%02d" % i, 0x2010); w32(q, 0x2000); w32(info + 0x80, i + 1)
    def tell(*words, slow=0, who=7):
        for _ in hmi_call(who, *words):
            if slow: advance(slow)
    def key(kind, **k): tell(AA | 2, VOICE, kind, **k)
    def hold(**k):
        key(0, **k); advance(800); key(1, **k); advance(4); tell(AA | 4, **k); advance(400); key(2, **k); advance(100)
    start(); place(4); advance(2500)
    check("it waits for the car's own app", "cannot be heard yet: no list of programs" in the_log(), the_log()[-600:])
    info = unit_memory("UI_FUNCDB_SHAREDINFO_MEMORY", 0x43C4); program(0, "HMIMAIN"); advance(2500)
    check("without it the log names those that are there", "a list of 17348 bytes with 1 programs: HMIMAIN" in the_log(), the_log()[-600:])
    for i, n in enumerate(("HMIMAIN", "TEL", "ANDROIDAUTOX", "DIPO", "ANDROID", "RADIO", "PLAYER", "ANDROIDAUTO", "BT")): program(i, n)
    advance(2500); check("and finds it by its name", "can be heard, program 7 of 9" in the_log(), the_log()[-600:])
    hold(); check("held without a phone: nothing happens", "[wheel] no phone is connected" in the_log(), the_log()[-600:])
    advance(400); check("the diagnostic version writes down each key the car tells its own app", "[keys] the car tells its own Android Auto: key 3, 0 (" in the_log() and "Android Auto: key 3, 2 (" in the_log(), the_log()[-900:])
    tell(AA | 2, 5, 0); advance(100); tell(AA | 2, 5, 2); advance(500)
    check("another key than the voice button too, and nothing is done with it", "Android Auto: key 5, 0 (" in the_log() and "Android Auto: key 5, 2 (" in the_log() and "[wheel] the voice button is" not in the_log().split("key 5, 0 (")[-1], the_log()[-900:])
    window_event(6, 0x01000083); window_event(7, 0x01000086); advance(400)
    check("a button without a phone is written down as not sent", "phone not connected, picture off: NOT sent: no phone to send it to" in the_log() and "picture off: NOT sent at its end" in the_log(), the_log()[-900:])
    p = new_phone(); plug(p); check("a phone is connected", session(p), p.stage)
    hold(); check("held: the phone gets one long press of the search key", (p.holds, p.keys) == ([(84, 1)], []), (p.holds, p.keys, the_log()[-600:]))
    p.message(0, 17, pb((1, 1))); advance(100); hold(); check("not again while it listens", len(p.holds) == 1, p.holds)
    p.message(0, 17, pb((1, 2))); advance(100)
    for _ in range(3): key(0); advance(300); key(2); tell(AA | 4); advance(500)
    check("a short press is left to the car", (len(p.holds), p.keys) == (1, []), p.holds)
    for slow in (1, 3): advance(2200); key(1); tell(AA | 4); advance(200); key(0, slow=slow); advance(300); key(2, slow=slow); advance(300)
    check("what is left of an old call is not taken for a hold", len(p.holds) == 1, p.holds)
    hold(slow=1); check("a call seen while it is being written is still understood", len(p.holds) == 2, p.holds)
    p.message(0, 17, pb((1, 1))); p.message(0, 17, pb((1, 2))); advance(100); keys = len(p.keys)
    key(0); advance(6); tell(AA | 9); advance(900); key(1); advance(40); tell(AA | 4); advance(300); n = len(p.holds); key(2)
    check("another call right after the press does not hide the hold", n == 3, (n, the_log()[-900:]))
    p.message(0, 17, pb((1, 1))); advance(2000); check("the phone listens: it is asked no other way", len(p.keys) == keys and "after way 1 of asking" in the_log(), p.keys)
    p.message(0, 17, pb((1, 2))); advance(100); p.holds.clear(); hold(); advance(1600)
    check("a phone that does not listen is asked with a short press", p.keys[keys:] == [(84, 1), (84, 0)], p.keys)
    p.message(0, 17, pb((1, 1))); advance(3000); check("which works, and that is the end of it", len(p.keys) == keys + 2 and "after way 2 of asking" in the_log(), p.keys)
    p.message(0, 17, pb((1, 2))); advance(100); hold(); advance(6500)
    check("one that never does: three ways, and the log says so", p.keys[keys + 2:] == [(84, 1), (84, 0), (219, 1), (219, 0)] and "whichever way it is asked" in the_log(), p.keys)
    p.holds[:] = [(84, 1)] * 2
    for k in (0, 1, 2): tell(AA | 2, 0, k); advance(700)
    tell(AA | 1, 3, 1); advance(100)
    check("other keys and other calls mean nothing", len(p.holds) == 2, p.holds)
    program(9, "ANDROIDAUTO"); advance(2500); hold(); n = len(p.holds); hold(who=9)
    check("the car's own app started again: it is found again", (n, len(p.holds)) == (2, 3), (n, p.holds, the_log()[-600:]))
    wput(info + 0x88 + 128 * 10, "ANDROIDAUTO"); q = unit_memory("UI_FUNCDB_QUEUE_FUNCTION_10", 0x10); w32(q, 0x10); w32(info + 0x80, 11); advance(2500)
    check("an undersized queue is ignored safely", len(p.holds) == 3 and "program 10 of 11" not in the_log(), (len(p.holds), the_log()[-400:]))
    p.message(7, 0x8005, pb((1, 1), (2, 0), (3, 0), (4, 2))); advance(1500); check("and the microphone reaches the phone", len(p.mic) > 16000, len(p.mic))


def story_13():
    """an IHU 3.0: its own decoder, with every kind of piece; the messages are kept for vdp_same.py"""
    d = os.path.join(UNIT, "UH7", "AAProdigy"); os.makedirs(d); open(os.path.join(d, "settings.txt"), "w", newline="").write("resolution = 1080\r\n")
    s = make_30(); start(); place(4); advance(4000)
    p = new_phone(); plug(p); check("up", until(lambda: p.stage == "encrypted" and p.services, 20000)); p.open_all(); until(lambda: p.last(1, 0x8008)); p.message(1, 0x8001, pb((1, 1), (2, 0)))
    sent = []

    def give(unit, config=b""):
        if config: p.message(1, 1, config)
        p.data(1, len(sent) * 33333, unit); sent.append(config + unit); advance(33)
    LONG, SHORT = b"\0\0\0\1", b"\0\0\1"
    body = lambda n: bytes(1 + b % 255 for b in rnd.randbytes(n))
    give(LONG + b"\x65" + body(200000), LONG + b"\x67SPS" + LONG + b"\x68PPS")
    advance(300); v = dict(unpb(one(p.services[1][1], 4))); x, wide = v[3] // 2, 1920 - v[3]
    y, uv = expected(0, 1920, 1080, 2048, 1088, x, wide)
    check("the picture of 1080 lines arrives, the right part of it, from point %d" % x, drawn.get(11) == (wide, 1080, 0x1909, y) and drawn.get(12) == (wide // 2, 540, 0x190A, uv), {k: v[:3] for k, v in drawn.items() if k in (11, 12)})
    give(SHORT + b"\x41" + body(500) + SHORT + b"\x41" + body(700)); give(LONG + b"\x41" + body(9) + b"\0\0\3\1" + body(9) + b"\0\0"); give(LONG + b"\x09\x10" + SHORT + b"\x41" + body(3000) + b"\0\0\0\0")
    for i in range(130): s.keep = 1 + i // 30 % 3; give(b"".join(rnd.choice((LONG, SHORT)) + b"\x41" + body(rnd.choice((3, 400, 9000, 60000))) for _ in range(rnd.randint(1, 4))))
    s.keep = 1; at = lambda: sum(next(t[1] for t in reversed(s.trace) if t[0] == "pieces")[-2:]) - s.ring_at      # where the ring goes on
    for spare in (0, 1, 2):                               # a piece that fills the ring exactly, or nearly
        while not s.ring_n * .6 < at() < s.ring_n * .9: give(LONG + b"\x41" + body(50000))
        give(LONG + b"\x41" + body(s.ring_n - at() - spare - 1))
    advance(300)
    split = lambda u: [q for q in __import__("re").split(rb"\x00\x00+\x01", u) if q]
    check("every piece came through, %d pictures in %d pieces, the ring went round" % (len(sent), sum(map(len, s.units))), s.units == [split(u) for u in sent], (len(s.units), len(sent)))
    check("as many pictures as were sent", s.given == len(sent) and p.acks[1] == len(sent) + 1, (s.given, len(sent), p.acks[1]))
    y, uv = expected(s.given - 1, 1920, 1080, 2048, 1088, x, wide); check("and the last one is on the screen", drawn[11][3] == y and drawn[12][3] == uv)
    unplug(); advance(3000); check("closed: decoder, memory and drivers", not (s.opened or s.mapped or s.vdp or s.cpm) and s.trace[-1][0] == 0x4107, (s.opened, s.mapped, s.vdp, s.cpm))
    __import__("pickle").dump({"sent": sent, "trace": s.trace, "size": s.size, "keep": [1] * 4 + [1 + i // 30 % 3 for i in range(130)] + [1] * (len(sent) - 134)}, open(os.path.join(OUT, "trace.bin"), "wb"))
    check("the log says which one", "this may be an IHU 3.0" in the_log() and "[vdp] opened for 1920x1080: 0" in the_log())


def story_14():
    """an IHU 3.0 on a bad day: the car shows something itself, a decoder that fails, keeps pictures back, or says nothing"""
    s = make_30(); s.vdp = 1; start(); place(4); advance(1500)
    p = new_phone(); plug(p); check("up", session(p)); [(video(p, i, config=True), advance(1000)) for i in range(9)]; n = the_log().count("the car itself may be")
    check("the car has the decoder: said, and tried again now and then", props["videoBad"] == 1 and 2 <= n <= 5 and Usb.phone is p and not s.cpm, (props["videoBad"], n, s.cpm))
    s.vdp = 0; advance(3500); asked_again = [m[0] for c, _, k, m in p.got if (c, k) == (1, 0x8008)][-2:] == [(1, 2), (1, 1)]; video(p, 1, config=True)
    check("when it is free again, the phone is asked for a whole picture, and it works", asked_again and until(lambda: s.given >= 1 and props["videoBad"] == 0) and s.size == (1280, 720), (asked_again, s.given, s.size, props["videoBad"]))
    for i in range(200): video(p, 2 + i); advance(33)
    s.late = 1; n = s.given
    for i in range(5): video(p, i); advance(33)
    advance(100); check("a picture it keeps back is fetched, although the phone sends no more", s.given == n + 5 and drawn[11][3] == expected(s.given - 1, 1280, 720, 2048, 736, (1280 - drawn[11][0]) // 2, drawn[11][0])[0], (s.given, n))
    s.late = 0; s.errors = [-2, 0]; video(p, 6); advance(100); check("nothing to decode is no error", s.opened and "decoding fails" not in the_log())
    s.errors = [-7]; video(p, 7); advance(100); video(p, 8); advance(300)
    check("an error: started anew, and the phone sends a whole picture", s.opened and "the decoder is started anew" in the_log() and [m[0] for c, _, k, m in p.got if (c, k) == (1, 0x8008)][-2:] == [(1, 2), (1, 1)], the_log()[-800:])
    n = s.given; video(p, 9, config=True); advance(200); check("it decodes again", s.given > n)
    s.keep, last, n = 9, [now], s.n                       # it gives a piece back every 40 ms; the ring is full all the time, and nothing in use may be written over
    slow = lambda: s.waiting and now - last[0] > 40 and (s.release(), last.__setitem__(0, now)); every.append(slow)
    for i in range(40): video(p, i, rnd.choice((90000, 120000, 40000, 170000))); advance(20)
    advance(1500); every.remove(slow); check("a full ring is waited for", s.n == n + 40 and "not given back" not in the_log(), (s.n - n, the_log()[-600:]))
    ok = [video(p, 10 + i) or advance(33) for i in range(6)]; advance(9000); check("pieces that never come back do not hang it", "none of the last pictures" in the_log() and props["stage"] == 6, the_log()[-800:])
    s.keep = 1; s.held = {}; s.waiting = []; unplug(); advance(4000); s.silent = True; p = new_phone(); plug(p); session(p)
    ok = until(lambda: props["resolution"] == 480 and Usb.phone is not p and Usb.connected, 40000); p = Usb.phone; session(p); advance(4000)
    check("a silent processor: 480 is tried, then it is said, and the session lives", ok and "within a second" in the_log() and props["videoBad"] == 1 and props["stage"] == 6, (ok, props["videoBad"], props["stage"], the_log()[-800:]))
    unplug(); advance(3000); check("nothing is left open", not (s.vdp or s.cpm or s.mapped), (s.vdp, s.cpm, s.mapped))


def story_108():
    """beside the car's own Android Auto, whose auto-launch is on: it never gets a phone while this app runs, and gets time to let go of one it had"""
    missing.add("libomxr_core.dll")
    Usb.stock = True; Usb.known = [known_phone()]; p = new_phone(); Usb.phone, Usb.there, Usb.ident = p, True, (0x04E8, 0x6860, "R58M12345")
    start(); Usb.back_at = now + 400; place(4); advance(1000)
    check("a phone that becomes an accessory while the app is still starting is not left to the car's own app", Usb.connected and not Usb.stock_on, (Usb.connected, Usb.stock_on))
    check("it is ours without being connected anew", session(Usb.phone) and not Usb.accessory_resets and not Usb.stolen, (Usb.accessory_resets, Usb.stolen, the_log()[-1500:]))
    unplug(); advance(4000)
    # the service has kept one while the app was closed: here, as if it had
    p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]; events[Usb.events["AAProdigy_held"]] = True; n = Usb.accessory_resets
    check("a phone the service has kept is ours without a reset", session(p) and Usb.accessory_resets == n and "kept for the app" in the_log(), (Usb.accessory_resets, the_log()[-1200:]))
    unplug(); advance(4000); n = Usb.accessory_resets
    # the car's own app has one all the same, with its picture up
    p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = Usb.stock_on = True; Usb.known = [known_phone()]; p.out = rnd.randbytes(8235)
    ok = until(lambda: Usb.accessory_resets == n + 1 and Usb.connected and Usb.talk_at, 20000)
    check("it is taken over, and the car's app gets three seconds to put its picture and the decoder away", ok and not Usb.stock_on and Usb.talk_at - Usb.reset_at >= 3000, (ok, Usb.talk_at - Usb.reset_at))
    check("then it is ours", session(Usb.phone) and Usb.accessory_resets == n + 1, (Usb.accessory_resets, the_log()[-1500:]))
    unplug(); advance(4000)
    # take_over = 0 from a stick counts for the next phone, without a new start of the app
    d = os.path.join(UNIT, "UH1", "AAProdigy"); os.makedirs(d); open(os.path.join(d, "settings.txt"), "w", newline="").write("take_over = 0\r\n")
    check("the stick's settings are read", until(lambda: "1 settings understood" in the_log(), 15000))
    advance(1500); Usb.known = [known_phone()]; plug(new_phone())
    check("with take_over = 0 the car's own app hears of the next phone again", until(lambda: Usb.stock_on, 5000), (Usb.connected, Usb.stock_on))


def story_109():
    """the service: from the start of the car it keeps the car's own Android Auto from the phone, takes one from it once, and stands back while the app runs"""
    missing.add("libomxr_core.dll"); Usb.stock = Usb.stock_on = True; p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]
    os.makedirs(DATA, exist_ok=True)
    global gui
    cmd = alloc(256); wput(cmd, '0x000000da 0x00000005 "" "" 0:3:1:0:0x0a:2')
    gui = Thread(base + entry, (1, 0, cmd), "GUI"); all_threads.append(gui)
    check("the service reaches Qt's loop", run(gui) == "exec"); advance(600)
    held = lambda: events.get(Usb.events.get("AAProdigy_held"), False)
    log = lambda: open(os.path.join(DATA, "logs", "view-service.log")).read()
    check("a phone the car's app had at the start of the car is reset, once", Usb.accessory_resets == 1 and os.path.exists(os.path.join(DATA, "service.try")), Usb.accessory_resets)
    ok = until(lambda: Usb.connected, 5000); advance(400)
    check("it comes back, the car's app does not hear of it, and the app is told that it is kept", ok and not Usb.stock_on and held(), (ok, Usb.stock_on, held()))
    advance(61000); check("after a minute the mark is gone, and nothing more was reset", not os.path.exists(os.path.join(DATA, "service.try")) and Usb.accessory_resets == 1)
    unplug(); advance(1000); check("unplugged: nothing is kept any more", not held())
    Usb.known = [known_phone()]; plug(new_phone()); ok = until(lambda: Usb.connected, 5000); advance(400)
    check("the next phone is kept from the car's app as well, without a reset", ok and not Usb.stock_on and held() and Usb.accessory_resets == 1, (Usb.stock_on, Usb.accessory_resets))
    unplug(); advance(1000)
    Usb.view = True; advance(600); Usb.known = [known_phone()]; plug(new_phone()); ok = until(lambda: Usb.connected, 5000)
    check("while the app runs the service takes no event: they are the app's", ok and events[Usb.events["AOA_DEVICEATTACH_EVENT"]] and not held(), held())
    events[Usb.events["AOA_DEVICEATTACH_EVENT"]] = False; Usb.unheard = 0; Usb.view = False; advance(600)
    check("the app has gone, but the phone there was never its own: the next start of the app must not take it for one", not held())
    Usb.view = True; advance(600); events[Usb.events["AAProdigy_ours"]] = True; Usb.view = False; advance(600)
    check("the app has gone with its phone still there: it stays kept", held() and not Usb.stock_on and "the app has gone" in log())
    unplug(); advance(1000)
    open(os.path.join(DATA, "settings.txt"), "w", newline="").write("resolution = 720\r\nfrom_car_start = 2\r\n"); advance(1500)
    Usb.known = [known_phone()]; plug(new_phone())
    check("from_car_start = 2 counts for the next phone: the car's app hears of it", until(lambda: Usb.stock_on, 5000) and "left alone" in log(), log()[-600:])
    check("no serial number in its log", "R58M12345" not in log())


def story_111():
    """a reset by the service that ended badly counts for the app as well, and the other way round; take_over = 2 dares it once"""
    missing.add("libomxr_core.dll")
    os.makedirs(DATA, exist_ok=True); Usb.events["AAProdigy_burnt"] = handle(None); events[Usb.events["AAProdigy_burnt"]] = True      # as the service leaves it at the start of the car
    Usb.stock = Usb.stock_on = True; p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]; p.out = rnd.randbytes(8235)
    start(); place(4); advance(12000)
    check("the app leaves the phone with the car, and asks for it to be plugged in anew", not Usb.accessory_resets and "Unplug" in props["detail"], (Usb.accessory_resets, props["detail"]))


def story_112():
    """take_over = 2: both marks go, and it is 1 again"""
    missing.add("libomxr_core.dll")
    os.makedirs(DATA, exist_ok=True)
    for f in ("takeover.try", "service.try"): open(os.path.join(DATA, f), "w").write("1")
    open(os.path.join(DATA, "settings.txt"), "w", newline="").write("take_over = 2\r\n")
    Usb.stock = Usb.stock_on = True; p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]; p.out = rnd.randbytes(8235)
    start(); place(4); check("the phone is taken over", until(lambda: Usb.accessory_resets == 1, 15000))
    check("only once: from now on it is 1", "take_over = 1" in open(os.path.join(DATA, "settings.txt")).read() and not os.path.exists(os.path.join(DATA, "service.try")))
    t = now; r = run(gui, 0)                              # the app leaves within the minute, in good order
    while r != "ended" and now - t < 10000:
        advance(max(1, min(gui.wake - now, 100))) if gui.wake > now and not (gui.on and gui.on()) else None
        if gui.wake <= now or (gui.on and gui.on()): then, gui.on, gui.then = gui.then, None, None; r = run(gui, then() if then else None)
    check("an app that leaves in good order leaves no mark", r == "ended" and not os.path.exists(os.path.join(DATA, "takeover.try")), r)


def story_15():
    """the driver display: the song with its cover, the next turn in its place, and the switch"""
    def cover(kind, w, h, noise=False):
        im = Image.frombytes("RGB", (w, h), rnd.randbytes(w * h * 3)) if noise else Image.new("RGB", (w, h), (10, 200, 30)); im.paste((250, 20, 40), (0, 0, w // 2, h // 2))
        b = io.BytesIO(); im.save(b, kind, **({"quality": 95} if kind == "JPEG" else {})); return b.getvalue()
    song = lambda *a: p.message(10, 0x8003, pb(*((i + 1, x) for i, x in enumerate(a) if x)))
    last = lambda: Dim.shown[-1][1:3] if Dim.shown else None
    turn_file = lambda i: open(os.path.join(HERE, "assets", "turn%d.png" % i), "rb").read()
    start(); place(4); advance(2500); check("without a phone it is not touched", not Dim.ready and not Dim.asked)
    p = new_phone(); plug(p); check("a phone is connected", session(p), p.stage); advance(1500); check("still nothing without a song", not Dim.asked)
    song("Secret Söng", "Secret Band", "Secret Album"); advance(1200)
    check("a song without a cover", Dim.ready and last() == (["Android Auto+", "Secret Band", "Secret Album", "Secret Söng"], ""), last())
    art = cover("PNG", 256, 256); song("Two", "Secret Band", "Secret Album", art); advance(1200)
    check("one with a cover: the file the display reads is the phone's", last()[0][3] == "Two" and Dim.shown[-1][3] == art, last()); first = last()[1]; check("the page is told of that file too", props.get("cover") == first and first, props.get("cover"))
    art = cover("JPEG", 300, 300); song("Three", "Secret Band", "", art); advance(1200)
    check("the next has another name", last()[0][2:] == ["", "Three"] and Dim.shown[-1][3] == art and last()[1] != first, last())
    big = cover("JPEG", 700, 500, True); song("Four", "Secret Band", "", big); advance(1500); im = Image.open(io.BytesIO(Dim.shown[-1][3])).convert("RGB")
    near = lambda c: all(abs(a - b) < 12 for a, b in zip(c, (250, 20, 40)))
    check("a cover of %d kB is made smaller" % (len(big) >> 10), len(big) > 153599 and last()[0][3] == "Four" and im.size == (200, 200) and 8 <= len(Dim.shown[-1][3]) < 153600 and Dim.freed == 1, (len(big), im.size))
    check("the right way up, in the right colours", near(im.getpixel((20, 20))) and near(im.getpixel((90, 90))) and not near(im.getpixel((150, 50))) and not near(im.getpixel((50, 150))))
    song("Five", "", "", rnd.randbytes(5000)); advance(1200); check("what is no picture is left out", last()[0][3] == "Five" and last()[1] == "" and Dim.freed == 2, last())
    # guidance
    song("Six", "Secret Band", "Album", art); advance(1200); n = len(Dim.shown)
    p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); p.message(9, 0x8005, pb((1, 350))); advance(1500)
    check("the next turn takes its place", last()[0] == ["Left, 350 m", "Main Street", "Secret Band", "Six"] and Dim.shown[-1][3] == turn_file(2), last())
    check("nobody has to know our folder: the path is a plain one", all(32 < ord(c) < 127 for c in last()[1]) and len(last()[1]) < 125, last()[1])
    for m in range(340, 240, -5): p.message(9, 0x8005, pb((1, m))); advance(100)
    advance(2300); at = [t for t, *_ in Dim.shown[n:]]
    check("a quick countdown is not sent faster than every 2 s, and ends right", last()[0][0] == "Left, 245 m" and len(at) >= 2 and min(b - a for a, b in zip(at, at[1:])) >= 2000, at)
    n, was = len(Dim.asked), last(); advance(9000); check("the last one goes twice, as the car drops some, and then no more", len(Dim.asked) == n + 1 and last() == was, len(Dim.asked) - n)
    p.message(9, 0x8004, pb((1, "High Street"), (2, 2), (3, 4))); advance(900); check("another turn does not wait, and how far it was to the last one is gone", last()[0][:2] == ["Right", "High Street"] and Dim.shown[-1][3] == turn_file(3), last())
    p.message(9, 0x8005, pb((1, 800))); advance(900); check("how far it is to this one does not wait either", last()[0][0] == "Right, 800 m", last())
    p.message(9, 0x8004, pb((1, "Ring Road"), (2, 1), (3, 11), (5, 2), (6, 90))); p.message(9, 0x8005, pb((1, 60))); advance(1500); check("a roundabout, with its exit", last()[0][:2] == ["Roundabout, exit 2, 60 m", "Ring Road"] and props["distance"] == "60 m, exit 2", (last(), props["distance"]))
    p.message(9, 0x8004, pb((1, "Ring Road"), (2, 1), (3, 11), (5, 3), (6, 180))); advance(1500); check("the next one with the same name and sign: another exit, no old distance", last()[0][0] == "Roundabout, exit 3" and props["distance"] == "Exit 3", (last(), props["distance"]))
    lit = None
    def ring(kind, *more):                             # the picture the car is given for this roundabout: how much of the arrow is left and right of the ring, and above it
        p.message(9, 0x8006, pb((1, pb((1, pb((1, kind), *more)), (2, pb((1, "Ring Road"))))))); advance(2500)
        nonlocal lit
        im = Image.open(io.BytesIO(Dim.shown[-1][3])).convert("L"); ground = im.getpixel((2, 198)); lit = lambda box: sum(v > ground + 100 for v in im.crop(box).getdata())
        return im.size, lit((44, 46, 68, 78)), lit((132, 46, 156, 78)), lit((84, 6, 116, 30)), lit((70, 32, 130, 92))
    size, left, right, up, mid = ring(32, (2, 5)); check("a roundabout with a number and no angle, as Waze gives it (seen in a car: 5 at the second exit of three): the ring alone, no arrow made up from the number, and no number in the words",
                                                         size == (200, 200) and not left and not right and not up and mid > 500 and last()[0][0].startswith("Roundabout") and "exit" not in last()[0][0] and "exit" not in props["distance"].lower(), (size, left, right, up, mid, last()[0][0], props["distance"]))
    check("what the phone said is in the log", "a roundabout: the phone says exit 5, angle 0" in the_log())
    size, left, right, up, mid = ring(33, (2, 1), (3, 135)); a135 = (left, right, up); size, left, right, up, mid = ring(33, (2, 1), (3, 90))
    check("with an angle from the phone the arrow follows that: 135 up and to the left, 90 to the left, and the exit is named", a135[0] < 150 and not a135[1] and left > 100 and not right and not up and last()[0][0].startswith("Roundabout, exit 1"), (a135, left, right, up, last()[0][0]))
    size, left, right, up, mid = ring(35, (2, 2), (3, 180)); check("straight over: the arrow points up, and all of it is inside the picture", up > 100 and not left and not right and not lit((0, 0, 200, 5)), (left, right, up, lit((0, 0, 200, 5))))
    size, left, right, up, mid = ring(35, (2, 1), (3, 90)); check("driving on the right, the first exit: to the right", right > 100 and not left and not up, (left, right, up))
    p.message(9, 0x8003, pb((1, 2))); advance(900); p.message(9, 0x8003, pb((1, 1)))
    p.message(9, 0x8005, pb((1, 700))); p.message(9, 0x8004, pb((1, "Side Street"), (2, 1), (3, 0))); advance(1500); check("a turn that the phone does not name: no arrow, the words alone", last()[0][1] == "Side Street" and last()[1] == "" and props["sign"] == 0, (last(), props["sign"]))
    p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); advance(900)
    # the switch
    emit("command(int,int)", 11, 1); advance(1200); check("set to music: the song again, at once", last()[0][3] == "Six" and Dim.shown[-1][3] == art and props["display"] == 1, last())
    p.message(9, 0x8005, pb((1, 100))); advance(1200); check("and the turns stay away", last()[0][0] == "Android Auto+", last())
    emit("command(int,int)", 11, 0); advance(5000); n = len(Dim.asked); check("off: cleared", last() == ([""] * 4, "") and "driver_display = 0" in open(os.path.join(DATA, "settings.txt")).read(), last())
    song("Seven", "Secret Band"); p.message(9, 0x8005, pb((1, 90))); advance(2000); check("and left alone", len(Dim.asked) == n)
    emit("command(int,int)", 11, 2); advance(1200); check("on again: the turn", last()[0] == ["Left, 90 m", "Main Street", "Secret Band", "Seven"], last())
    p.message(9, 0x8003, pb((1, 2))); advance(1200); check("the way ends: the song", last() == (["Android Auto+", "Secret Band", "", "Seven"], ""), last())
    # the car
    p.message(4, 0x8001, pb((1, 1), (2, 0))); p.message(0, 18, pb((1, 1))); advance(500); tell_car(6, 0); advance(4000); n = len(Dim.shown); tell_car(6, 1); advance(1500)
    check("after another source had the sound, it is told anew", len(Dim.shown) == n + 1 and last()[0][3] == "Seven", (len(Dim.shown) - n, last()))
    Dim.takes = False; n = len(Dim.asked); song("Eight", "Secret Band"); advance(11000); m = len(Dim.asked) - n; Dim.takes = True; advance(6000)
    check("refused: tried again now and then", 2 <= m <= 4 and last()[0][3] == "Eight", (m, last()))
    unplug(); advance(3000); check("without a phone: cleared", last() == ([""] * 4, ""), last())
    p = new_phone(); plug(p); check("the next phone", session(p)); advance(1500); check("does not begin with the last one's song", last() == ([""] * 4, ""), last())
    check("the log says whose sound it is, and which sign", "the sound is another's" in the_log() and "sign 3, with a picture: taken" in the_log())
    check("no song or street in the log", not [w for w in ("Secret", "Main Street", "Seven") if w in the_log()])



def story_16():
    """the small map on the driver display, off unless the user wants it, and the way to the settings from the small view"""
    if CPU == "A9": os.makedirs(os.path.join(UNIT, "Temp"), exist_ok=True)     # the other goes the way without
    def pieces(name):
        b = open(os.path.join(HERE, "tests", name), "rb").read(); at = [m.start() for m in re.finditer(b"\0\0\0?\1(?=[\x65\x41\x61\x21])", b)] + [len(b)]
        return b[:at[0]], [b[i:j] for i, j in zip(at, at[1:])]
    head, frames = pieces("map.h264"); black = pieces("map-black.h264")
    song = lambda *a: p.message(10, 0x8003, pb(*((i + 1, x) for i, x in enumerate(a) if x)))
    last = lambda: Dim.shown[-1][1:3] if Dim.shown else None
    image = lambda: Image.open(io.BytesIO(Dim.shown[-1][3])).convert("RGB")
    near = lambda c, d: all(abs(a - b) < 14 for a, b in zip(c, d))
    colours = lambda im: near(im.getpixel((10, 10)), (250, 20, 40)) and near(im.getpixel((110, 10)), (20, 200, 40)) and near(im.getpixel((10, 110)), (40, 80, 250)) and near(im.getpixel((110, 110)), (240, 220, 50))
    block = lambda im: [x for x in range(120) if min(im.getpixel((x, 60))) > 200]
    state = dict(i=0, sent=0)

    def draw(ms):
        """the phone draws whenever it may"""
        end = now + ms
        while now < end:
            if state["sent"] - p.acks.get(11, 0) < 1:
                p.data(11, 0, frames[state["i"] % len(frames)]); state["i"] += 1; state["sent"] += 1
            advance(50)
    focus = lambda: [x[3] for x in p.got if x[0] == 11 and x[2] == 0x8008]

    def begin():
        state.update(i=0); p.message(11, 0x8001, pb((1, 0), (2, 0))); p.message(11, 1, head); state["sent"] += 1
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("driver_display_map = 0\r\n")
    start(); place(4); advance(2500); p = new_phone(); plug(p); check("a phone", session(p), p.stage); advance(1000)
    check("switched off, and it stays so: no word of it to the phone, and nothing started", props["map"] == 0 and 11 not in p.services and "map:" not in the_log() and "map_dpi" not in the_log())
    emit("command(int,int)", 12, 1); advance(300); check("the switch is kept", props["map"] == 1 and "driver_display_map = 1" in open(os.path.join(DATA, "settings.txt")).read())
    unplug(); advance(2500); p = new_phone(); plug(p); check("with the next connection it is offered", session(p) and 11 in p.services and focus() == [[(1, 1)]], focus())
    song("One", "Band", "Album"); advance(1200); check("until it comes: the song", last() == (["Android Auto+", "Band", "Album", "One"], ""), last())
    p.message(11, 0x8001, pb((1, 0), (2, 0))); p.message(11, 1, black[0]); p.data(11, 0, black[1][0]); state["sent"] = 2; advance(2500)
    check("an empty one is not shown", last()[1] == "" and "nothing is drawn on it" in the_log() and p.acks.get(11) == 2, (last(), p.acks))
    p.message(4, 0x8001, pb((1, 1), (2, 0))); p.message(0, 18, pb((1, 1))); advance(500)                # the car shows us only while the sound is ours, and only then it is kept up to date
    begin(); draw(1500); im = image()
    check("the map: the square in the middle, small, the right way up, in the right colours", last()[0][3] == "One" and im.size == (120, 120) and len(Dim.shown[-1][3]) == 43254 and colours(im), (im.size, im.getpixel((10, 10)), last()))
    check("a plain path%s" % (", in memory" if CPU == "A9" else ", beside the settings without \\Temp"), last()[1].startswith("\\Temp\\" if CPU == "A9" else "\\HDD3\\Qt\\"), last()[1])
    n, k, seen = len(Dim.shown), state["sent"], set(); t0 = now
    for _ in range(14): draw(1000); seen.add(tuple(block(image())[:1]))
    at = [t for t, *_ in Dim.shown[n:]]
    check("it moves: %d stills in 14 s, 2.5 s apart" % len(at), 4 <= len(at) <= 6 and min(b - a for a, b in zip(at, at[1:])) >= 2400 and len(seen) >= 3 and colours(image()), (at, seen))
    check("the phone is held to 2.5 a second (%d)" % (state["sent"] - k), 20 <= state["sent"] - k <= 36, state["sent"] - k)
    p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); p.message(9, 0x8005, pb((1, 350))); draw(1500)
    check("a route runs: the turn", last()[0][0] == "Left, 350 m" and last()[1].endswith("turn2.png"), last())
    emit("command(int,int)", 12, 2); draw(4000)
    check("chosen for always: the map stays, with the turn in words", last()[0][0] == "Left, 350 m" and last()[1].endswith(".img") and colours(image()), last())
    n, seen = len(Dim.shown), set()
    for _ in range(14): draw(1000); seen.add(tuple(block(image())[:1]))
    at = [t for t, *_ in Dim.shown[n:]]
    check("and it moves on during the route: %d stills in 14 s" % len(at), 4 <= len(at) <= 6 and len(seen) >= 3 and all(s[1][0] == "Left, 350 m" for s in Dim.shown[n:]), (at, seen))
    check("without a line in the log for each still", the_log().count("the next turn, sign") <= 2, the_log().count("the next turn, sign"))
    emit("command(int,int)", 11, 1); draw(1500); emit("command(int,int)", 11, 2); draw(1500); n = len(Dim.shown); draw(6000)
    check("other choices do not disturb the map", len(Dim.shown) > n and last()[0][0] == "Left, 350 m" and all(s[2].endswith(".img") for s in Dim.shown[n:]), Dim.shown[-1][1:3])
    p.message(11, 0x8002); state["sent"] = p.acks[11]; advance(5000); check("the phone stops its map: the sign", last()[0][0] == "Left, 350 m" and last()[1].endswith("turn2.png"), last())
    begin(); draw(4000); check("and the map again, when it is back", last()[0][0] == "Left, 350 m" and last()[1].endswith(".img"), last())
    p.message(9, 0x8006, pb((1, pb((1, pb((1, 7))), (2, pb((1, "Main Street"))), *((3, pb((1, pb((1, k), (2, k == 4))))) for k in (4, 1)))))); draw(4000)
    check("lanes, with the map always: the map keeps its place", last()[1].endswith(".img") and colours(image()), last())
    emit("command(int,int)", 12, 1); draw(1500); check("the map only without a route: the lanes", last()[1].endswith(".bmp"), last())
    emit("command(int,int)", 12, 2); draw(4000); check("and the map again", last()[1].endswith(".img") and colours(image()), last())
    p.message(9, 0x8003, pb((1, 2))); draw(1500); check("it ends: the map", last()[1].endswith(".img") and colours(image()), last())
    n = len(focus()); p.data(11, 0, b"\0\0\0\1\x41" + rnd.randbytes(3000)); state["sent"] += 1; p.data(11, 0, rnd.randbytes(900)); state["sent"] += 1; advance(1500)
    check("a broken picture: a whole one is asked for", focus()[n:] == [[(1, 2)], [(1, 1)]], focus()[n:]); n = len(Dim.shown); begin(); draw(4000); check("and it goes on, without the cover in between", colours(image()) and all(s[2].endswith(".img") and "map" in s[2] for s in Dim.shown[n:]), [s[2] for s in Dim.shown[n:]])
    n = len(focus()); emit("command(int,int)", 12, 0); advance(1500); check("switched off: at once, and the phone draws no more", focus()[n:] == [[(1, 2)]] and last()[1] == "" and last()[0][3] == "One", (focus()[n:], last()))
    p.data(11, 0, frames[0]); advance(2500); check("what still comes is left alone", last()[1] == "")
    emit("command(int,int)", 12, 1); advance(300); check("on again: wanted", focus()[-1] == [(1, 1)]); state.update(i=0, sent=p.acks[11]); draw(4000); check("and there, though the phone did not begin anew", last()[1].endswith(".img") and colours(image()), last())
    emit("command(int,int)", 11, 0); advance(6000); check("the driver display switched off: no map either", last() == ([""] * 4, "") and focus()[-1] == [(1, 2)], (last(), focus()[-1])); emit("command(int,int)", 11, 2)
    # the settings from the small view
    big = lambda: p.last(1, 0x8008)[0]
    check("the phone has the big screen", big() == (1, 1) and props.get("pages", 0) == 0); place(3); advance(600); check("the small view too", big() == (1, 1))
    emit("command(int,int)", 13, 1); place(4); advance(600); check("the gear: full screen with the pages, the phone's picture stays away", props["pages"] == 1 and big() == (1, 2) and props["stage"] == 6)
    emit("command(int,int)", 13, 0); advance(600); check("back to the phone's picture", props["pages"] == 0 and big() == (1, 1))
    emit("command(int,int)", 13, 1); advance(300); place(3); advance(300); check("made small: the phone's picture again", props["pages"] == 0 and big() == (1, 1)); place(4); advance(600); check("and large", big() == (1, 1))
    unplug(); advance(3000); check("without a phone: cleared", last() == ([""] * 4, ""), last())
    check("the log has its times, and nothing seen on it", "[map] picture 1 took" in the_log() and "Main Street" not in the_log())


def story_17():
    """what is switched off, taken away or broken off in the middle"""
    start(); place(4); advance(2500)
    emit("command(int,int)", 7, 0); advance(200)
    p = new_phone(); plug(p); check("a phone is connected", session(p), p.stage)
    # the microphone switched off: a phone hangs up on a unit that has none
    check("switched off, the microphone is offered all the same", 7 in p.services, sorted(p.services))
    ask = lambda on: p.message(7, 0x8005, pb((1, on), (4, 2)))
    ask(1); advance(2500); check("but not opened: the phone gets silence, as fast as sound (%d ms)" % (len(p.mic) // 32), not Car.mic_open and not [x for x in Car.log if x[0] == "mic"] and not any(p.mic) and 1000 <= len(p.mic) // 32 <= 2600, len(p.mic) // 32)
    ask(0); advance(300); n = len(p.mic); advance(500); check("until it has heard enough", len(p.mic) == n)
    emit("command(int,int)", 7, 1); advance(200); ask(1); advance(1500); check("switched on, it is heard", Car.mic_open and any(p.mic[n:]))
    tell_car(12, 0); advance(300); n = len(p.mic); advance(1000); check("the car takes the microphone from whoever asked for it: we did not, the phone goes on hearing", Car.mic_open and len(p.mic) > n and any(p.mic[n:]), (Car.mic_open, len(p.mic) - n))
    ask(0); advance(300); check("closed when the phone has heard enough", not Car.mic_open)
    Car.mic_free = False; ask(1); advance(1500); n = len(p.mic); advance(1000); check("the car would refuse it to an app: heard all the same", Car.mic_open and any(p.mic[n:]))
    Car.mic_flows = False; advance(1150); n = len(p.mic); advance(250); check("nothing comes from it any more: closed, silence for the phone", not Car.mic_open and len(p.mic) > n and not any(p.mic[n:]), (Car.mic_open, len(p.mic) - n))
    Car.mic_flows = True; advance(600); n = len(p.mic); advance(1000); check("and opened again by itself, in the same question", Car.mic_open and any(p.mic[n:]), len(p.mic) - n); ask(0); advance(300)
    Car.mic_works = False; n = len(p.mic); ask(1); advance(1500); check("it does not open: silence for the phone", not Car.mic_open and len(p.mic) > n and not any(p.mic[n:]), len(p.mic) - n)
    Car.mic_works = True; advance(800); n = len(p.mic); advance(500); check("and heard as soon as it does", Car.mic_open and any(p.mic[n:])); ask(0); advance(300); check("and closed", not Car.mic_open)
    check("a call is never refused its sound for us, nor its microphone changed: neither is asked for", not [x for x in Car.log if x[0] in ("claims", "mode")], Car.log)
    # another source takes the sound, at any moment: it must keep it, though the car would give it back to whoever asks
    p.message(0, 18, pb((1, 1))); until(lambda: p.last(0, 19)); p.message(4, 0x8001, pb((1, 1), (2, 0)))
    sent, t0 = 0, now
    def flow():
        nonlocal sent
        while now - t0 > sent * 40: sent += 1; p.data(4, sent * 40000, struct.pack("<3840h", *[3000] * 3840))
    every.append(flow); advance(1500); kept = []
    for k in range(50):                                 # we ask for it again once a second: the moments around that
        tell_car(6, 0); advance(200); tell_car(6, 1); advance(960 + 4 * k); tell_car(6, 0); advance(100); n = len(Car.played[5]); advance(150)
        kept.append(len(Car.played[5]) == n)
    check("the source that takes the sound keeps it, whenever that is", all(kept), kept.count(False)); every.clear()
    # a finger that is down when the cable goes
    emit("finger(int,int,int,int)", 0, 5, 5000, 5000); advance(100); check("a finger", p.touches == [(0, 0, [(314, 360, 0)])], p.touches)
    unplug(); advance(3000); p = new_phone(); plug(p); check("the next phone", session(p))
    emit("finger(int,int,int,int)", 0, 6, 2500, 5000); emit("finger(int,int,int,int)", 1, 6, 2500, 5000); advance(200)
    check("does not get the finger of the last one", p.touches == [(0, 0, [(157, 360, 0)]), (1, 0, [(157, 360, 0)])], p.touches)


def story_18():
    """an upright picture, and a decoder that does not take one"""
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("portrait = 1\r\n")
    start(); place(4); advance(2500); p = new_phone(); plug(p); check("a phone is connected", session(p), the_log()[-1500:])
    v = dict(unpb(one(p.services[1][1], 4))); check("720x1280 is asked for, with margins above and below", (v[1], v[3], v[4], v[5]) == (6, 0, 456, 154), v)
    check("the touch area is what is shown", dict(unpb(one(p.services[2][1], 2))) == {1: 720, 2: 824, 3: 1})
    advance(300); y, uv = picture(0, 720, 1280, 736, 1280); cut = lambda b, a, n: b"".join(b[i * 736:i * 736 + 720] for i in range(a, a + n))
    check("the part between the margins, point for point", drawn[11] == (720, 824, 0x1909, cut(y, 228, 824)) and drawn[12] == (360, 412, 0x190A, cut(uv, 114, 412)), {k: v[:3] for k, v in drawn.items() if k in (11, 12)})
    check("fills the full screen", drawn.get("at") == (10, 1024 - 56 - 856, 748, 856), drawn.get("at"))
    emit("finger(int,int,int,int)", 0, 1, 5000, 9990); emit("finger(int,int,int,int)", 1, 1, 5000, 9990); advance(200); check("a finger near its lower edge", p.touches == [(0, 0, [(360, 823, 0)]), (1, 0, [(360, 823, 0)])], p.touches)
    unplug(); advance(3000); Decoder.tallest = 1088; p = new_phone(); plug(p); until(lambda: p.services, 20000); p.open_all(); advance(500); p.message(1, 0x8001, pb((1, 1), (2, 0))); video(p, 0, 3000, config=True)
    check("refused by the decoder: a lying one is asked for by itself", until(lambda: Usb.phone is not p and Usb.connected, 40000) and session(Usb.phone), the_log()[-1500:]); p = Usb.phone
    v = dict(unpb(one(p.services[1][1], 4))); s = open(os.path.join(DATA, "settings.txt")).read()
    check("still with 720 lines, and so it stays", (v[1], v[3], v[4]) == (2, 652, 0) and "portrait = 0" in s and "resolution = 720" in s, (v, s))


def story_19():
    """the car starts the app: collapsed, and full screen is taken back"""
    global resume, clock_ahead, now
    resume = 0x32F301; start(2); asks = lambda: len(full_asked)
    advance(1500); check("collapsed: not at once", asks() == 0); advance(1500); check("then it asks for full screen", asks() == 1 and "started by the car" in the_log(), asks())
    advance(20000); check("three times, and no more", asks() == 3, asks()); advance(20000); check("also later", asks() == 3, asks())
    place(3); advance(700); check("opened: not at once", asks() == 3, asks()); advance(1500); check("but a second later", asks() == 4, asks())
    place(4); advance(4600); place(3); advance(2500); check("taken back after 4.6 s, as seen in a car: asked for again", asks() == 5, asks())
    place(4); advance(12000); check("it stays", "full screen stays" in the_log()); place(3); advance(15000); check("made small after that, it stays small", asks() == 5, asks())
    advance(180000); clock_ahead += 7200; advance(3000); check("the unit has slept: asked for again", asks() == 6 and "the unit has slept" in the_log(), asks())
    advance(1000); emit("finger(int,int,int,int)", 0, 1, 5000, 5000); emit("finger(int,int,int,int)", 1, 1, 5000, 5000); advance(20000); check("a finger in the small view: no more", asks() == 6, asks())
    clock_ahead += 7200; advance(1300); emit("command(int,int)", 14, 0); advance(15000); s = open(os.path.join(DATA, "settings.txt")).read(); n = asks()
    check("switched off, and kept", props["fullScreen"] == 0 and "full_screen = 0" in s, s); clock_ahead += 7200; advance(20000); check("it no longer asks", asks() == n, asks() - n)


def story_20():
    """the car starts the app, and full screen is taken back every time"""
    global resume
    resume = 1; start(2); advance(1000); place(3); asks = lambda: len(full_asked)
    for k in range(5): advance(2500); place(4); advance(3000); place(3)
    advance(20000); check("three times at most", asks() == 3 and "not asked for again" in the_log(), asks())


def story_21():
    """full screen by itself is off"""
    global resume
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("full_screen = 0\r\n")
    resume = 1; start(2); advance(20000); place(3); advance(15000); check("it never asks", not full_asked and props["fullScreen"] == 0, full_asked)
    emit("fullScreenAsked()"); advance(200); check("the button still does", len(full_asked) == 1)


def live_map(part):
    """the live map, on the driver display's own plane: a test that the user has to choose"""
    def pieces(name):
        b = open(os.path.join(HERE, "tests", name), "rb").read(); at = [m.start() for m in re.finditer(b"\0\0\0?\1(?=[\x65\x41\x61\x21])", b)] + [len(b)]
        return b[:at[0]], [b[i:j] for i, j in zip(at, at[1:])]
    head, frames = pieces("map.h264"); black = pieces("map-black.h264")
    state = dict(i=0, sent=0); marker = os.path.join(DATA, "plane.try")

    def draw(ms):
        end = now + ms
        while now < end:
            if state["sent"] - p.acks.get(11, 0) < 2:
                p.data(11, 0, frames[state["i"] % len(frames)]); state["i"] += 1; state["sent"] += 1
            advance(10); Plane.nav() if Plane.goes else None

    def begin(h=head):
        state.update(i=0, sent=p.acks.get(11, 0) + 1); p.message(11, 0x8001, pb((1, 0), (2, 0))); p.message(11, 1, h)

    def connect():
        global_phone = new_phone(); plug(global_phone); assert session(global_phone); advance(500); return global_phone

    def seen(frame): return lambda x, y: tuple(frame[(y * 640 + x) * 4 + k] for k in (2, 1, 0))
    near = lambda c, d: all(abs(a - b) < 14 for a, b in zip(c, d))

    def colours(frame):                                  # the test picture has them in the corners of its middle square, 80 from the edge here
        a = seen(frame); return near(a(120, 40), (250, 20, 40)) and near(a(520, 40), (20, 200, 40)) and near(a(120, 440), (40, 80, 250)) and near(a(520, 440), (240, 220, 50))
    song = lambda: p.message(10, 0x8003, pb((1, "One"), (2, "Band"), (3, "Album")))
    start(); place(4); advance(2500)
    own = os.path.join(DATA, "plane.own"); mine = lambda: Plane.whose() == "ours"; Plane.goes = True      # the navigation draws all the time
    given_back = lambda: Plane.whose() == "car" and [Plane.regs[0x1B6], Plane.regs[0x1B7]] == Plane.cars and not Plane.pieces and not os.path.exists(own)
    if part == 11:                                           # a picture of a size of its own, for a driver display theme that shows more of it
        offer = lambda: dict(unpb(one(p.services[11][1], 4)))
        def still():                                         # the same picture of the phone each time
            begin(); draw(700); state["i"] = 0; begin(); p.data(11, 0, frames[0]); state["sent"] += 1; advance(400); return Plane.frames[-1][1]
        emit("command(int,int)", 12, 3); advance(200); p = connect(); usual = seen(still())
        check("as it comes: 800x480 with 160 left empty beside it", (offer()[1], offer()[3], offer().get(4, 0)) == (1, 160, 0), offer())
        emit("command(int,int)", 19, 400); emit("command(int,int)", 20, 400); unplug(); advance(2500); p = connect()
        check("a size alone changes nothing: Standard is as the car has it", (offer()[1], offer()[3]) == (1, 160) and props["mapWidth"] == 400 and props["mapHeight"] == 400, offer())
        emit("command(int,int)", 18, 2); unplug(); advance(2500); p = connect()
        check("nor with Full: all of the 640x480 the unit sends, nothing covered but our card's room", (offer()[1], offer()[3]) == (1, 160) and [dict(unpb(m[1])) for m in unpb(offer()[11]) if m[0] == 3] in ([{1: 140, 2: 0, 3: 0, 4: 0}], [{1: 140}]), offer())
        emit("command(int,int)", 18, 3); emit("command(int,int)", 21, 0); unplug(); advance(2500); p = connect(); a = seen(still())      # 21: in its own shape, which the page does not offer
        check("400x400 is asked for as the middle of 800x480", (offer()[1], offer()[3], offer()[4]) == (1, 400, 80) and "asked for in 400x400, the middle of a picture of 800x480, and shown as 480x480" in the_log(), offer())
        check("black beside it on the display", all(a(x, y) == (0, 0, 0) for x in (0, 40, 79, 560, 600, 639) for y in (0, 240, 479)))
        spots = [(x, y) for x in range(80, 560, 7) for y in range(0, 480, 7)]; off = [(x, y) for x, y in spots if a(x, y) != usual(200 + (x - 80) * 400 // 480 - 80, 40 + y * 400 // 480)]
        check("and its middle 400x400 fills the 480x480 between: every point is the one of the picture it stands for", not off and len({a(x, y) for x, y in spots}) > 8, off[:5])
        emit("command(int,int)", 19, 401); emit("command(int,int)", 20, 399); unplug(); advance(2500); p = connect(); a = seen(still())
        spots = [(x, y) for x in range(79, 561, 7) for y in range(0, 480, 7)]; off = [(x, y) for x, y in spots if a(x, y) != usual(199 + (x - 79) * 401 // 482 - 80, 40 + y * 399 // 480)]
        check("odd numbers too, to the point: 401x399 with 399 and 81 left empty", (offer()[1], offer()[3], offer()[4]) == (1, 399, 81) and not off and a(78, 240) == (0, 0, 0) and a(561, 240) == (0, 0, 0), (offer(), off[:5]))
        emit("command(int,int)", 19, 400); emit("command(int,int)", 20, 400); emit("command(int,int)", 21, 1); unplug(); advance(2500); p = connect(); a = seen(still())
        spots = [(x, y) for x in range(0, 640, 7) for y in range(0, 480, 7)]; off = [(x, y) for x, y in spots if a(x, y) != usual(200 + x * 400 // 640 - 80, 40 + y * 400 // 480)]
        check("Fill: the same 400x400 over all of the plane, for a display that stretches it back", not off and "all of it, whatever its shape" in the_log(), off[:5])
        emit("command(int,int)", 19, 2400); emit("command(int,int)", 20, 700); unplug(); advance(2500); p = connect()
        check("a display of 2400x700: half of it in the same shape, 1200x350, the middle of 1280x720", (offer()[1], offer()[3], offer()[4]) == (2, 80, 370) and "1/2 of it is asked for" in the_log(), offer())
        emit("command(int,int)", 19, 900); emit("command(int,int)", 20, 909); unplug(); advance(2500); p = connect()
        check("900x909 is the middle of 1920x1080", (offer()[1], offer()[3], offer()[4]) == (3, 1020, 171) and "asked for in 900x909" in the_log(), offer())
        emit("command(int,int)", 19, 1000); emit("command(int,int)", 20, 600); unplug(); advance(2500); p = connect()
        check("1000x600 the middle of 1280x720", (offer()[1], offer()[3], offer()[4]) == (2, 280, 120), offer())
        emit("command(int,int)", 19, 150); emit("command(int,int)", 20, 150); unplug(); advance(2500); p = connect()
        check("too small to be a picture: 640x480 as ever, and the log says why", (offer()[1], offer()[3]) == (1, 160) and "is not asked for" in the_log(), offer())
        emit("command(int,int)", 19, 0); unplug(); advance(2500); p = connect()
        check("Custom with no size yet: 640x480", (offer()[1], offer()[3]) == (1, 160), offer())
        room = lambda: [dict(unpb(m[1])) for m in unpb(offer()[11]) if m[0] == 3]
        emit("command(int,int)", 18, 0); unplug(); advance(2500); p = connect(); ours = (p.asked, room())
        emit("command(int,int)", 25, 1); unplug(); advance(2500); p = connect()
        check("turn by turn, ours as it comes: the phone is asked to leave its card out, and room is kept for ours", ours == (43, [{1: 140, 2: 72, 3: 80, 4: 80}]), ours)
        check("turn by turn, the app's: the phone draws its own card into the map, with no room kept for ours", p.asked == 6 and room() == [{1: 44, 2: 72, 3: 80, 4: 80}] and props["turnCard"] == 1 and "map_card = 1" in open(os.path.join(DATA, "settings.txt")).read(), (p.asked, room()))
        begin(); draw(600); route = lambda: (p.message(9, 0x8003, pb((1, 1))), p.message(9, 0x8006, pb((1, pb((1, pb((1, 7))), (2, pb((1, "Ring Road"))))))), p.message(9, 0x8007, pb((1, pb((1, pb((1, 300), (2, "300"), (3, 1))))))))
        route(); advance(400); draw(400); check("and ours is not drawn over it", "shown by us" not in the_log()[-3000:], the_log()[-800:])
        return
    if part == 0:
        emit("command(int,int)", 12, 1); p = connect(); begin(); draw(1500)
        check("the small still map touches nothing of it", not Plane.calls and "dtd" not in files.values() and p.acks[11] > 1)
        emit("command(int,int)", 12, 3); draw(800); check("live is kept, and waits for the next connection", not Plane.calls and "driver_display_map = 3" in open(os.path.join(DATA, "settings.txt")).read())
        unplug(); advance(2500); p = connect(); song()
        begin(black[0]); p.data(11, 0, black[1][0]); state["sent"] += 1; advance(600); check("nothing drawn by the phone: the navigation keeps the display", not Plane.frames and not Plane.calls)
        begin(); draw(100); check("a mark while it starts, and a note of what is ours", os.path.exists(marker) and struct.unpack("<2I", open(own, "rb").read()) == tuple(Plane.pieces.values()))
        Plane.looks.clear(); draw(3900); ours = Plane.frames
        check("the live map: %d frames in 4 s" % len(ours), len(ours) > 60 and mine(), len(ours))
        check("no flicker: the navigation flips %d times, and never is its map on the display" % len(Plane.looks), len(Plane.looks) > 300 and set(Plane.looks) == {"ours"}, set(Plane.looks))
        check("the 640x480 in the middle, the right way up, in the right colours", colours(ours[-1][1]), [seen(ours[-1][1])(x, y) for x, y in ((120, 40), (520, 40), (120, 440), (520, 440))])
        check("every frame is whole and opaque, the first as well", all(f[1][3::4] == b"\xff" * (640 * 480) for f in ours))
        check("the car's own buffers are untouched", all(bytes(uc.mem_read(a - Plane.APART, Plane.BYTES)) == b"\x11" * Plane.BYTES for a in Plane.cars))
        check("a buffer that was on the display rests for 20 ms before it is painted", min(b[0] - a[0] for a, b in zip(ours, ours[1:])) >= 20)
        check("every picture is answered for once", 0 <= state["sent"] - p.acks[11] <= 2, (state["sent"], p.acks[11]))
        check("the mark is gone", not os.path.exists(marker))
        check("the cover's place is left to the song", Dim.shown[-1][1][3] == "One" and not Dim.shown[-1][2].endswith(".img"), Dim.shown[-1][1:3])
        return
    if part in (7, 8):                                        # the look it has on an IHU 3.0: the phone's card left out, the gauges' room, a small card of ours
        left_out = lambda: [m[1] for m in unpb(dict(unpb(one(p.services[11][1], 4)))[11]) if m[0] == 5]
        room = lambda: [dict(unpb(m[1])) for m in unpb(dict(unpb(one(p.services[11][1], 4)))[11]) if m[0] == 3]
        route = lambda on: (p.message(9, 0x8003, pb((1, 1 if on else 2))), on and (p.message(9, 0x8004, pb((1, "\u00d6stergatan"), (2, 1), (3, 4))), p.message(9, 0x8005, pb((1, 350)))))
        whole = lambda: [[seen(Plane.frames[-1][1])(x, y) for x in range(0, 640, 5)] for y in range(0, 480, 5)]
        def card():
            """what a route changes on the display, in steps of 5 points: the rows and columns, and how many of them are white"""
            state["i"] = 0; route(False); advance(300); draw(300); emit_i = state["i"]; before = whole_at(emit_i); route(True); advance(300); after = whole_at(emit_i)
            at = [(x * 5, y * 5) for y in range(96) for x in range(128) if not near(before[y][x], after[y][x])]
            return at, sum(min(after[y // 5][x // 5]) > 200 for x, y in at)
        def whole_at(i):                                 # with the same picture of the phone both times
            begin(); draw(700); state["i"] = 0; begin(); p.data(11, 0, frames[0]); state["sent"] += 1; advance(400); return whole()
        emit("command(int,int)", 12, 3); advance(200)
        if part == 7 and CPU == "A15":                     # the unit's own arrows: only the one to the left does lead to where its number says
            d = os.path.join(UNIT, "SD2", "APL", "RES", "Navi", "DIM_TBT", "IMAGE"); os.makedirs(d)
            arrow = struct.pack("<HHI", 64, 64, 0x4801) + bytes(255 if (y > 24 and 40 <= x < 48) or (24 < y <= 34 and 8 <= x < 48) else 0 for y in range(64) for x in range(64))
            at = [0xFFFFFFFF] * 1020; at[1006] = at[1007] = 0; open(os.path.join(d, "DIMTbT.symb"), "wb").write(struct.pack("<8I", 32, 0x1234, 32, 4080, 4112, 0, 0, 0) + struct.pack("<1020I", *at) + arrow)
        if part == 7:
            p = connect(); check("the phone is asked for 4.3, and to leave its card out", p.asked == 43 and left_out() == [5], (p.asked, left_out()))
            check("it knows what the gauges and the card cover", room() == [{1: 140, 2: 72, 3: 80, 4: 80}] and dict(unpb(one(p.services[11][1], 4)))[5] == 140, room())
            begin(); draw(1000); check("without a route: the map alone", colours(Plane.frames[-1][1]) and "shown by us" not in the_log())
            at, white = card(); xs, ys = [x for x, _ in at], [y for _, y in at]
            check("a route: our card between the gauges, and nothing beside it", at and 100 <= min(xs) < 115 and 525 < max(xs) < 540 and 50 <= min(ys) < 60 and 125 <= max(ys) < 134, (min(xs), max(xs), min(ys), max(ys)) if at else at)
            check("with something written on it", white > 20 and "shown by us" in the_log(), white)
            if CPU == "A15":
                a = seen(Plane.frames[-1][1]); on = lambda x, y: min(a(118 + x * 60 // 64, 62 + y * 60 // 64)) > 235
                check("the car's own arrow, where it leads the right way", "the car's own arrows: 1 of 13" in the_log() and on(44, 55) and on(44, 30) and on(12, 30) and not on(20, 50) and not on(56, 30), [on(44, 55), on(44, 30), on(12, 30), on(20, 50), on(56, 30)])
            check("every picture is answered for once", 0 <= state["sent"] - p.acks[11] <= 2, (state["sent"], p.acks[11]))
            route(False); advance(300); draw(500); check("the route ends: the map alone", colours(Plane.frames[-1][1]) and near(seen(Plane.frames[-1][1])(120, 40), seen(Plane.frames[-1][1])(120, 60)))
            check("the picture on the big screen is asked for as before", dict(unpb(one(p.services[1][1], 4)))[1] == 2)
            song(); draw(500); check("a song is not shown on the map unless it is asked for", colours(Plane.frames[-1][1]))
            emit("command(int,int)", 26, 1); emit("command(int,int)", 6, 2); advance(2300); check("music on the map: kept", "map_song = 1" in open(os.path.join(DATA, "settings.txt")).read() and props["mapSong"] == 1); draw(800); check("and the song is there at once, over the map's lower edge: no new connection for it", not colours(Plane.frames[-1][1]) and "the song is below the map" in the_log(), the_log()[-300:])
            unplug(); advance(3000); p = connect(); check("the phone keeps to the part between the turn and the song", room()[0] == {1: 120, 2: 124, 3: 96, 4: 96}, room())
            begin(); draw(800); check("nothing plays: the whole map", colours(Plane.frames[-1][1]))
            b = io.BytesIO(); Image.new("RGB", (256, 256), (10, 200, 30)).save(b, "PNG"); p.message(10, 0x8003, pb((1, "One"), (2, "Band"), (3, "Album"), (4, b.getvalue()))); draw(1200)
            a = seen(Plane.frames[-1][1]); green = sum(a(x, y) == (10, 200, 30) for x in range(640) for y in range(362, 480))
            check("the song with its cover is below the map", green == 44 * 44 and sum(min(a(x, y)) > 235 for x in range(152, 540) for y in range(362, 410)) > 60, green)
            check("the map above it goes on, and beside it all is dark", near(a(120, 40), (250, 20, 40)) and near(a(520, 40), (20, 200, 40)) and max(a(20, 380) + a(620, 460)) < 30, (a(120, 40), a(520, 40), a(20, 380)))
            route(True); draw(700); a = seen(Plane.frames[-1][1]); check("with a route, both", sum(min(a(x, y)) > 235 for x in range(190, 530) for y in range(50, 134)) > 60 and a(122, 386) == (10, 200, 30), a(122, 386))
            emit("command(int,int)", 6, 1); advance(2300); draw(900); a = seen(Plane.frames[-1][1]); black = sum(max(a(x, y)) < 60 for x in range(152, 540) for y in range(362, 410))
            check("the light theme: the song is on light, as the map is, with its name dark and its cover as it was; the turn stays as it is", min(a(20, 380) + a(620, 460)) > 220 and black > 60 and a(122, 386) == (10, 200, 30) and sum(min(a(x, y)) > 235 for x in range(190, 530) for y in range(50, 134)) > 60, (a(20, 380), black))
            emit("command(int,int)", 6, 2); advance(2300); draw(900); a = seen(Plane.frames[-1][1]); check("and dark again", max(a(20, 380) + a(620, 460)) < 40)
            route(False); p.message(10, 0x8003, pb((1, "Two"), (2, "Band"))); draw(1200); a = seen(Plane.frames[-1][1]); check("the next song has no cover: the old one is gone", not any(a(x, y) == (10, 200, 30) for x in range(100, 540, 3) for y in range(362, 410, 3)))
            emit("command(int,int)", 26, 0); draw(500); check("switched off: the whole map at once", colours(Plane.frames[-1][1])); check("no title in the log", "Band" not in the_log())
            for area, want in ((1, {1: 140, 2: 36, 3: 40, 4: 40}), (2, {1: 140, 2: 0, 3: 0, 4: 0})):      # a driver display theme with a larger opening; our card keeps its room above
                emit("command(int,int)", 18, area); unplug(); advance(2500); p = connect()
                check("the live map area %d is told to the phone at the next connection" % area, room() == [want] and "live_map_area = %d" % area in open(os.path.join(DATA, "settings.txt")).read(), room())
        else:
            p = new_phone(); p.oldest = 1; plug(p); check("a phone that refuses 4.3", until(lambda: p.stage == "refused") and p.asked == 43); advance(1000); unplug(); advance(3000)
            p = new_phone(); p.oldest = 1; plug(p); check("the next try is with 1.6, and it works", session(p) and p.asked == 6, (p.stage, p.asked)); advance(500)
            begin(); draw(500); at, _ = card(); check("the phone draws its card, we do not", mine() and not at, at[:4])
        return
    if part in (12, 13):                                         # the song below the map, whatever size the map has
        room_ = lambda: [dict(unpb(m[1])) for m in unpb(dict(unpb(one(p.services[11][1], 4))).get(11, b"")) if m[0] == 3] or [{}]; room = lambda: room_()[0]      # {}: nothing is covered, and nothing is said
        def shown():                                         # how many points of the cover are on the display, and in which rows
            begin(); draw(700); b = io.BytesIO(); Image.new("RGB", (256, 256), (10, 200, 30)).save(b, "PNG"); p.message(10, 0x8003, pb((1, "One"), (2, "Band"), (4, b.getvalue()))); draw(1200)
            a = seen(Plane.frames[-1][1]); rows_ = [y for y in range(480) for x in range(100, 200) if a(x, y) == (10, 200, 30)]; return (len(rows_), min(rows_), max(rows_)) if rows_ else (0, 0, 0)
        def ask(*what):
            for n, v in what: emit("command(int,int)", n, v)
            unplug(); advance(2500); return connect()
        emit("command(int,int)", 12, 3); advance(200)
        if part == 13:
            p = connect(); p = ask((18, 3), (19, 2400), (20, 700)); r = room(); check("a picture of 1200x350 over all of the plane: its rows count", (r[1], r[2]) == (120 * 350 // 480, 124 * 350 // 480) and shown() == (1936, 367, 410), r)
            p = ask((21, 0)); r = room(); top = (480 - 640 * 350 // 1200) // 2; check("in its own shape, black above and below: what the song covers of it", not r.get(1) and abs(r.get(2, 0) - max(0, 480 - 356 - top) * 1200 // 640) <= 2 and shown() == (1936, 367, 410), (r, top))
            p.message(10, 0x8003, pb((1, "\uc11c\uc6b8"), (2, "Band"))); draw(1200); a = seen(Plane.frames[-1][1]); check("a title in Korean, which neither our letters nor the Japanese ones have, is drawn by the unit, once", [t for t, h in Ink.drawn] == ["\uc11c\uc6b8"] and sum(min(a(x, y)) > 235 for x in range(100, 150) for y in range(362, 388)) > 400, Ink.drawn); return
        p = connect(); r = room()
        check("numbers from the file that leave no room for a song: they stay, and the map is whole", r == {1: 300, 2: 72, 3: 80, 4: 80} and shown()[0] == 0 and "no room for the song" in the_log(), r)
        p = ask((18, 0)); r = room(); check("the car's own theme, and the sides where the gauges are widest", r == {1: 120, 2: 124, 3: 96, 4: 96} and shown() == (1936, 367, 410), r)
        wrong = 0
        for k in range(3):                                   # at other moments of the thread that makes the covers ready, which looks every 200 ms
            shown(); advance(70 * k); p.message(10, 0x8003, pb((1, "Two"), (2, "Band"))); n = len(Plane.frames); p.data(11, 0, frames[state["i"] % len(frames)]); state["i"] += 1; state["sent"] += 1
            until(lambda: len(Plane.frames) > n, 1000); a = seen(Plane.frames[-1][1]); wrong += a(122, 386) == (10, 200, 30) or sum(min(a(x, y)) > 235 for x in range(152, 252) for y in range(362, 410)) < 20
        check("the next song, in the very next picture: not with the cover of the last one", not wrong, wrong)
        p = ask((18, 1)); r = room(); check("a larger opening", r == {1: 120, 2: 124, 3: 40, 4: 40} and shown() == (1936, 367, 410), r)
        p = ask((18, 2)); r = room(); check("Full: the sides are free, the song has its room", {1: 120, 2: 124}.items() <= r.items() and not r.get(3) and shown() == (1936, 367, 410), r)
        p = ask((25, 1), (18, 0)); r = room(); check("the phone's own card with the turn: it has the whole room above the song", r == {1: 44, 2: 124, 3: 96, 4: 96} and shown()[0] == 1936, r)
        check("frames ahead is not touched by any of it", props["picturesAhead"] == 4 and "Band" not in the_log(), props["picturesAhead"]); return
    if part == 14:                                       # the song alone, without the map
        kept = lambda: open(os.path.join(DATA, "settings.txt")).read()
        def green(): a = seen(Plane.frames[-1][1]); return [y for y in range(480) for x in range(100, 200) if a(x, y) == (10, 200, 30)]
        def same(rows): a, b = [bytes(uc.mem_read(a - Plane.APART, Plane.BYTES)) for a in Plane.pieces.values()]; return all(a[y * 2560:y * 2560 + 2560] == b[y * 2560:y * 2560 + 2560] for y in rows)      # neither buffer has kept what was before
        def bare(rows): a = seen(Plane.frames[-1][1]); return all(max(a(x, y)) < 40 for y in rows for x in range(0, 640, 5))
        [emit("command(int,int)", n, v) for n, v in ((6, 2), (26, 1), (27, 1), (12, 3))]; advance(2300)
        check("music without the map: kept, and the page is told", "song_alone = 1" in kept() and props["songAlone"] == 1 and props["mapSong"] == 1 and props["map"] == 3)
        p = connect(); begin(); draw(800); check("nothing plays yet: dark, and no map", mine() and bare(range(0, 480, 4)))
        b = io.BytesIO(); Image.new("RGB", (256, 256), (10, 200, 30)).save(b, "PNG"); p.message(10, 0x8003, pb((1, "One"), (2, "Band"), (4, b.getvalue()))); draw(1200); g = green()
        check("the song with its cover in the middle, on dark, in both buffers", same(range(480)) and len(g) == 1936 and (min(g), max(g)) == (205, 248) and bare(list(range(0, 160, 4)) + list(range(296, 480, 4))), (len(g), g[:1], g[-1:]))
        left = re.findall(r"\[plane\] 30 frames.*; (\d+) of 100 rows left as they were", the_log()); check("what is ours alone is not painted again and again", left and int(left[-1]) >= 70, left)
        for a in Plane.pieces.values():                      # something else has written over the song, in both of our buffers
            for y in (170, 200, 201, 250): uc.mem_write(a - Plane.APART + y * 2560, b"\x55" * 2560)
        n = len(Plane.frames); draw(2600); check("every row is written now and then all the same: what was spoilt is right again, in both buffers", len(Plane.frames) - n > 64 and same(range(480)) and len(green()) == 1936 and bare(range(0, 160, 4)), len(Plane.frames) - n)
        a = seen(Plane.frames[-1][1]); check("and its name", sum(min(a(x, y)) > 235 for x in range(152, 540) for y in range(203, 251)) > 60)
        p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "\u00d6stergatan"), (2, 1), (3, 4))); p.message(9, 0x8005, pb((1, 350))); draw(700); check("no turn over it: that belongs to the map", bare(range(0, 160, 4)) and "shown by us" not in the_log())
        n = len([1 for c, _, k, m in p.got if (c, k) == (11, 0x8008)]); emit("command(int,int)", 27, 0); advance(100); check("without a new stream, which would close the display for a moment", len([1 for c, _, k, m in p.got if (c, k) == (11, 0x8008)]) == n); draw(700); a = seen(Plane.frames[-1][1]); g = green()
        check("the map switched on: at once, with the turn above and the song below", same(range(364, 480)) and near(a(120, 40), (250, 20, 40)) and (min(g), max(g)) == (367, 410) and sum(min(a(x, y)) > 235 for x in range(190, 530) for y in range(50, 134)) > 60, (a(120, 40), g[:1], g[-1:]))
        emit("command(int,int)", 27, 1); draw(700); g = green(); check("and off again: the song alone", same(range(480)) and bare(range(0, 160, 4)) and g and min(g) == 205)
        emit("command(int,int)", 6, 1); advance(2300); draw(900); a = seen(Plane.frames[-1][1]); check("the light theme: light from edge to edge, in both buffers", same(range(480)) and all(min(a(x, y)) > 220 for y in list(range(0, 160, 8)) + list(range(296, 480, 8)) for x in range(0, 640, 10)) and len(green()) == 1936)
        emit("command(int,int)", 12, 0); advance(1500); check("both off: the driver display is given back to the car", not mine() and props["map"] == 0)
        emit("command(int,int)", 27, 0); emit("command(int,int)", 26, 0); emit("command(int,int)", 12, 3); p = connect() if not Usb.connected else p; check("no title in the log", "Band" not in the_log()); return
    if part == 10:
        dim_head, dim = pieces("map-dim.h264"); one_of = lambda h, f: (begin(h), p.data(11, 0, f), state.update(sent=state["sent"] + 1), advance(600))
        emit("command(int,int)", 12, 3); p = connect(); one_of(dim_head, dim[0]); check("a faint picture, 20 of 1500 points lit: the live map does not open for it", not Plane.frames and not Plane.calls)
        begin(); draw(1000); check("a map: it is on the display", mine()); n = len(Plane.frames)
        closed = the_log().count("[plane] closed after"); p.message(11, 1, dim_head); p.data(11, 0, dim[0]); state["sent"] += 2; advance(600)      # in the stream that runs: a beginning would close it anyway
        check("the same faint picture does not close it", mine() and len(Plane.frames) > n and the_log().count("[plane] closed after") == closed and not colours(Plane.frames[-1][1]), (Plane.whose(), len(Plane.frames) - n, the_log().count("[plane] closed after") - closed))
        one_of(black[0], black[1][0]); check("a black one does", given_back())
        begin(); draw(600); check("back", mine())
        for i in range(12): Plane.regs.update({0x1B6: Plane.cars[0], 0x1B7: Plane.cars[1]}); draw(150); advance(61000)
        draw(300); check("the car takes the display back twelve times, each a minute after the last: the map stays", mine() and "again and again" not in the_log() and the_log().count("ours once more") == 12, the_log().count("ours once more"))
        unplug(); advance(2500); Plane.kind = 0; p = connect(); begin(); draw(1500); check("a unit that does not say its display's kind: 3 s are waited", not mine())
        draw(2500); check("then the map is there", mine()); one_of(black[0], black[1][0]); check("the phone draws nothing for a moment", given_back()); n = len(Plane.frames)
        begin(); draw(700); check("and no second wait when it draws again", mine() and len(Plane.frames) > n + 5, len(Plane.frames) - n); unplug(); advance(2500)
        Plane.kind = 2; Plane.size = (800, 480); p = connect(); song(); p.message(4, 0x8001, pb((1, 1), (2, 0))); p.message(0, 18, pb((1, 1))); begin(); draw(4000)
        check("the live map cannot be had: the still one stands in", not mine() and Dim.shown[-1][2].endswith(".img"), Dim.shown[-1][1:3])
        one_of(black[0], black[1][0]); advance(5000); check("the phone draws nothing any more: the still goes, the cover or nothing is there", not Dim.shown[-1][2].endswith(".img"), Dim.shown[-1][1:3])
        Plane.size = (640, 480); unplug(); advance(2500); return
    if part == 3:
        emit("command(int,int)", 12, 3); p = connect(); song(); begin(); draw(1000); check("it is on the display", mine())
        begin(black[0]); p.data(11, 0, black[1][0]); state["sent"] += 1; advance(500); check("the phone draws no map any more: the car's addresses are back, then our memory is freed", given_back(), Plane.whose())
        check("the navigation's own map is there at once, not wiped", Plane.picture() == b"\x11" * Plane.BYTES)
        begin(); draw(1000); check("and here again", mine() and colours(Plane.frames[-1][1]))
        Plane.regs[0x27D] = 0; draw(300); check("the navigation has hidden the plane: it is on again at once", mine())
        n = len(Plane.frames); Plane.cars[:] = [Plane.free.pop(), Plane.free.pop()]; [uc.mem_write(a - Plane.APART, b"\x11" * Plane.BYTES) for a in Plane.cars]; Plane.regs.update({0x1B6: Plane.cars[0], 0x1B7: Plane.cars[1]})
        draw(500); check("the unit sets its display up anew, with other memory: ours once more", mine() and len(Plane.frames) > n + 5 and "ours once more" in the_log())
        emit("command(int,int)", 12, 0); advance(600); check("switched off: the new addresses are put back", given_back(), (Plane.regs, Plane.cars))
        check("the navigation had nothing to show: no old map of its own comes back", Plane.picture() == bytes(Plane.BYTES))
        emit("command(int,int)", 12, 3); unplug(); advance(2500); p = connect(); begin(); draw(1000); check("and with the next connection", mine())
        other = Plane.free.pop(); Plane.regs.update({0x1B6: other, 0x1B7: other}); draw(500); check("another program takes the display: it is left to that one", Plane.regs[0x1B6] == Plane.regs[0x1B7] == other and not Plane.pieces and "another program has" in the_log())
        Plane.regs.update({0x1B6: Plane.cars[0], 0x1B7: Plane.cars[1]}); unplug(); advance(2500); p = connect(); begin(); draw(1000); check("gone again, and so is the other: it works", mine())
        for i in range(12): Plane.regs.update({0x1B6: Plane.cars[0], 0x1B7: Plane.cars[1]}); draw(150)
        check("taken back all the time: given up", given_back() and "again and again" in the_log()); unplug(); advance(2500); p = connect(); begin(); draw(1000); check("shown once more", mine())
        rec, ctx, info = alloc(80), alloc(80), alloc(8)
        for code in (0xE06D7363, 0x80000001):
            w32(rec, code, 0, 0, 0x12345, 0); w32(ctx, *range(1, 14), 7, SCRATCH, 0x777, 0x888, 0x1F); w32(info, rec, ctx)
            call(Car.crash, info)
        n = len(Plane.frames); draw(300)
        check("non-fatal exceptions do not stop the live map", mine() and len(Plane.frames) > n and "[crash]" not in the_log(), (Plane.whose(), len(Plane.frames) - n))
        w32(rec, 0xC0000005, 0, 0, 0x12345, 0); w32(ctx, *range(1, 14), 7, SCRATCH, 0x777, 0x888, 0x1F); w32(info, rec, ctx)
        call(Car.crash, info); check("the program crashes: the car's addresses are put back by the handler", Plane.whose() == "car" and [Plane.regs[0x1B6], Plane.regs[0x1B7]] == Plane.cars)
        n = len(Plane.frames); draw(600); check("the program lives on: the map does not come back in this run, and all is given back", len(Plane.frames) == n and given_back(), (len(Plane.frames) - n, Plane.regs))
        return
    if part == 4:
        emit("command(int,int)", 12, 3); p = connect(); begin(); draw(1000); check("it is on the display", mine())
        Plane.fails = "write"; unplug(); advance(2500); check("the driver refuses to put the addresses back: our memory is kept for it", mine() and len(Plane.pieces) == 2 and os.path.exists(own) and "cannot be put back" in the_log(), Plane.regs)
        Plane.fails = ""; p = connect(); begin(); draw(1000); check("with the next connection it is done, and it works again", mine() and len(Plane.pieces) == 2 and the_log().count("[plane] ours are") == 2, Plane.pieces)
        Plane.cars[:] = [Plane.free.pop(), Plane.free.pop()]; Plane.regs.update({0x1B6: Plane.cars[0], 0x1B7: Plane.cars[1]}); was = dict(Plane.regs)
        rec, ctx, info = alloc(80), alloc(80), alloc(8); w32(rec, 0xC0000005, 0, 0, 0x12345, 0); w32(ctx, *range(1, 14), 7, SCRATCH, 0x777, 0x888, 0x1F); w32(info, rec, ctx)
        call(Car.crash, info); check("the unit has set its display up anew, then a crash: its new addresses are not touched", Plane.regs == was, Plane.regs)
        return
    if part == 5:
        Plane.kind = 0; emit("command(int,int)", 12, 3); p = connect(); begin(); draw(1000); check("asked which display it has", "?GetCombinedInstrument@APS_SharedMemoryCarConfigGetter@@QAAEXZ" in called and not Plane.frames)
        Plane.kind = 2; check("closed in the middle of that", close()); check("nothing of ours came on the display", Plane.whose() == "car" and not Plane.frames, Plane.regs)
        advance(4000); check("nor after that", Plane.whose() == "car" and not Plane.frames, Plane.regs); check("and it does not count as a crash", not os.path.exists(marker)); return
    if part == 9:
        emit("command(int,int)", 12, 3); p = connect(); begin(); draw(1000); n, a = len(Plane.frames), p.acks[11]
        for i in range(60): p.data(11, 0, frames[state["i"] % len(frames)]); state["i"] += 1; state["sent"] += 1; advance(33)
        check("30 pictures a second: every one is shown, and answered before the next", len(Plane.frames) - n >= 59 and state["sent"] == p.acks[11], (len(Plane.frames) - n, state["sent"], p.acks[11]))
        n = len(Plane.frames)
        for k in range(20):
            for i in range(3): p.data(11, 0, frames[state["i"] % len(frames)]); state["i"] += 1; state["sent"] += 1
            advance(100)
        check("three at once, twenty times: all are answered, and those that are late already are not drawn", state["sent"] == p.acks[11] and 20 <= len(Plane.frames) - n < 60 and colours(Plane.frames[-1][1]), (len(Plane.frames) - n, state["sent"], p.acks[11]))
        wanted = lambda: sum(x[0] == 11 and x[2] == 0x8008 for x in p.got); n, told = len(Plane.frames), wanted()
        p.data(11, 0, b"\0\0\0\1\x41" + b"\x9a" * 300); state["sent"] += 1; advance(300)
        check("a damaged picture: answered, and the phone is asked for a whole one", state["sent"] == p.acks[11] and wanted() > told and mine(), (state["sent"], p.acks[11], wanted() - told))
        state["i"] = 0; draw(500); check("with that the map goes on", len(Plane.frames) > n + 5 and colours(Plane.frames[-1][1]), len(Plane.frames) - n)
        advance(5000); draw(200); check("the log has the figures", " shown, " in the_log() and "passed over" in the_log()); return
    if part == 6:
        emit("command(int,int)", 12, 3); p = connect(); begin(); draw(1000); check("it is on the display", mine())
        check("the app is closed: the car's map is back before the program ends", close() and given_back(), (Plane.regs, Plane.pieces)); return
    emit("command(int,int)", 12, 3)
    for what, change in (("the 8-inch display", dict(kind=1)), ("another driver", dict(version="11.104")), ("another size", dict(size=(800, 480))), ("another plane", dict(number=3)), ("other addresses in the registers", dict(cars=[0x50000000, 0x50260000])),
                         ("no driver", dict(fails="DTD1:")), ("no memory", dict(fails="NGFX_CreatePixmapSurface")), ("a view that is not all there", dict(fails="VirtualQuery")), ("a write that fails", dict(fails="write")), ("a read that fails", dict(fails="read")), ("a full disk", dict(fails="note")))[5 * part - 5:5 * part + (part == 2)]:
        old = {k: getattr(Plane, k) for k in change}; [setattr(Plane, k, v) for k, v in change.items()]
        small = "kind" in change
        if small: advance(4500)                            # the car is asked every 2 s, and believed when it said it twice
        n = len(Plane.frames); before = dict(Plane.regs); p = connect(); song(); p.message(4, 0x8001, pb((1, 1), (2, 0))); p.message(0, 18, pb((1, 1))); begin(); draw(4000)
        check("%s: %s, and nothing is changed" % (what, "no map at all, as it shows no picture" if small else "the small still map instead"), len(Plane.frames) == n and Dim.shown[-1][2].endswith(".img") != small and (11 in p.services) != small and Plane.regs == before and not os.path.exists(marker), (len(Plane.frames) - n, Dim.shown[-1][1:3], Plane.regs))
        check("and no memory is kept", not Plane.pieces and not os.path.exists(own), Plane.pieces)
        [setattr(Plane, k, v) for k, v in old.items()]; unplug(); advance(2500)
        if small: advance(2500); emit("command(int,int)", 12, 3)
    if part == 1: return
    Plane.kind = 0; n = len(Plane.frames); p = connect(); begin(); draw(2000); check("not known which display it has: asked again for 3 s, without the mark of a start on the disk", len(Plane.frames) == n and not os.path.exists(os.path.join(DATA, "plane.try"))); draw(2500); check("and with the next connection it works again, also if the unit does not say which display it has", mine() and colours(Plane.frames[-1][1])); unplug(); advance(2500)
    check("the cable is pulled: given back", Plane.whose() == "car" and Plane.regs[0x1B6] == Plane.cars[0], Plane.regs)


def story_22():
    """the live map"""
    live_map(0)


def story_23():
    """the live map: another display, another plane, other addresses, another driver"""
    live_map(1)


def story_24():
    """the live map: the driver or the memory refuses, and it works again after that"""
    live_map(2)


def story_25():
    """the live map: the phone draws none any more, others want the display too, switched off, a crash"""
    live_map(3)


def story_26():
    """a phone that does not bear a new layout"""
    start(); place(4); advance(2500); laid = lambda p: len([1 for c, _, k, m in p.got if (c, k) == (1, 0x8009)])
    for k in range(3):
        p = new_phone(); plug(p); assert session(p); p.message(1, 0x8001, pb((1, 1), (2, 0))); advance(300); n = laid(p); place(3); advance(700)
        check("phone %d: %s" % (k + 1, "asked" if k < 2 else "not asked any more, and shown all the same"), laid(p) == n + (k < 2) and drawn.get("at") == (8, 1024 - 499 - 397, 748, 397), laid(p)); unplug(); advance(2500); place(4); advance(500)
    check("the log says so", "it is not sent one again" in the_log())


def story_27():
    """small_layout = 0: the phone hears nothing of the small view"""
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w").write("small_layout = 0\r\n"); start(); place(4); advance(2500)
    p = new_phone(); plug(p); assert session(p); p.message(1, 0x8001, pb((1, 1), (2, 0))); advance(300); place(3); advance(700)
    check("not asked, and shown over the whole width", not [1 for c, _, k, m in p.got if (c, k) == (1, 0x8009)] and drawn.get("at") == (8, 1024 - 499 - 397, 748, 397), drawn.get("at"))
def with_map(p):
    """on from session(): the phone starts its second video as well"""
    p.message(11, 0x8001, pb((1, 7), (2, 0))); p.message(11, 1, MAP_SET); map_part(p, 0, True)


MAP_SET = b"\0\0\0\1\x67map\0\0\0\1\x68map"
def map_part(p, i, whole=False, n=2000): d = b"\0\0\0\1" + (b"\x65" if whole else b"\x41") + bytes([i & 255]) * n; p.data(11, i * 33333, d); return d
def map_foci(p): return [m[0][1] for c, _, k, m in p.got if (c, k) == (11, 0x8008)]
def want_map(v=3): d = os.path.join(UNIT, "UH7", "AAProdigy"); os.makedirs(d, exist_ok=True); open(os.path.join(d, "settings.txt"), "w", newline="").write("driver_display_map = %d\r\n" % v)


def display_driver(name): d = os.path.join(UNIT, "Windows"); os.makedirs(d, exist_ok=True); open(os.path.join(d, name), "w").close()


def story_32():
    """a new 3.2, or a 3.1 even if it had no OpenMAX: the maps on the driver display are on, and the phone is offered them"""
    display_driver("DDI_RGX.dll"); start(); place(4); advance(2500)
    check("on, and it does not count as a 3.0", (props["map"], props["display"], props["oldUnit"]) == (3, 2, 0), (props["map"], props["display"], props["oldUnit"]))
    p = new_phone(); plug(p); check("a phone is offered them", session(p) and 11 in p.services, p.stage)
    emit("command(int,int)", 12, 0); advance(300); check("switched off: kept", props["map"] == 0 and "driver_display_map = 0" in open(os.path.join(DATA, "settings.txt")).read())


def story_41():
    """over Wi-Fi: the music as AAC, in gusts; then AAC that is none"""
    start(); place(4); advance(5000); Air.gateway = "192.168.43.1"; Air.server = True
    check("a session without a cable", until(lambda: Air.open, 12000) and session(Air.phone), the_log()[-1500:]); p = Air.phone
    check("the music is offered as AAC, speech as samples", [one(p.services[c][1], 1) for c in (4, 5, 6)] == [4, 1, 1] and p.last(4, 0x8003)[1] == (2, 16), p.last(4, 0x8003))
    b = open(os.path.join(HERE, "tests", "music.aac"), "rb").read(); frames, i = [], 0
    while i < len(b): n = (b[i + 3] & 3) << 11 | b[i + 4] << 3 | b[i + 5] >> 5; frames.append(b[i:i + n]); i += n
    p.message(0, 18, pb((1, 1))); advance(500); p.message(4, 0x8001, pb((1, 6), (2, 4))); t0, sent = now, 0
    while sent < 420:                                     # nine seconds, held up for up to 450 ms again and again
        while sent < 420 and sent * 21.33 < now - t0 + 100: p.data(4, sent * 21333, frames[sent % len(frames)]); sent += 1
        advance(rnd.choice((20, 40, 60, 450)))
    advance(1500); s = struct.unpack("<%dh" % (len(Car.played[5]) // 2), Car.played[5]); left = s[::2]; first = next(i for i, v in enumerate(left) if v); last = max(i for i, v in enumerate(left) if v)
    hole = longest = 0
    for v in left[first:last]: hole = 0 if v else hole + 1; longest = max(longest, hole)
    check("%.2f s of music are heard, without a hole (the longest silence: %d samples)" % ((last - first) / 48000, longest), 8.8 < (last - first) / 48000 < 9.1 and longest < 240 and max(left) > 5000, (longest, max(left)))
    p.message(4, 0x8002); advance(300); t = the_log(); check("the log tells of it", "sends its music as AAC" in t and "made into 8 s of music" in t and "0 of 420 frames broken" in t, t[-1500:])
    p.message(4, 0x8001, pb((1, 7), (2, 4))); [(p.data(4, k, rnd.randbytes(3000)), advance(20)) for k in range(30)]
    ok = until(lambda: Air.phone is not p and Air.open, 20000); check("what cannot be read: the phone is asked anew, for plain samples", ok and session(Air.phone) and one(Air.phone.services[4][1], 1) == 1, the_log()[-1500:]); p = Air.phone
    check("and so it stays", "wifi_aac = 0" in open(os.path.join(DATA, "settings.txt")).read())
    n = len(Car.played[5]); p.message(0, 18, pb((1, 1))); advance(500); p.message(4, 0x8001, pb((1, 8), (2, 0))); [(p.data(4, k, struct.pack("<h", 7000) * 3840), advance(40)) for k in range(50)]; advance(1200)
    s = struct.unpack("<%dh" % ((len(Car.played[5]) - n) // 2), Car.played[5][n:]); loud = sum(v == 7000 for v in s) / 96000; check("which are heard: %.2f of 2.00 s" % loud, 1.95 < loud < 2.05)


def story_42():
    """over Wi-Fi: phones that do not get along with AAC; on the cable it is never offered"""
    start(); place(4); advance(5000); Air.gateway = "192.168.43.1"; Air.server = True; kind = lambda p: one(p.services[4][1], 1)
    ok = until(lambda: Air.open and Air.phone.services, 15000); p = Air.phone; check("offered", ok and kind(p) == 4); Air.open = False      # it breaks off right after it has heard of it
    ok = until(lambda: Air.phone is not p and Air.open and Air.phone.services, 15000); p = Air.phone; check("a phone that breaks off over it is not offered it again", ok and kind(p) == 1 and session(p))
    check("but the setting stays", "wifi_aac = 0" not in (open(os.path.join(DATA, "settings.txt")).read() if os.path.exists(os.path.join(DATA, "settings.txt")) else ""))
    Air.open = Air.server = False; advance(4000); q = new_phone(); plug(q); check("on the cable: samples", until(lambda: Usb.connected) and session(q) and kind(q) == 1 and q.last(4, 0x8003)[1] == (2, 4), q.last(4, 0x8003)); unplug()


def story_43():
    """over Wi-Fi: a phone that never sets up its music"""
    start(); place(4); advance(5000); Air.gateway = "192.168.43.1"; Air.server = True
    ok = until(lambda: Air.open and Air.phone, 15000); p = Air.phone; p.skips = 4; check("a session", ok and session(p)); advance(5000); check("it is waited for", Air.phone is p)
    ok = until(lambda: Air.phone is not p and Air.open, 20000); p = Air.phone; check("after ten seconds the phone is asked anew, for samples", ok and session(p) and one(p.services[4][1], 1) == 1, the_log()[-1500:])
    p.skips = 4; advance(15000); check("only once", Air.phone is p and Air.open)


def story_44():
    """two fingers; a stick that brings one setting; an iPhone beside the phone; the upright picture from the page"""
    f = lambda *a: emit("finger(int,int,int,int)", *a); text = lambda: open(os.path.join(DATA, "settings.txt")).read()
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("size = 125\r\nnight = 2\r\n")
    start(); place(4); advance(2500); Usb.ident = (0x05AC, 0x12A8, "APPLE"); Usb.phone = None; Usb.there = True; advance(1500)
    check("an iPhone alone is named", props["head"] == "This is an iPhone", props["head"]); Usb.there = False; advance(3500)
    Usb.beside = (0x05AC, 0x12A8, "APPLE"); Usb.place = 5; advance(1500); check("in the other socket too", props["head"] == "This is an iPhone", props["head"])
    p = new_phone(); plug(p); check("beside it an Android phone is found", until(lambda: Usb.connected, 15000) and session(p), (props["head"], the_log()[-1500:]))
    f(0, 1, 2000, 5000); f(0, 2, 8000, 5000); p.touches.clear(); advance(100); p.touches.clear()
    f(2, 1, 3000, 4000); f(2, 2, 7000, 6000); f(3, 0, 0, 0); advance(100); at = p.touches[:]
    check("both fingers have moved: both are told, each by its own number", [t[:2] for t in at] == [(2, 0), (2, 1)] and at[0][2] == at[1][2] and at[0][2][0][0] < at[0][2][1][0], at); p.touches.clear()
    f(2, 1, 3000, 4000); f(2, 2, 7000, 6100); f(3, 0, 0, 0); advance(100); check("one has: one is told", [t[:2] for t in p.touches] == [(2, 1)], p.touches); p.touches.clear()
    f(2, 1, 3000, 4000); f(2, 2, 7000, 6100); f(3, 0, 0, 0); advance(100); check("none has: nothing", not p.touches, p.touches); f(1, 1, 3000, 4000); f(1, 2, 7000, 6100); advance(100)
    d = os.path.join(UNIT, "UH7", "AAProdigy"); os.makedirs(d); open(os.path.join(d, "settings.txt"), "w", newline="").write("fps = 60\r\ntake_over = 2\r\n"); advance(7000); t = text()
    check("a stick with one setting leaves the others as they are", all(x in t for x in ("fps = 60", "take_over = 2", "size = 125", "night = 2")), t); shutil.rmtree(os.path.join(UNIT, "UH7"))
    check("the turn card's transparency is 20 % as it comes", "card_transparency = 20" in t and props["transparency"] == 20, props.get("transparency"))
    emit("command(int,int)", 16, 0); advance(300); a = text(); emit("command(int,int)", 16, 101); emit("command(int,int)", 16, 65); advance(300); check("and is kept as it is set", "card_transparency = 0" in a and "card_transparency = 65" in text() and props["transparency"] == 65, props["transparency"])
    emit("command(int,int)", 3, 1280); advance(300); t = text(); check("an upright picture, from the page", "portrait = 1" in t and "resolution = 720" in t and props["resolution"] == 1280, (t, props["resolution"]))
    unplug(); advance(2500); p = new_phone(); plug(p); check("the next session has it", session(p) and dict(unpb(one(p.services[1][1], 4)))[1] == 6, p.stage)
    emit("command(int,int)", 3, 1080); advance(300); t = text(); check("and back", "portrait = 0" in t and "resolution = 1080" in t and props["resolution"] == 1080, t)


def story_116():
    """a new 3.0: they are off until asked for, by its display driver"""
    display_driver("DDI_SGX.dll"); make_30(); start(); place(4); advance(1000)
    check("off, and the page knows to warn", (props["map"], props["display"], props["oldUnit"]) == (0, 2, 1), (props["map"], props["display"], props["oldUnit"]))
    p = new_phone(); plug(p); check("a phone hears nothing of them", session(p) and 11 not in p.services, p.stage)
    emit("command(int,int)", 12, 3); advance(300); check("asked for: kept", props["map"] == 3 and "driver_display_map = 3" in open(os.path.join(DATA, "settings.txt")).read())


def story_105():
    """an IHU 3.0 whose user has not asked for the map: the phone is told nothing of it, and the turn is shown as text"""
    make_30(); start(); place(4); advance(1000); p = new_phone(); plug(p); check("up", session(p))
    check("no second display, and the version as before", 11 not in p.services and p.asked == 1 and p.displays.keys() == {0} and (props["map"], props["oldUnit"]) == (0, 1), (p.services.keys(), p.asked, props["map"]))
    p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); p.message(9, 0x8005, pb((1, 350))); advance(1500)
    check("the next turn is shown", Dim.shown and Dim.shown[-1][1][0] == "Left, 350 m", Dim.shown[-1:])


def story_106():
    """the driver display's map on an IHU 3.0, beside the main picture"""
    want_map(); s = make_30(); start(); place(4); advance(4000); p = new_phone(); plug(p); check("up", session(p)); with_map(p); advance(300)
    check("the phone is told of the second display", p.displays == {0: [0, 1, [2]], 1: [1, 11, [12]]} and p.asked == 43, (p.displays, p.asked))
    v = dict(unpb(one(p.services[11][1], 4))); check("of which the middle 640x480 is seen", (v[1], v[3], v[4]) == (1, 160, 0) and Map.drawn == [[80, 0, 640, 480]], (v, Map.drawn))
    check("the decoder gets settings and picture as one", Map.got == [MAP_SET + b"\0\0\0\1\x65" + b"\0" * 2000], [len(x) for x in Map.got])
    check("both are confirmed, each by itself", p.acks[1] == 2 and p.acks[11] == 2 and p.last(11, 0x8004)[0] == (1, 7) and p.last(1, 0x8004)[0] == (1, 1), p.acks)

    def both(k, step=33, whole=0):
        sent = []
        for i in range(k): video(p, i); sent.append(map_part(p, i, whole and i % whole == 0)); advance(step)
        return sent
    a, b = dict(p.acks), len(Map.got); sent = both(60); advance(200)
    check("two seconds of both", s.given == 60 and Map.got[b:] == sent and len(Map.drawn) == 61 and p.acks[1] == a[1] + 60 and p.acks[11] == a[11] + 60, (s.given, len(Map.drawn), p.acks, a))
    # it does not keep up
    Map.takes, a, g, n, f = 150, dict(p.acks), s.given, len(Map.got), len(map_foci(p)); both(60); advance(2500)
    check("a slow one loses parts, the main picture none", s.given == g + 60 and p.acks[1] == a[1] + 60 and 5 < len(Map.got) - n < 40, (s.given - g, len(Map.got) - n))
    check("the lost ones are confirmed too, and a whole picture is asked for, not over and over", p.acks[11] == a[11] + 60 and map_foci(p)[f:f + 2] == [2, 1] and len(map_foci(p)) - f <= 8, (p.acks[11] - a[11], map_foci(p)[f:]))
    Map.takes, n = 5, len(Map.got); map_part(p, 1); advance(100); check("nothing is decoded before that has come", len(Map.got) == n)
    d = map_part(p, 2, True); e = map_part(p, 3); advance(100); check("then it goes on, with the settings in front", Map.got[n:] == [MAP_SET + d, e], [x[:20] for x in Map.got[n:]])
    # broken
    advance(2000); Map.answers, n, f = [-1], len(Map.got), len(map_foci(p)); [(map_part(p, i), advance(33)) for i in range(5)]
    check("a decoder that has lost its way gets nothing more", len(Map.got) == n + 1 and map_foci(p)[f:] == [2, 1], (len(Map.got) - n, map_foci(p)[f:]))
    p.message(11, 0x8002); p.message(11, 0x8001, pb((1, 8), (2, 0))); p.message(11, 1, MAP_SET); map_part(p, 0, True); advance(300)
    check("until the phone has started anew; the display stays ours meanwhile", len(Map.got) == n + 2 and Map.out and not Map.log and p.last(11, 0x8004)[0] == (1, 8), (len(Map.got) - n, Map.log))
    # it hangs
    Map.takes, g, a = 8000, s.given, dict(p.acks); both(120); check("one that hangs does not hold up the main picture", s.given == g + 120 and p.acks[1] == a[1] + 120 and props["stage"] == 6, (s.given - g, p.acks[1] - a[1]))
    Map.takes = 5; advance(9000); d = map_part(p, 1, True); advance(200); check("and it comes back", Map.got[-1] == MAP_SET + d)
    p.message(11, 0x8002); advance(700); held = Map.out; advance(700); check("the phone stops the map: the display is the car's again", held and not Map.out and not Map.dec and Map.log == ["out closed", "dec closed"] and props["projecting"] == 1, (held, Map.log))
    with_map(p); advance(300); check("it starts again", Map.out == 1 and Map.dec == 1)
    # the setting
    f = len(map_foci(p)); emit("command(int,int)", 12, 0); advance(300); check("switched off in the settings: gone at once, and the phone knows", not Map.out and map_foci(p)[f:] == [2], map_foci(p)[f:])
    n, a = len(Map.got), p.acks[11]; map_part(p, 1, True); advance(200); check("what still comes is only confirmed", len(Map.got) == n and p.acks[11] == a + 1)
    emit("command(int,int)", 12, 3); unplug(); advance(3000); p = new_phone(); plug(p); check("the next session", session(p)); with_map(p); advance(300); check("has it again", Map.out == 1 and p.acks[11] == 2, p.acks)
    unplug(); advance(1000); check("the cable is pulled out: the display is the car's", not Map.out and not Map.dec)
    check("the log says how it went", "asked for a whole picture" in the_log() and "[cluster] closed" in the_log())


def story_107():
    """the map cannot be shown: this session goes on without it, the next tries again"""
    want_map(); s = make_30(); start(); place(4); advance(4000)
    for what, why in (("no decoder", "cannot be opened"), ("no surface", "cannot be drawn"), ("nothing comes out", "nothing comes out"), ("nonsense", "does not get on"), ("", "")):
        Map.can_open, Map.can_draw = what != "no decoder", what != "no surface"
        Map.answers = [0] * 200 if what == "nothing comes out" else [-1] * 200 if what == "nonsense" else []
        g, p = s.given, new_phone(); plug(p); ok = session(p); with_map(p)
        for i in range(120): video(p, i); map_part(p, i, i % 3 == 0); advance(33)
        advance(300); n = len(Map.got); over = why and why in the_log()
        check("%s: the main picture has not noticed" % (what or "all is well"), ok and s.given - g == 120 and p.acks[1] == 122 and props["stage"] == 6 and not props.get("videoBad"), (ok, s.given - g, p.acks))
        if what: check("said, given back, and the phone need not send it", over and not Map.out and not Map.dec and map_foci(p)[-1] == 2 and p.acks[11] == 122, (over, Map.out, Map.dec, map_foci(p), p.acks))
        else: check("the map is there", Map.out and len(Map.drawn) > 100 and map_foci(p) == [1], (len(Map.drawn), map_foci(p)))
        unplug(); advance(3000)
    check("nothing is left open", not (Map.out or Map.dec or s.vdp or s.cpm or s.mapped))


def story_113():
    """the next turn on the map is ours to show; a phone that does not want the version for it gets the old one, and shows it itself. The song below the map, on a unit that has no other place for it"""
    want_map(); s = make_30(); missing.add("?RequestSetNowPlayingInfo@QVICIFBuiltInDIM@@QBA_NUQVICIF_Common_String@@0000@Z"); start(); place(4); advance(4000)
    def left_out(p): return [m for m in unpb(dict(unpb(one(p.services[11][1], 4)))[11]) if m[0] == 5]
    p = new_phone(); plug(p); check("up", session(p)); with_map(p); check("the phone leaves the turn out", p.asked == 43 and left_out(p) == [(5, 5)], (p.asked, left_out(p)))
    p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "\u00d6stergatan"), (2, 1), (3, 4))); p.message(9, 0x8005, pb((1, 350)))
    for i in range(10): map_part(p, i); advance(33)
    advance(2500); check("we show it", "shown by us" in the_log() and Map.out, (Map.out, [l for l in the_log().splitlines() if "cluster" in l or "turn" in l][-8:]))
    unplug(); advance(3000); p = new_phone(); plug(p); check("the next session is the same", session(p) and p.asked == 43)
    emit("command(int,int)", 26, 1); unplug(); advance(3000); p = new_phone(); plug(p); check("with music on the map", session(p)); with_map(p)
    b = io.BytesIO(); Image.new("RGB", (256, 256), (10, 200, 30)).save(b, "PNG"); p.message(10, 0x8003, pb((1, "Secret"), (2, "Band"), (4, b.getvalue()))); advance(1000); map_part(p, 1); advance(600)
    check("its cover is made ready for it", "[dim] a cover of" in the_log() and "for the map" in the_log() and "Secret" not in the_log(), [l for l in the_log().splitlines() if "dim" in l][-4:])
    check("and the song is below the map", "the song is below the map" in the_log())
    check("no file is written for a display that cannot be reached, and the page is told of none", not [f for f in os.listdir(DATA) if f.startswith("cover")] and not props.get("cover"), (os.listdir(DATA), props.get("cover")))
    unplug(); advance(3000)


def story_114():
    """a phone that refuses version 4.3"""
    want_map(); s = make_30(); start(); place(4); advance(4000); p = new_phone(); p.oldest = 1; plug(p)
    check("it refuses", until(lambda: p.stage == "refused") and p.asked == 43); advance(1000); unplug(); advance(3000)
    p = new_phone(); p.oldest = 1; plug(p); check("the next try is with 1.6, and it works", session(p) and p.asked == 6, (p.stage, p.asked))


def story_28():
    """a size in dpi, and the phone connected anew from the question after it"""
    start(); place(4); advance(2500); check("normal is 134 dpi at 720p", (props["dpiNormal"], props["dpi"]) == (134, 0), props.get("dpiNormal"))
    p = new_phone(); plug(p); assert session(p); dpi = lambda p: dict(unpb(one(p.services[1][1], 4)))[5]; check("the phone is told it", dpi(p) == 134, dpi(p))
    emit("command(int,int)", 13, 1); emit("command(int,int)", 15, 173); advance(600)
    check("kept, and the page knows", "dpi = 173" in open(os.path.join(DATA, "settings.txt")).read() and props["dpi"] == 173 and Usb.phone is p)
    emit("command(int,int)", 1, 0); emit("command(int,int)", 13, 0); ok = until(lambda: Usb.phone is not p and Usb.connected, 20000); check("connected anew, out of a running session", ok and session(Usb.phone)); q = Usb.phone
    check("with the new size, and the picture is there without another tap", dpi(q) == 173 and props["pages"] == 0 and until(lambda: props["projecting"] == 1, 5000), dpi(q))
    emit("command(int,int)", 3, 1080); advance(300); check("normal follows the picture", props["dpiNormal"] == 201, props["dpiNormal"])
    emit("command(int,int)", 15, 9000); emit("command(int,int)", 5, 125); advance(300); t = open(os.path.join(DATA, "settings.txt")).read(); check("a size from the list ends it", "dpi = 0" in t and "size = 125" in t and props["dpi"] == 0, t)


def story_29():
    """a phone in the socket that the car has not meant for Android Auto, and another way beside it, as in the car on 26 December"""
    Usb.stock = True; Usb.place = 5; start(); place(4); advance(2500); Usb.beside = (0x22D9, 0x2764, "CABLE1"); advance(16500)
    check("no answer: the screen names the socket", "another USB socket" in props["detail"], props.get("detail")); check("and the log", "has not even asked it" in the_log() and "socket 03&01" in the_log())
    ok = until(lambda: props["head"].startswith("The phone does not switch"), 90000); check("at last it says so", ok and "another USB socket" in props["detail"], props["detail"])
    p = new_phone(); plug(p); t = now; ok = until(lambda: Usb.connected, 30000); check("another one beside it is taken, after %.0f s" % ((now - t) / 1000), ok and now - t < 9000 and session(p))
    unplug(); advance(4000); check("and when that has gone, the first is looked at again", "another USB socket" in props["detail"] or "moment" in props["detail"] or "Asking" in props["detail"], props["detail"])
    until(lambda: props["head"].startswith("The phone does not switch"), 90000); p = new_phone(); Usb.beside = None; advance(900); Usb.place = 1; plug(p, "CABLE1", 0x22D9); Usb.ident = (0x22D9, 0x2764, "CABLE1")
    t = now; ok = until(lambda: Usb.connected, 30000); check("the same phone moved to the right socket within a second or two: %.0f s" % ((now - t) / 1000), ok and session(p), props["detail"])
    unplug(); advance(4000); n = Usb.resets; Usb.beside = (0x22D9, 0x2764, "CABLE2"); p = new_phone(); Usb.place = 5; plug(p, "NEW1"); ok = until(lambda: Usb.connected, 60000); check("both at once, the mute one first: the other after one try", ok and Usb.resets - n == 2 and session(p), Usb.resets - n)
    check("no serial number in the log", "CABLE" not in the_log() and "NEW1" not in the_log())


def story_30():
    """the lanes, below the sign on the driver display"""
    last = lambda: Dim.shown[-1][1:3] if Dim.shown else None
    lane = lambda *d: (3, pb(*((1, pb((1, s), (2, on))) for s, on in d)))
    ahead = lambda kind, *l: p.message(9, 0x8006, pb((1, pb((1, pb((1, kind))), (2, pb((1, "Main Street"))), *l))))
    near = lambda c, d: all(abs(a - b) < 14 for a, b in zip(c, d))
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("protocol = 7\r\n")
    start(); place(4); advance(2500); p = new_phone(); plug(p); check("a phone is connected", session(p), p.stage)
    p.message(9, 0x8003, pb((1, 1))); ahead(7); advance(1500); check("without lanes: the sign alone", last()[0][1] == "Main Street" and last()[1].endswith("turn2.png"), last())
    ahead(7, lane((4, 1)), lane((4, 1), (1, 0)), lane((1, 0)), lane((5, 0))); advance(1500); check("with lanes: a picture of its own", last()[1].endswith(".bmp") and 8 <= len(Dim.shown[-1][3]) < 153600, last()); first = last()[1]
    im = Image.open(io.BytesIO(Dim.shown[-1][3])).convert("RGB"); blue = (80, 80, 248); out = os.environ.get("PICTURE")
    if out: im.save(out)
    check("the sign above it", im.size == (200, 200) and near(im.getpixel((0, 0)), blue) and near(im.getpixel((199, 199)), blue) and sum(min(im.getpixel((x, y))) > 200 for x in range(200) for y in range(124)) > 500, im.size)
    white = lambda a: sum(near(im.getpixel((x, y)), (255, 255, 255)) for x in range(a * 50, a * 50 + 50) for y in range(130, 200)); faint = lambda a: sum(near(im.getpixel((x, y)), (150, 150, 250)) for x in range(a * 50, a * 50 + 50) for y in range(130, 200))
    check("two lanes to take in white, two that are not, and the other arrow of the second", white(0) > 100 and white(1) > 100 and not white(2) and not white(3) and faint(0) < 20 and min(faint(1), faint(2), faint(3)) > 50, [(white(i), faint(i)) for i in range(4)])
    n = len(Dim.asked); ahead(7, lane((4, 1)), lane((4, 1), (1, 0)), lane((1, 0)), lane((5, 0))); advance(1500); check("the same again is not sent again", len(Dim.asked) == n)
    ahead(8, *[lane((9 - i % 9, i % 2)) for i in range(12)]); advance(1500); check("twelve lanes, under another name", last()[1].endswith(".bmp") and last()[1] != first, last())
    ahead(7, lane((4, 1))); advance(400); told = last()[1]; bytes_of = lambda: open(real(told), "rb").read(); was = bytes_of()
    ahead(7, lane((5, 1))); advance(220); ahead(7, lane((1, 1))); advance(220); check("two quick changes do not touch the picture the car was given last", last()[1] == told and bytes_of() == was, last())
    ahead(8); advance(1500); check("past them: the sign alone", last()[1].endswith("turn3.png"), last())
    ahead(8, lane((5, 1))); advance(1500); p.message(9, 0x8003, pb((1, 2))); advance(1500); p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); advance(1500)
    check("the next way does not begin with old lanes", last()[1].endswith("turn2.png"), last())
    ahead(0, lane((4, 1)), lane((1, 0))); advance(1500); im = Image.open(io.BytesIO(Dim.shown[-1][3])).convert("RGB")
    check("a turn that has no name, with lanes: they are shown without a sign", near(im.getpixel((0, 0)), blue) and not any(min(im.getpixel((x, y))) > 200 for x in range(200) for y in range(124)) and any(min(im.getpixel((x, y))) > 200 for x in range(200) for y in range(130, 200)), last())


def story_31():
    """as in the car on 26 December: the live map chosen again after a crash, and a phone that is silent in the middle of it all"""
    marker = os.path.join(DATA, "plane.try"); os.makedirs(DATA, exist_ok=True); open(marker, "w").write("1"); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("driver_display = 1\r\ndriver_display_map = 3\r\n")
    start(); place(4); advance(2500); check("the live map is left alone after a crash, and the page can say so", "left alone until" in the_log() and os.path.exists(marker) and (props["mapHeld"], props["oldUnit"]) == (1, 0))
    emit("command(int,int)", 12, 3); advance(300); check("chosen again: also for the next start, with the turns", not os.path.exists(marker) and (props["mapHeld"], props["map"], props["display"]) == (0, 3, 2), props)
    p = new_phone(); plug(p); check("a phone is connected", session(p), p.stage)
    for i in range(30): video(p, i); advance(33)
    n = Usb.accessory_resets; Usb.size = 1 << 20; ok = until(lambda: "is heard again" in the_log(), 8000)      # another program wants the driver to wait for more
    check("silenced by another program: the driver is told anew how to read, and it goes on without a new connection", ok and Usb.size == 1 and Usb.accessory_resets == n and props["stage"] == 6 and Usb.phone is p, the_log()[-600:])
    for how in ("hangs", "fails", "hangs"):
        if how == "hangs": p.silent = True; p.out = b""      # nothing comes; what is sent is taken, and never answered
        else: Usb.deaf = True
        n = Usb.accessory_resets; t = now; advance(3000); check("%s, silent for 3 s: waited for" % how, Usb.accessory_resets == n and props["stage"] == 6, props["stage"])
        ok = until(lambda: Usb.accessory_resets > n, 15000); gone = (now - t) / 1000; Usb.deaf = False
        ok = ok and until(lambda: Usb.connected and Usb.phone is not p, 15000); p = Usb.phone
        check("then connected anew by itself, after %.1f s" % gone, ok and gone < 10 and session(p), (gone, props["head"])); advance(62000)
    t = the_log(); check("each time the log tells what was going on", t.count("[box] the last ") == 3 and t.count("[aa] at the end: the last word") == 3 and t.count("[link] nothing from the phone for 25") >= 3 and "< control ping answer" in t and "[link] last 50" in t, [l for l in t.split("\n") if "[box]" in l or "at the end" in l][:4])


def left_behind(regs, fails=""):
    """the last run ended with the live map on the display; its memory stays taken. Since then the map has been switched off"""
    os.makedirs(DATA, exist_ok=True); own = os.path.join(DATA, "plane.own"); a, b = Plane.free.pop(0), Plane.free.pop(0); Plane.pieces.update({1: a, 2: b}); Plane.map(); Plane.front = 1
    open(own, "wb").write(struct.pack("<2I", a, b)); Plane.regs.update({0x1B6: regs(a, b), 0x1B7: regs(a, b)} if regs else {}); Plane.fails = fails
    start(); place(4); advance(2500); return os.path.exists(own)


def story_33():
    """the live map was on the driver display when the last run ended: the next start puts the car's own back"""
    note = left_behind(lambda a, b: b); check("the car's addresses are back, and the note is gone", Plane.whose() == "car" and [Plane.regs[0x1B6], Plane.regs[0x1B7]] == Plane.cars and not note and "put back: done" in the_log(), Plane.regs)


def story_34():
    """the same, but the driver refuses: the note stays for the next start"""
    note = left_behind(lambda a, b: a, "write"); check("said, and the note stays", note and "put back: refused" in the_log())


def story_35():
    """the same, but the unit has been restarted since, or another program has the display: nothing is written"""
    note = left_behind(None); check("nothing to do", Plane.whose() == "car" and not note and "already" in the_log(), Plane.regs)


def close():
    """the event loop ends, and with it the program: true when its first thread has come to its end"""
    timers.clear(); gui.wake, gui.on, gui.then = now, None, lambda: 0; threads.append(gui)
    return until(lambda: gui not in threads, 9000)


def story_36():
    """the live map was on the driver display when the last run ended, and putting it right has ended the program twice: not a third time"""
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "plane.fix"), "wb").write(b"\2")
    note = left_behind(lambda a, b: a); check("left alone, and said", not note and not os.path.exists(os.path.join(DATA, "plane.fix")) and "NPrimary" not in str(Plane.calls) and "left alone" in the_log(), Plane.calls)


def story_37():
    """the live map: the addresses cannot be put back at first; a crash after the unit has set its display up anew"""
    live_map(4)


def story_38():
    """the live map: the app is closed while it asks which display there is"""
    live_map(5)


def story_39():
    """the live map: the app is closed while the map is on the display"""
    live_map(6)


def story_145():
    """turn by turn and roundabouts are the navigation app's own as it comes: on a new unit, and once on one that has its settings from before"""
    start(new=True); place(4); advance(2500)
    check("a new unit: the app's card, the app's picture of a roundabout, the live map standard", (props["turnCard"], props["turnPictures"], props["mapArea"]) == (1, 1, 0), (props["turnCard"], props["turnPictures"], props["mapArea"]))
    check("and the picture upright, 720x1280", props["resolution"] == 1280 and "the picture is upright from now on" in the_log(), props["resolution"])
    p = new_phone(); plug(p); check("up", session(p)); asked = dict(p.services[9][1])
    check("the phone is asked for 1.6, where it draws its own card, and for pictures of the turns", p.asked == 6 and asked[2] == 1, (p.asked, asked)); unplug(); advance(2500)


def story_146():
    """a unit with settings from before 3.4.11: they are set once, said in the log and saved; after that they are the user's"""
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("map_card = 0\r\nturn_pictures = 0\r\nlive_map_area = 2\r\nvoice_volume = 120\r\nresolution = 1080\r\n")
    start(new=True); place(4); advance(2500); t = open(os.path.join(DATA, "settings.txt")).read()
    check("set once", (props["turnCard"], props["turnPictures"], props["mapArea"]) == (1, 1, 0) and "the navigation app's own from now on" in the_log(), (props["turnCard"], props["turnPictures"], props["mapArea"]))
    check("saved, with the mark that it is done, and nothing else touched", all(x in t for x in ("map_card = 1", "turn_pictures = 1", "live_map_area = 0", "defaults = 2", "voice_volume = 120")), t)
    check("a resolution the user chose is not made upright", "resolution = 1080" in t and "portrait = 0" in t and props["resolution"] == 1080 and "upright from now on" not in the_log(), props["resolution"])
    emit("command(int,int)", 25, 0); advance(1700); t = open(os.path.join(DATA, "settings.txt")).read(); check("ours again, if the user wants it: kept with the mark", "map_card = 0" in t and "defaults = 2" in t, t)


def story_144():
    """a roundabout with the navigation app's own picture: Waze gives a number that is not the exit, and draws its picture right"""
    last = lambda: Dim.shown[-1][1:3] if Dim.shown else None
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("turn_pictures = 1\r\ndriver_display = 2\r\n")
    b = io.BytesIO(); im = Image.new("RGBA", (256, 256), (0, 0, 0, 0)); im.paste((255, 255, 255, 255), (100, 20, 156, 236)); im.save(b, "PNG"); own = b.getvalue()
    start(); place(4); advance(2500); p = new_phone(); plug(p); check("a phone is connected", session(p), p.stage); advance(1500)
    asked = dict(p.services[9][1])
    check("the phone is asked for pictures of the turns, 256 points wide and high", asked[2] == 1 and dict(unpb(asked[3]))[1] == 256 and dict(unpb(asked[3]))[2] == 256 and props["turnPictures"] == 1, asked)
    p.message(4, 0x8001, pb((1, 1), (2, 0))); p.message(0, 18, pb((1, 1))); p.message(10, 0x8003, pb((1, "One"), (2, "Band"))); p.message(9, 0x8003, pb((1, 1))); advance(1500)
    step = lambda kind, *more, pic=None: p.message(9, 0x8006, pb((1, pb((1, pb((1, kind), *more)), (2, pb((1, "Ring Road"))), *([(5, pic)] if pic else [])))))
    step(32, (2, 5), pic=own); advance(2500)
    check("a roundabout that comes with the app's picture: the driver display is given that file as it is", Dim.shown and Dim.shown[-1][3] == own and last()[0][0].startswith("Roundabout") and "exit" not in last()[0][0], (last(), len(Dim.shown[-1][3]) if Dim.shown else None))
    check("the picture is in the log, to be looked at", "the navigation app's own picture of the turn: %d bytes" % len(own) in the_log() and "[dim] png 89504e47" in the_log())
    step(32, (2, 5)); advance(2500); check("the next one comes without: the ring drawn here, not the picture before", Dim.shown[-1][3] != own and Dim.shown[-1][3][:2] == b"BM", Dim.shown[-1][3][:8])
    step(7, pic=own); advance(2500); check("another turn keeps our arrow, with or without a picture", Dim.shown[-1][3] != own, len(Dim.shown[-1][3]))
    p.message(9, 0x8004, pb((1, "Ring Road"), (2, 1), (3, 13), (4, own), (5, 2), (6, 180))); advance(2500); check("the older message with a picture in it: taken too", Dim.shown[-1][3] == own, len(Dim.shown[-1][3]))


def story_147():
    """the song below the live map, with every size the map can have"""
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("map_song = 1\r\nlive_map_edge_top = 300\r\n")
    live_map(12)


def story_149():
    """a street and a song in writing that our own letters lack: drawn by the unit's Qt, on the page's thread"""
    want_map(); s = make_30(); start(); place(4); advance(4000)
    def route(road, m=100): p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8006, pb((1, pb((1, pb((1, 7))), (2, pb((1, road))))))); p.message(9, 0x8007, pb((1, pb((1, pb((1, m), (2, "100"), (3, 1))), (2, 9)))))
    names = lambda: [t for t, h in Ink.drawn]
    p = new_phone(); plug(p); check("up", session(p)); with_map(p); advance(300); route("Storgatan"); map_part(p, 1); advance(300); check("our own letters: Qt is not asked", not Ink.drawn, Ink.drawn)
    street = "\u0634\u0627\u0631\u0639 \u0627\u0644\u0645\u0644\u0643"; route(street); map_part(p, 2); advance(300)
    check("Arabic: drawn once, the street alone, at three times the size", names() == [street] and Ink.drawn[0][1] == 75, Ink.drawn); check("and all is given back", Ink.alive == Dim.freed == 1, (Ink.alive, Dim.freed))
    for i in range(3, 9): map_part(p, i); advance(100)
    check("not again for every picture", len(Ink.drawn) == 1, Ink.drawn)
    p.message(10, 0x8003, pb((1, "\ubd80\uc0b0"), (2, "Somebody"))); map_part(p, 9); advance(400); check("music is off: its title is not drawn", len(Ink.drawn) == 1, Ink.drawn)
    emit("command(int,int)", 26, 1); unplug(); advance(3000); p = new_phone(); plug(p); check("with music on the map", session(p)); with_map(p); advance(300); n = len(Ink.drawn)
    p.message(10, 0x8003, pb((1, "\uc11c\uc6b8"), (2, "Somebody"))); map_part(p, 1); advance(400); check("a song in Korean: the title is drawn, the name beside it is ours", names()[n:] == ["\uc11c\uc6b8"], names()[n:])
    check("the page knows that the phone keeps room for the song", props["songRoom"] == 1)
    f = len(map_foci(p)); emit("command(int,int)", 27, 1); advance(100); check("the song alone, on a 3.0: a whole picture is asked for, as the phone sends none of a map that stands still", map_foci(p)[f:] == [2, 1], map_foci(p)[f:]); emit("command(int,int)", 27, 0)
    emit("command(int,int)", 12, 0); advance(1200); check("the map given up for this session: the page knows that there is no room either", props["songRoom"] == 0)
    advance(1500); check("no name in the log", not any(x in the_log() for x in ("Storgatan", "Somebody", street, "\uc11c\uc6b8"))); unplug(); advance(3000)


def story_148():
    """the song below a live map in a picture of a size of its own"""
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("map_song = 1\r\n")
    live_map(13)


def story_150():
    """the song alone on the driver display, without the live map"""
    os.makedirs(DATA, exist_ok=True); open(os.path.join(DATA, "settings.txt"), "w", newline="").write("driver_display_map = 0\r\n")
    live_map(14)


def story_143():
    """the live map in a picture of a size of its own"""
    live_map(11)


def story_40():
    """the live map keeps up: every picture of thirty a second, a backlog, a damaged picture"""
    live_map(9)


def story_45():
    """Maps follows the car even if the stored preference never changes."""
    def nights():
        return [one(unpb(one(m, 10)), 1) for c, _, k, m in p.got if (c, k) == (3, 0x8003) and one(m, 10) is not None]

    Car.night = 1
    start(); place(4); advance(2500)
    p = new_phone(); plug(p); check("connected", session(p))
    check("stored night until the first signal", nights() == [1], nights())
    Car.signal = 1; advance(2300)
    check("daylight overrides stored night", nights() == [1, 0], nights())
    Car.night = 0; advance(2300)
    Car.signal = 2; advance(2300)
    check("tunnel despite stored day", nights() == [1, 0, 1], nights())
    Car.signal = 0; advance(2300)
    check("no flash of daylight on an unknown reading", nights() == [1, 0, 1], nights())
    Car.signal = 1; advance(2300)
    check("out of the tunnel", nights() == [1, 0, 1, 0], nights())
    check("the log distinguishes live night from stored day", "[car] night (signal 2, stored 0), mode 0" in the_log())
    emit("command(int,int)", 6, 2); advance(2300)
    check("forced dark in daylight", nights()[-1] == 1)
    emit("command(int,int)", 6, 1); Car.signal = 2; advance(2300)
    check("forced light after dark", nights()[-1] == 0)
    emit("command(int,int)", 6, 0); advance(4500)
    check("automatic resumes without duplicate events", nights() == [1, 0, 1, 0, 1, 0, 1], nights())
    unplug(); advance(3000)
    p = new_phone(); plug(p); check("connected again", session(p))
    check("night on the first event after reconnect", nights() == [1], nights())


def story_46():
    """Without GetInfo the stored value still drives the night sensor."""
    missing.add("?GetInfo@QVICIFCarSignal@@QBA?AUQVICIF_CarSignal_Info@@XZ")
    start(); place(4); advance(2500)
    p = new_phone(); plug(p); check("connected", session(p))
    Car.night = 1; advance(2500)
    check("stored night with no live interface", not Car.signals and one(unpb(one(p.last(3, 0x8003), 10)), 1) == 1)


started = time.time()
def story_101():
    """an IHU 3.0 beside the car's own Android Auto: its decoder is never opened while that one may still have it"""
    left = os.path.join(UNIT, "Temp", "AAProdigy-decoder.open"); open(left, "w").close()      # a program has died with the decoder open since the unit started
    s = make_30(); Car.decodes = True
    Usb.stock = Usb.stock_on = True; p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]; p.out = rnd.randbytes(8235)
    start(); place(4); ok = until(lambda: Usb.accessory_resets == 1 and Usb.connected, 15000); p = Usb.phone
    check("the car's app has the phone: it is connected anew, the car's app is out, and the session comes up", ok and not Usb.stock_on and session(p), (Usb.accessory_resets, Usb.stock_on, p.stage))
    quiet = lambda: not s.cpm and not s.vdp and not s.mapped and not s.trace and props["videoBad"] == 1 and props["stage"] == 6
    [(video(p, i, config=True), advance(1000)) for i in range(5)]
    check("a decoder left open by a program that died: no driver is opened, and the session lives", quiet() and "until the unit has restarted" in the_log(), (s.cpm, s.vdp, len(s.trace), props["videoBad"]))
    os.remove(left); [(video(p, i, config=True), advance(1000)) for i in range(5)]
    check("the car's own decoder is at work: the same", quiet() and "the car's own decoder is at work" in the_log(), (s.cpm, s.vdp, len(s.trace), props["videoBad"]))
    Car.decodes = False; advance(3500); video(p, 1, config=True)
    check("when it has let go, the picture comes by itself", until(lambda: s.given >= 1 and props["videoBad"] == 0) and os.path.exists(left), (s.given, props["videoBad"]))
    unplug(); advance(3000); check("closed in order: nothing is left behind", not (s.opened or s.vdp or s.cpm) and not os.path.exists(left))
    s.silent = True; p = new_phone(); plug(p); session(p); advance(4000); s.silent = False; n = len(s.trace)
    ok = until(lambda: Usb.phone is not p and Usb.connected, 40000) and session(Usb.phone); advance(3000)
    check("a second processor that did not answer is not asked again before the unit has restarted", ok and os.path.exists(left) and len(s.trace) == n and props["videoBad"] == 1, (ok, len(s.trace) - n, props["videoBad"], the_log()[-900:]))


def story_102():
    """an IHU 3.0: the unit closes the app while the picture runs, and the second processor is not left with an open decoder"""
    s = make_30(); start(); place(4); advance(1500)
    p = new_phone(); plug(p); check("up", session(p)); [(video(p, 1 + i), advance(33)) for i in range(20)]
    check("pictures run", s.opened and s.given >= 10 and os.path.exists(os.path.join(UNIT, "Temp", "AAProdigy-decoder.open")), (s.opened, s.given))
    t = now; r = run(gui, 0)                              # exec() returns: the unit has asked the app to leave
    while r != "ended" and now - t < 10000:
        advance(max(1, min(gui.wake - now, 100))) if gui.wake > now and not (gui.on and gui.on()) else None
        if gui.wake <= now or (gui.on and gui.on()): then, gui.on, gui.then = gui.then, None, None; r = run(gui, then() if then else None)
    check("the app leaves within three seconds", r == "ended" and now - t < 3000, (r, now - t))
    check("and has closed decoder, memory and drivers first", not (s.opened or s.mapped or s.vdp or s.cpm) and s.trace[-1][0] == 0x4107 and not os.path.exists(os.path.join(UNIT, "Temp", "AAProdigy-decoder.open")), (s.opened, s.mapped, s.vdp, s.cpm))


def story_103(burnt=False):
    """taking the phone from the car's own app: marked on the disk for a minute, and not done again after a run that ended in that minute"""
    missing.add("libomxr_core.dll")
    mark = os.path.join(DATA, "takeover.try")
    if burnt: open(mark, "w").write("1")
    Usb.stock = Usb.stock_on = True; p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]; p.out = rnd.randbytes(8235)
    start(); place(4)
    if burnt:
        advance(12000); check("after a run that ended in a take-over the phone is left with the car's app, and the driver is asked to plug it in anew",
                              not Usb.accessory_resets and not Usb.resets and Usb.stock_on and "Unplug" in props["detail"] and "not done again" in the_log(), (Usb.accessory_resets, Usb.resets, props["detail"]))
        emit("command(int,int)", 1, 0); advance(5000); check("the button does not reset it either", not Usb.accessory_resets and not Usb.resets)
        unplug(); advance(4000); plug(new_phone()); check("plugged in anew it is ours", until(lambda: Usb.connected, 15000) and session(Usb.phone) and not Usb.stolen, (Usb.connected, props["head"]))
        return
    ok = until(lambda: Usb.accessory_resets == 1, 15000); check("the mark is on the disk before the reset has done its work", ok and os.path.exists(mark))
    check("the phone is ours", until(lambda: Usb.connected, 15000) and session(Usb.phone) and os.path.exists(mark))
    advance(62000); check("a minute later the mark is gone, and the session lives", not os.path.exists(mark) and props["stage"] == 6, props["stage"])


def story_120():
    """an IHU 3.0: the session ends within that minute, and the phone stays plugged in: the mark goes all the same"""
    missing.add("libomxr_core.dll"); mark = os.path.join(DATA, "takeover.try")
    Usb.stock = Usb.stock_on = True; p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]; p.out = rnd.randbytes(8235)
    start(); place(4); ok = until(lambda: Usb.accessory_resets == 1, 15000) and until(lambda: Usb.connected, 15000) and session(Usb.phone); check("taken from the car's app", ok and os.path.exists(mark))
    Usb.phone.message(0, 15, pb((1, 1))); advance(5000); check("ended on the phone: it waits, with the mark still there", os.path.exists(mark) and "waiting for the button" in the_log() and Usb.connected)
    advance(62000); check("a minute later the mark is gone", not os.path.exists(mark) and Usb.connected)


def story_132():
    """the 8-inch driver display shows no map: the phone is not asked for one. Known only later: the phone is told to stop. And the page hears what the car's menu says"""
    Plane.kind, Car.view, Car.theme = 1, 0, 3; start(); place(4); advance(6000)
    check("the log and the page know it", "of kind 1" in the_log() and "view 0, theme 3" in the_log() and (props["smallDisplay"], props["mapView"]) == (1, 0), (props["smallDisplay"], props["mapView"]))
    emit("command(int,int)", 12, 3); p = new_phone(); plug(p); check("a phone connects", session(p)); advance(1000)
    check("it is offered no second display, and the version is as without a map", 11 not in p.services and p.asked == 1, (list(p.services), p.asked))
    p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "Main St"), (2, 1), (3, 4))); advance(3000)
    check("the turn is still told in words", any("Main St" in t for t in Dim.shown[-1][1]), Dim.shown[-1])
    check("nothing of the display's driver was touched", not Plane.calls and Plane.whose() == "car")
    Car.view = 2; advance(3000); check("the car's menu is changed: the page hears of it", props["mapView"] == 2, props["mapView"]); unplug(); advance(2500)


def story_133():
    """the unit does not know at first which driver display it has"""
    told = lambda: sum(x[0] == 11 and x[2] == 0x8008 for x in p.got)
    Plane.kind = 0; start(); place(4); advance(1500); emit("command(int,int)", 12, 3); p = new_phone(); plug(p); check("a phone connects, and is offered the map", session(p) and 11 in p.services, list(p.services)); advance(500)
    p.message(11, 0x8000, pb((1, 3))); advance(300); n = told(); check("nothing is said against it yet", props.get("smallDisplay", 0) == 0)
    Plane.kind = 1; advance(5000); check("then it is known, an 8-inch one: the phone is told that the map is not seen", told() == n + 1 and props["smallDisplay"] == 1 and "the map is not wanted" in the_log(), (n, told()))
    n = told(); emit("command(int,int)", 12, 0); emit("command(int,int)", 12, 3); advance(1000); check("switched off and on: still not", told() == n, (n, told()))
    check("nothing of ours came on the display", not Plane.frames and Plane.whose() == "car")
    Plane.kind = 2; advance(3000); check("the unit says 12.3-inch after all: the page is told, and the phone hears that the map is wanted", props["smallDisplay"] == 0 and told() == n + 1 and "after all" in the_log(), (n, told())); unplug(); advance(2500)
    Plane.kind = 3; advance(5000); emit("command(int,int)", 12, 3); p = new_phone(); plug(p); check("a kind that is neither: the map is offered as before", session(p) and 11 in p.services and props["smallDisplay"] == 0, list(p.services)); unplug(); advance(2500)


def story_134():
    """a unit whose library lacks those functions: all as before"""
    for f in ("?GetDriverDisplayBackGroundSettings@APS_UserDataSetting@@QAAEXZ", "?GetDriverDisplaySkinSettings@APS_UserDataSetting@@QAAEXZ", "?GetCombinedInstrument@APS_SharedMemoryCarConfigGetter@@QAAEXZ"): missing.add(f)
    start(); place(4); advance(4000); check("nothing is known, nothing is said", (props.get("smallDisplay", 0), props.get("mapView", -1)) == (0, -1), props)
    emit("command(int,int)", 12, 3); p = new_phone(); plug(p); check("the map is offered as ever", session(p) and 11 in p.services, list(p.services)); unplug(); advance(2500)


def story_135():
    """an IHU 3.0 that says another kind of driver display: what the number means there is not known, so its map is as before"""
    want_map(); Plane.kind = 1; make_30(); start(); place(4); advance(4000); p = new_phone(); plug(p); check("up", session(p)); with_map(p); advance(300)
    check("the phone is told of the second display all the same", p.displays == {0: [0, 1, [2]], 1: [1, 11, [12]]} and props.get("smallDisplay", 0) == 0, p.displays)
    check("and its map is drawn", Map.drawn == [[80, 0, 640, 480]], Map.drawn)
    advance(5000); check("nothing new is asked of its library", not [n for n in called if "APS_SystemSetting" in n or "GetCombinedInstrument" in n or "GetDriverDisplay" in n], [n for n in called if "APS_S" in n or "GetDriverDisplay" in n])


def story_136():
    """the live map: a faint picture, a car that takes its display back now and then, a unit that does not say its display's kind"""
    live_map(10)


def story_104(): story_103(True)


def story_115():
    """a 3.2 beside the car's own Android Auto: the care for a 3.0 is not taken there. A mark of old, or a drive that ends within the minute, costs nobody the take-over"""
    os.makedirs(DATA, exist_ok=True); mark = os.path.join(DATA, "takeover.try"); open(mark, "w").write("old")
    Usb.stock = Usb.stock_on = True; p = new_phone(); plug(p); Usb.enum_at = 0; Usb.connected = True; Usb.known = [known_phone()]; p.out = rnd.randbytes(8235)
    start(); place(4); ok = until(lambda: Usb.accessory_resets == 1 and Usb.connected and Usb.talk_at, 15000)
    check("the phone is taken over all the same", ok and not Usb.stock_on and "not done again" not in the_log(), (Usb.accessory_resets, the_log()[-900:]))
    check("and spoken to as soon as it is back, as before", Usb.talk_at - Usb.reset_at < 2000, Usb.talk_at - Usb.reset_at)
    check("then it is ours", session(Usb.phone) and Usb.accessory_resets == 1, (Usb.accessory_resets, the_log()[-900:]))
    check("no mark is written: the old one lies there untouched", open(mark).read() == "old", open(mark).read())


def story_137():
    """the live map's size and its theme are the user's: settings.txt says them, the phone is told. What cannot be is not taken"""
    d = os.path.join(UNIT, "UH7", "AAProdigy"); os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "settings.txt"), "w", newline="").write("driver_display_map = 3\r\nlive_map_dpi = 110\r\nmap_theme = 2\r\nphone_bars = 2\r\nlive_map_dpi = 500\r\nmap_theme = 7\r\n")
    start(); place(4); advance(4000); p = new_phone(); plug(p); check("up", session(p))
    v = dict(unpb(one(p.services[11][1], 4))); more = dict(unpb(v[11]))
    check("the live map is offered at the size that was chosen", v[5] == 110, v)
    check("the page shows it as a zoom, and the phone is told of no fingers on that display", props["mapZoom"] == 79 and props["mapTouch"] == 0 and one(p.services[12][1], 2) is None, (props["mapZoom"], p.services[12]))
    check("and the phone is asked to draw it dark", more.get(4) == 2, more)
    check("the big picture goes by the car all the same: light by day", dict(unpb(dict(unpb(one(p.services[1][1], 4))).get(11, b""))).get(4) == 1)
    check("a size and a theme that cannot be, further down in the file, are not taken", "live_map_dpi" in the_log() and "map_theme" in the_log(), [l for l in the_log().splitlines() if "[settings]" in l][-4:])
    bars = lambda q: [one(unpb(one(m, 1)), 4) for c, _, k, m in q.got if (c, k) == (1, 0x8009)]
    advance(4000); Car.signals = True; Car.signal = 2; advance(6000); check("dusk, with phone_bars = 2: the phone is asked to draw its bars dark, into a picture that has run a while", bars(p)[-1:] == [2], bars(p))
    unplug(); advance(2500)                                  # as seen in a car: the phone said nothing more after it
    t = open(os.path.join(DATA, "settings.txt")).read(); check("a phone that goes right after that is not asked it again: the theme as it connects, from now on", "phone_bars = 1" in t and "does not bear another theme" in the_log(), t[-300:])
    emit("command(int,int)", 30, 130); emit("command(int,int)", 30, 171); emit("command(int,int)", 30, 59); advance(300)
    check("Map zoom at 130%: kept, and what cannot be is not", props["mapZoom"] == 130 and "live_map_dpi = 182" in open(os.path.join(DATA, "settings.txt")).read(), props["mapZoom"])
    p = new_phone(); plug(p); check("up again, dark from the start", session(p) and dict(unpb(dict(unpb(one(p.services[1][1], 4)))[11])).get(4) == 2)
    Car.signal = 1; advance(9000); check("and at dawn its bars stay as they are", 1 not in bars(p), bars(p)); unplug(); advance(2500)
    check("and the phone is told the zoom", dict(unpb(one(p.services[11][1], 4)))[5] == 182)
    emit("command(int,int)", 31, 1); advance(800); check("a pinch without the test: nothing is sent", not p.map_touches and "no live map that takes fingers" in the_log(), p.map_touches)


def story_190():
    """the live map goes from day to night and back with the car while it runs, as the big picture does, and with the Theme chosen by hand"""
    def map_dark(p):                                     # as phones do it: a theme named when it connects stays for good, without one the map goes by the night sensor
        named = dict(unpb(dict(unpb(one(p.services[11][1], 4)))[11])).get(4, 0)
        told = [one(unpb(one(m, 10)), 1) for c, _, k, m in p.got if (c, k) == (3, 0x8003) and one(m, 10) is not None]
        return named == 2 if named else told[-1] == 1

    Car.signal = 1
    start(); place(4); emit("command(int,int)", 12, 3); advance(2500); p = new_phone(); plug(p); check("up, by day, with the live map", session(p) and 11 in p.services); advance(2500)
    check("by day it is light", not map_dark(p), p.services[11])
    Car.signal = 2; advance(6000); check("the car says night: it is dark, in the same connection", map_dark(p) and Usb.phone is p, p.services[11])
    Car.signal = 1; advance(6000); check("day again: light", not map_dark(p))
    emit("command(int,int)", 6, 2); advance(2500); check("Theme set to Dark by day: dark", map_dark(p))
    emit("command(int,int)", 6, 0); advance(2500); check("Theme back on Auto: as the car", not map_dark(p))
    check("no new layout is sent for it: a theme in one ended the connection of phones", not [1 for c, _, k, m in p.got if (c, k) == (11, 0x8009)])
    unplug(); Car.signal = 2; advance(4000); p = new_phone(); plug(p); check("connected by night", session(p)); advance(2500)
    check("it is dark", map_dark(p), p.services[11])
    Car.signal = 1; advance(6000); check("and light when the day comes", not map_dark(p), p.services[11])


def story_138():
    """an IHU 3.0: what the car tells its own Android Auto about the screen is heard too. 0 comes half a second before the camera"""
    AA = 0x210000
    if CPU == "A9": make_30(plane=True)
    info = unit_memory("UI_FUNCDB_SHAREDINFO_MEMORY", 0x43C4); wput(info + 0x88, "ANDROIDAUTO"); w32(info + 0x80, 1)
    q = unit_memory("UI_FUNCDB_QUEUE_FUNCTION_00", 0x2010); w32(q, 0x2000); w32(q + 16, AA, 0)
    def tell(*words, slow=0):
        for _ in hmi_call(0, *words):
            if slow: advance(slow)
    heard = lambda: [(int(a), int(b)) for a, b in re.findall(r"(\d+)\.\d+[ .]+\[graph\] the car says (\d)", the_log())]
    stamps = lambda: [round(float(a) * 1000) for a, b in re.findall(r"(\d+\.\d+)[ .]+\[graph\] the car says (\d)", the_log())]
    words = lambda: [b for _, b in heard()]
    start(); place(4); advance(5000)
    check("a word from before the app was there is no news", "can be heard" in the_log() and not words(), the_log()[-900:])
    tell(AA | 4, 0); advance(50); tell(AA, 4, slow=1); advance(50)
    check("a call that is still being written is not taken for a 0", 0 not in words(), words())
    said = now; tell(AA, 0); advance(500); n = words()             # the log is written to the disk a few times a second
    if CPU != "A9": check("no IHU 3.0: nothing is done about it", not n, n); return
    check("0 is heard within some milliseconds", n[-1:] == [0] and stamps()[-1] - said <= 12, (n, stamps(), said, the_log()[-900:]))
    tell(AA | 1, 7, 0x12345678); advance(50); tell(AA, 0); advance(500)
    check("said again after another call it is heard again", words().count(0) == 2, words())
    t = the_log(); check("each call and the screen's word stand in the log, and no other call's values", "the car calls 210000, value 0," in t and "the car calls 210001" in t and "12345678" not in t, t[-900:])


def story_117():
    """the live map on a 3.2 looks as it does on a 3.0: our small card in place of the phone's, and room for the gauges"""
    live_map(7)


def story_119():
    """a display that is slow to draw on, on an IHU 3.0: every picture is decoded, and what is late is passed over"""
    want_map(); s = make_30(); start(); place(4); advance(4000); p = new_phone(); plug(p); check("up", session(p)); with_map(p); advance(500)
    def send(ms, step=33):                               # as a phone: a picture every 33 ms, and never more than two without an answer
        n, t, end = 0, now, now + ms
        while now < end:
            if now >= t and sent[0] - p.acks[11] < 2: map_part(p, n); sent[0] += 1; n += 1; t = max(t + step, now)
            advance(3)
        return n
    sent, Map.draws, a, d = [p.acks[11]], 60, len(Map.got), len(Map.drawn); n = send(3000); advance(300)
    got, drawn_, at = len(Map.got) - a, len(Map.drawn) - d, Map.last[d:]
    check("the phone can send nearly all of its 30 a second: %d in 3 s" % n, n >= 75, n)
    check("all are decoded, one after the other, and each is answered for once", got == n and p.acks[11] == sent[0], (got, n, p.acks[11], sent[0]))
    check("about as many are drawn as the display takes, never one twice: %d" % drawn_, 38 <= drawn_ <= 50 and at == sorted(set(at)), (drawn_, at[:20]))
    check("the newest is on the display at the end", Map.last[-1] == len(Map.got), (Map.last[-1], len(Map.got)))
    Map.draws, a, d = 0, len(Map.got), len(Map.drawn); n = send(2000); advance(200)
    check("a quick one shows them all", len(Map.drawn) - d == len(Map.got) - a == n >= 55, (n, len(Map.got) - a, len(Map.drawn) - d))
    Map.takes, Map.draws, a, d = 45, 15, len(Map.got), len(Map.drawn); n = send(3000); advance(300)
    check("a slow decoder: nothing is won by leaving pictures out, so all are drawn: %d in 3 s" % (len(Map.drawn) - d), len(Map.drawn) - d == len(Map.got) - a == n >= 44, (n, len(Map.got) - a, len(Map.drawn) - d))
    Map.takes = 5; map_part(p, 0); sent[0] += 1; advance(300)
    Map.can_draw, Map.draws = False, 20; a = p.acks[11]; map_part(p, 1); map_part(p, 2); advance(600); map_part(p, 3); advance(300)
    check("it cannot be drawn any more: given up, and still one answer for each", p.acks[11] == a + 3 and not Map.out and not Map.dec, (p.acks[11] - a, Map.out, Map.dec))
    check("the log says how it went, and the longest time between two pictures", "passed over" in the_log() and re.search(r"between two shown \d+ ms at most, \d+ times over 50", the_log()), the_log()[-400:])


def story_118():
    """the same, with a phone that refuses the version it takes"""
    live_map(8)


def story_110():
    """an IHU 3.0 as it comes: the unit's own filters and its video plane. Never beside a picture of the car's, never the test decoder
    by itself; filters that do not join (here they are not there at all) are let go, tried three times more, and then it is said"""
    s = make_30(plane=True); Car.mode = 12; start(); place(4); advance(1500)
    p = new_phone(); plug(p); check("up", session(p)); [(video(p, i, config=True), advance(1000)) for i in range(5)]
    v = dict(unpb(one(p.services[1][1], 4)))
    check("the phone is asked for 1280x720 with the middle 640 columns used, at 30", (v[1], v[2], v[3]) == (2, 2, 640), v)
    check("a picture of the car's is up, says the display's mode: nothing is made", props["videoBad"] == 1 and "CoCreateInstance" not in called and "the car itself has a picture up" in the_log(), props["videoBad"])
    Car.mode = 2; advance(3500); video(p, 1, config=True); advance(6000); [(video(p, i, config=True), advance(3000)) for i in range(2, 7)]; t = the_log()
    check("filters that do not join: all is let go, three more tries, then it is said", props["videoBad"] == 3 and t.count("[graph] no filter graph can be made") == 4 and "try 3 in 2000 ms" in t and "last try failed" in t, (props["videoBad"], t[-1500:]))
    [(video(p, i, config=True), advance(1000)) for i in range(8)]
    check("and no rounds after that: the session lives, at the same size", the_log().count("[graph] no filter graph can be made") == 4 and props["stage"] == 6 and props["resolution"] == 720 and Usb.phone is p, props["stage"])
    check("the test decoder is never tried by itself, and the display was never set", not (s.cpm or s.vdp or s.trace) and not [n for n in called if "SetMonitorMode" in n or "NVideoSurface" in n])
    check("no mark is left behind", not os.path.exists(os.path.join(DATA, "decoder.try")) and not os.path.exists(os.path.join(UNIT, "Temp", "AAProdigy-decoder.open")))
    unplug(); advance(3000)


def own_memory(version="11.103", at=0x1B6, lost=False):
    """an IHU 3.0 with the display's driver as we expect it: the live map in memory of its own"""
    want_map(); s = make_30(); Plane.old, Plane.version, Plane.at, Plane.goes, Plane.lost = True, version, at, True, lost
    uc.mem_write(STUBS + 0x10000, "\0WAV1:\0011.x\0".encode("utf-16le") + "\00011.207\0".encode("utf-16le"))
    start(); place(4); advance(4000); p = new_phone(); plug(p); check("up", session(p)); with_map(p); advance(300); return p
def pictures(p, n):
    for i in range(n): map_part(p, i); advance(20); Plane.nav(); advance(20)


def story_139():
    """an IHU 3.0 whose navigation draws all the time: the live map has memory of its own there too, wherever the registers are, and all is given back"""
    p = own_memory("11.207", 0x1A2); Plane.map(); pictures(p, 5); Plane.looks.clear(); a = p.acks[11]; pictures(p, 60)
    check("no flicker: the navigation flips %d times, and never is its map on the display" % len(Plane.looks), len(Plane.looks) == 60 and set(Plane.looks) == {"ours"}, (set(Plane.looks), the_log()[-1500:]))
    check("each picture is shown and answered for", len(Plane.frames) >= 60 and p.acks[11] == a + 60 and not Map.out, (len(Plane.frames), p.acks[11] - a))
    check("the car's own two are not written", all(bytes(uc.mem_read(c - Plane.APART, Plane.BYTES)) == b"\x11" * Plane.BYTES for c in Plane.cars))
    t = the_log(); check("the log says how the driver and the registers were found", "11.207: that is it" in t and "1 pairs of registers, the first is 1a2" in t, t[-1500:])
    bright = lambda f: {i // 4 for i in range(1, len(f), 4) if f[i] > 200} - {0}; seen = [bright(f[1]) for f in Plane.frames[-40:]]
    check("each picture has its own point and none of an older one", {len(s) for s in seen} == {1} and len({min(s) for s in seen}) >= 38, [sorted(s)[:4] for s in seen][:5]); n, w = len(Plane.frames), Plane.wrote; still = [Plane.frames[-1][1]]
    for i in range(20): map_part(p, 59); advance(40)
    n, w, same = len(Plane.frames) - n, Plane.wrote - w, Plane.frames[-1][1] == Plane.frames[-2][1] == Plane.frames[-3][1]
    check("a map that stands still: hardly anything is written, %d kB a picture instead of 1200" % (w // n >> 10), same and w / n < 200 * 1024, (n, w, same))
    back = lambda: Plane.whose() == "car" and [Plane.regs[0x1B6], Plane.regs[0x1B7]] == Plane.cars and not Plane.pieces and not os.path.exists(os.path.join(DATA, "plane.own"))
    unplug(); advance(1500); check("the cable is pulled out: the car's addresses in their own order, our memory gone", back(), (Plane.regs, Plane.cars, Plane.pieces))
    p = new_phone(); plug(p); check("the next session", session(p)); with_map(p); advance(300); pictures(p, 5); check("it is there again", Plane.whose() == "ours")
    emit("command(int,int)", 12, 0); advance(400); check("switched off in the settings: given back", back())
    emit("command(int,int)", 12, 3); unplug(); advance(3000); p = new_phone(); plug(p); check("one more", session(p)); with_map(p); advance(300); pictures(p, 40); check("there", Plane.whose() == "ours")
    check("closed with it on the display", close()); check("the car's map is back before the program ends", back(), (Plane.regs, Plane.pieces)); check("no mark is left", not os.path.exists(os.path.join(DATA, "plane.try")) and not Map.out)


def story_140():
    """an IHU 3.0 whose registers do not hold the car's addresses: nothing is written there. The map comes in the car's own two buffers, as before"""
    p = own_memory(lost=True); pictures(p, 40); t = the_log()
    check("no register is written, no memory is kept", not Plane.frames and Plane.whose() == "car" and not Plane.pieces and "not found among the display's registers" in t, t[-1500:])
    check("the map is there all the same", Map.out and len(Map.drawn) >= 39 and "shares the car's own two buffers" in t, len(Map.drawn))
    check("the unit's library is kept for reading", os.path.getsize(os.path.join(DATA, "graphicslib.mem")) == 0x20000)
    unplug(); advance(1500); check("given back", not Map.out and not Map.dec)


def story_141():
    """an IHU 3.0: a crash with the live map in memory of its own"""
    p = own_memory("11.207", 0x1A2); pictures(p, 5); check("there", Plane.whose() == "ours")
    rec, ctx, info = alloc(80), alloc(80), alloc(8); w32(rec, 0xC0000005, 0, 0, 0x12345, 0); w32(ctx, *range(1, 14), 7, SCRATCH, 0x777, 0x888, 0x1F); w32(info, rec, ctx)
    call(Car.crash, info); check("the program crashes: the car's addresses are put back by the handler", Plane.whose() == "car" and [Plane.regs[0x1B6], Plane.regs[0x1B7]] == Plane.cars, Plane.regs)


def story_142():
    """an IHU 3.0 whose last run was killed with the live map up: the car's addresses are put back at the start, in their own order"""
    os.makedirs(DATA, exist_ok=True); own = os.path.join(DATA, "plane.own"); a, b = Plane.free.pop(0), Plane.free.pop(0); Plane.pieces.update({1: a, 2: b}); make_30(); Plane.map()
    Plane.old, Plane.at, Plane.goes, Plane.front = True, 0x1B6, True, 1; Plane.regs.update({0x1B6: b, 0x1B7: b}); open(own, "wb").write(struct.pack("<4I", a, b, *Plane.cars))
    start(); place(4); advance(3000)
    check("they are back, and the note is gone", [Plane.regs[0x1B6], Plane.regs[0x1B7]] == Plane.cars and not os.path.exists(own) and "put back: done" in the_log(), (Plane.regs, Plane.cars, the_log()[-900:]))


def story_151():
    """where the car is: the phone is told, the log is not"""
    start(); place(4); advance(3000); check("as it comes the car is not asked for its position", not Car.place and not Car.place_asked)
    p = new_phone(); plug(p); check("a picture", session(p)); check("and the phone is not offered it: it uses its own", [(1, 1)] not in [unpb(v) for _, v in p.services[3][1]], p.services[3]); unplug(); advance(3000)
    emit("command(int,int)", 28, 1); advance(3000); check("\"Position: Car\": kept, and the position is asked for", "car_position = 1" in open(os.path.join(DATA, "settings.txt")).read() and Car.place and Car.place_asked == 1)
    tell = lambda lat, lon: tell_car(1, round(lon * 3600000), round(lat * 3600000), 0x11, 0x22, 0x33, 0x44, 0, 0, who=Car.place)
    places = lambda p: [dict(unpb(one(m, 1))) for c, _, k, m in p.got if (c, k) == (3, 0x8003) and one(m, 1) is not None]
    tell(48.8584, 2.2945); p = new_phone(); plug(p); check("a picture", session(p)); check("the phone is offered it", [(1, 1)] in [unpb(v) for _, v in p.services[3][1]], p.services[3])
    check("nothing is sent before it asks", not places(p)); p.message(3, 0x8001, pb((1, 1), (2, 0))); advance(200)
    check("then the last one at once", places(p) == [{2: 488584000, 3: 22945000}], places(p))
    tell(-33.8568, -70.5); advance(200); q = {k: v - (1 << 64) for k, v in places(p)[-1].items()}; check("south and west", q == {2: -338568000, 3: -705000000}, q)
    n = len(places(p)); tell(0, 0); tell(91, 0); tell(0, 181); advance(200); check("no place is no place", len(places(p)) == n, places(p)[n:])
    unplug(); advance(3000); p = new_phone(); plug(p); check("the next session", session(p)); check("it has to ask again", not places(p)); p.message(3, 0x8001, pb((1, 1), (2, 0))); advance(200); check("and is told", len(places(p)) == 1, places(p))
    t = the_log(); check("the log knows that there is one, not where", "[car] the first position has come" in t and not any(x in t for x in ("488584", "22945", "338568", "705000")), [l for l in t.splitlines() if "488584" in l or "338568" in l])



def hud_on(): os.makedirs(DATA, exist_ok=True); f = os.path.join(DATA, "settings.txt"); open(f, "a", newline="").write("hud_guidance = 1\r\n")
def hud_mark(): return os.path.exists(os.path.join(DATA, "hud.try"))


def story_152():
    """the head-up display: the setting, the helper, and what it is told"""
    if CPU == "A9": make_30()
    Hud.kind = 2; start(); place(4); advance(1500); every.append(Hud.live)
    p = new_phone(); plug(p); check("a picture", session(p)); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); advance(4000)
    check("as it comes: the car is not even asked, and nothing is loaded", props["hudGuidance"] == 0 and not Hud.asked and not Hud.loads and not Hud.at, (Hud.asked, Hud.loads))
    p.message(9, 0x8003, pb((1, 2))); emit("command(int,int)", 29, 1); advance(4000)
    check("switched on: kept. Before a phone guides nothing happens", "hud_guidance = 1" in open(os.path.join(DATA, "settings.txt")).read() and props["hudGuidance"] == 1 and not Hud.asked and not Hud.loads, (Hud.asked, Hud.loads))
    p.message(9, 0x8003, pb((1, 1))); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); p.message(9, 0x8005, pb((1, 350))); advance(3500)
    check("the first turn: DIMManager loads it, from memory and not from the disk", Hud.loads == ["\\Temp\\AAProdigyHud1.dll"], Hud.loads)
    check("it is the file of the package", open(os.path.join(UNIT, "Temp", "AAProdigyHud1.dll"), "rb").read() == open(os.path.join(PKG, "AAProdigyHud.dll"), "rb").read()); check("with a mark on the disk by then", Hud.marked)
    t = Hud.turn(); check("left, 350 m", (t["active"], t["arrow"], t["symbol"], t["direction"], t["route"], t["link"], t["plot"]) == (1, 1, 1, 6, 12, 19, 1) and (t["label"], t["far"], t["road"], t["line"]) == ("", "350 m", "Main Street", "350 m Main Street"), t)
    advance(6000); check("it has been seen for a while: the mark is gone", not hud_mark())
    p.message(9, 0x8005, pb((1, 300))); advance(500); n = Hud.turn(); check("another distance is no other sign", n["far"] == "300 m" and n["turn"] == t["turn"], n)
    want = { (1, 5): (1, 5, 0, 1, 10), (2, 5): (1, 3, 0, 1, 6), (1, 3): (1, 7, 0, 1, 14), (2, 3): (1, 1, 0, 1, 2), (2, 4): (1, 2, 0, 1, 4), (1, 6): (2, 0, 0, 1, 0), (2, 6): (2, 0, 1, 1, 0), (1, 9): (4, 7, 0, 20, 14), (2, 9): (4, 1, 0, 20, 2), (3, 14): (1, 0, 0, 1, 0), (3, 16): (256, 0, 0, 1, 0), (3, 19): (64, 0, 0, 1, 0) }
    got = {}
    for (side, what) in want: p.message(9, 0x8004, pb((1, "X"), (2, side), (3, what))); advance(500); t = Hud.turn(); got[side, what] = (t["symbol"], t["direction"], t["keep_left"], t["plot"], t["route"]) if t["arrow"] else None
    check("every sign in the car's numbers", got == want, {k: (got[k], want[k]) for k in want if got[k] != want[k]})
    p.message(9, 0x8004, pb((1, "X"), (3, 10))); advance(500); t = Hud.turn(); check("a merge without a side: words, and no arrow", not t["arrow"] and not t["symbol"] and t["label"] == "Merge", t)
    ring = lambda side, angle: (p.message(9, 0x8004, pb((1, "X"), (2, side), (3, 13), (5, 2 if angle else 3), *([(6, angle)] if angle else []))), advance(500), Hud.turn())[2]
    t = ring(2, 90); check("a roundabout driven on the right, its exit to the right", (t["symbol"], t["direction"], t["keep_left"], t["plot"], t["route"], t["label"]) == (16, 2, 0, 12, 3, "Roundabout, exit 2"), t)
    t = ring(2, 180); check("straight on", (t["direction"], t["route"]) == (0, 0), t); t = ring(2, 270); check("to the left", (t["direction"], t["route"]) == (6, 9), t)
    t = ring(1, 90); check("driven on the left, its exit to the left", (t["direction"], t["keep_left"], t["route"]) == (6, 1, 9), t)
    t = ring(2, 0); check("without an angle: words, and neither an arrow nor an exit that may be wrong", not t["arrow"] and t["label"] == "Roundabout", t)
    lane = lambda *l: (3, b"".join(pb((1, pb((1, abs(s)), *([(2, 1)] if s < 0 else [])))) for s in l))
    steps = lambda what, *ls: (p.message(9, 0x8006, pb((1, pb((1, pb((1, what))), (2, pb((1, "Y"))), *ls)))), advance(500), Hud.turn())[2]
    t = steps(7, lane(-4), lane(-4, 1), lane(1)); check("lanes", (t["lanes"], t["open"][:3], t["take"][:3], t["best"][:3], t["left"]) == (3, [64, 65, 1], [64, 64, 0], [1, 1, 0], 0), t)
    t = steps(7, lane(-9), lane(1)); check("a turn back to the right, where one drives on the left", (t["lanes"], t["open"][:2], t["left"]) == (2, [16, 1], 1), t)
    t = steps(7, lane(-4, -1), lane(1)); check("two arrows to follow in one lane, which the car cannot draw: no lanes", t["arrow"] and t["lanes"] == 0 and not any(t["open"]), t); t = steps(7, lane(-4), lane(0)); check("a lane that is not known: no lanes", t["lanes"] == 0, t)
    p.message(9, 0x8004, pb((1, "Stra\u00dfe " + "\u0416" * 100), (2, 1), (3, 4))); advance(500); t = Hud.turn(); check("a long name in other letters is cut at its room", len(t["road"]) == 63 and t["road"].startswith("Stra\u00dfe \u0416") and len(t["line"]) <= 127, t)
    p.message(9, 0x8003, pb((1, 2))); advance(500); check("the route ends: nothing any more", Hud.turn()["active"] == 0)
    p.message(9, 0x8004, pb((1, "Z"), (2, 2), (3, 4))); advance(500); a = Hud.turn()["active"]; emit("command(int,int)", 29, 0); advance(500); check("switched off while it guides: nothing any more", a == 1 and Hud.turn()["active"] == 0 and u32(Hud.at) == 0x48554431)
    emit("command(int,int)", 29, 1); advance(500); check("and on again: there at once, by the same helper", Hud.turn()["active"] == 1 and len(Hud.loads) == 1)
    unplug(); advance(3000); check("the cable is pulled: nothing any more", Hud.turn()["active"] == 0); check("no street is in the log", not any(x in the_log() for x in ("Main Street", "350 m Main")))
    p = new_phone(); plug(p); session(p); p.message(9, 0x8004, pb((1, "Z"), (2, 2), (3, 4))); advance(1000); Hud.answers = False; advance(12000)
    check("DIMManager is heard no more: said so, and a mark, so that the next run leaves it alone", hud_mark() and "nothing is heard of the helper" in the_log()); n = len(Hud.loads); advance(10000); check("it is not loaded again", len(Hud.loads) == n); unplug(); advance(2500)


def story_153():
    """the head-up display in cars where nothing may happen: none fitted; and what goes wrong"""
    hud_on(); start(); place(4); every.append(Hud.live)
    p = new_phone(); plug(p); check("a picture", session(p)); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); advance(10000)
    check("a car without one, with the setting on: asked, and nothing is touched", Hud.asked and not Hud.loads and not Hud.at and not hud_mark() and not os.path.exists(os.path.join(UNIT, "Temp", "AAProdigyHud1.dll")) and "it has none" in the_log(), (Hud.asked, Hud.loads))
    check("and Android Auto goes on", props["turn"] == "Main Street" and props["projecting"] == 1); Hud.kind = 1; advance(3000); check("a kind that is not known: as none", not Hud.loads)
    Hud.kind, Hud.loadable = 4, False; advance(5000); check("DIMManager does not load it: said so, once, and no mark stays", len(Hud.loads) == 1 and not hud_mark() and "DIMManager does not load it, error 193" in the_log(), Hud.loads); unplug(); advance(2500)


def story_154():
    """the last run ended while the helper was being loaded"""
    hud_on(); open(os.path.join(DATA, "hud.try"), "w").close(); Hud.kind = 5; start(); place(4); every.append(Hud.live)
    p = new_phone(); plug(p); check("a picture", session(p)); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); advance(5000)
    check("it is left alone, and said so", not Hud.loads and not Hud.asked and "left alone until the setting is chosen anew" in the_log())
    emit("command(int,int)", 29, 1); advance(4000); check("chosen anew: once more", len(Hud.loads) == 1 and Hud.turn()["active"] == 1, Hud.loads)
    Hud.state = 4; w32(Hud.at + 28, 0xC0000005, 0x1234); advance(1000); check("a fault in the helper: in the log, and a mark", "a fault in the helper, caught: c0000005 at 1234" in the_log() and hud_mark()); unplug(); advance(2500)


def story_155():
    """a helper from before is in DIMManager already"""
    hud_on(); Hud.kind = 2; Hud.at = alloc(4096); Hud.runs = True; w32(Hud.at, 0x48554431, 9 if CPU == "A15" else 1); start(); place(4); every.append(Hud.live)
    p = new_phone(); plug(p); check("a picture", session(p)); p.message(9, 0x8004, pb((1, "Main Street"), (2, 1), (3, 4))); advance(6000)
    if CPU == "A15": check("of another version: no second one beside it, and it is told nothing", not Hud.loads and not Hud.turn()["active"] and "another version (9)" in the_log())
    else: check("of this version: it is used as it is", not Hud.loads and Hud.turn()["active"] == 1 and "the helper is there already" in the_log(), Hud.turn())
    unplug(); advance(2500)


def story_156():
    """a test that settings.txt switches on: the phone is told that the driver display takes fingers, and Map zoom sends it a pinch"""
    d = os.path.join(UNIT, "UH7", "AAProdigy"); os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "settings.txt"), "w", newline="").write("driver_display_map = 3\r\nlive_map_touch = 1\r\n")
    start(); place(4); advance(4000); check("the page has the buttons", props["mapTouch"] == 1)
    emit("command(int,int)", 31, 1); advance(500); check("without a phone nothing happens", "no live map that takes fingers" in the_log())
    p = new_phone(); plug(p); check("up", session(p)); advance(500)
    check("the driver display takes fingers, on all of the 640x480 that is used", dict(unpb(one(p.services[12][1], 2))) == {1: 640, 2: 480, 3: 1}, p.services[12])
    free = [dict(unpb(m[1])) for m in unpb(dict(unpb(one(p.services[11][1], 4)))[11]) if m[0] == 3][0]; y = (free[1] + 480 - free[2]) // 2
    wide = lambda t: t[2][1][0] - t[2][0][0]
    def pinch(way, first, last):
        p.map_touches.clear(); emit("command(int,int)", 31, way); advance(60); emit("command(int,int)", 31, 1 - way); advance(900); t = p.map_touches; two = t[1:-1]
        check("zoom %s: one finger down, the other, and both up again" % ("in" if way else "out"), [x[0] for x in t] == [0, 5] + [2] * 13 + [6, 1] and [x[1] for x in t][1] == 1 and len(t[0][2]) == len(t[-1][2]) == 1 and all(len(x[2]) == 2 for x in two), [x[0] for x in t])
        check("from %d points apart to %d, evenly, around the middle of what the gauges leave free" % (first, last), wide(two[0]) == first and wide(two[-1]) == last and sorted((wide(x) for x in two), reverse=first > last) == [wide(x) for x in two] and all(x[2][0][0] + x[2][1][0] == 640 and {q[1] for q in x[2]} == {y} for x in two), (y, two))
        check("the fingers rest before they go", len({wide(x) for x in two[-4:]}) == 1)
    pinch(1, 120, 240); pinch(0, 240, 120)
    check("the big screen has felt none of it", not p.touches, p.touches)
    p.map_touches.clear(); emit("command(int,int)", 31, 1); advance(100); unplug(); advance(3000); p = new_phone(); plug(p); check("the cable pulled in the middle of it: the next connection is as ever", session(p)); advance(1000)
    check("and nothing of the old pinch goes on there", not p.map_touches, p.map_touches); pinch(1, 120, 240); unplug(); advance(2500)


try:
    globals()["story_" + STORY]()
    check("every thread begins at ARM code, as the program itself does", not thumb_threads, thumb_threads)
    check("nothing was written behind a block of memory", not fences(), fences())
    check("no function waits for a name the program did not check: %d looked up" % len(asked), True)
    print("stacks: " + ", ".join("%s %d kB" % (t.name, t.used() >> 10) for t in all_threads))
    check("stacks are large enough", all(t.used() < t.reserved * .7 for t in all_threads), [(t.name, t.used(), t.reserved) for t in all_threads])
except (UcError, KeyError, AssertionError, IndexError) as e:
    import traceback; traceback.print_exc(); fails.append(repr(e))
advance_ok = True
if VERBOSE or fails: print(the_log()[-int(os.environ.get("LOG", "6000")):])
print("story %s: memory %d kB, %d s of the unit in %.0f s" % (STORY, (heap_at - HEAP) // 1024, now // 1000, time.time() - started))
sys.exit("FAILED: %s" % fails if fails else 0)

"""A stand-in for the car's DIMManager.exe, for the stories of the head-up display in emulate.py: a process of its own, with a processor of its own.

Nothing of the real program is in here: only where its two objects and their tables lie (hud/cars.h), with made-up functions. So what the app puts into it
really runs: the copy of the table, the way through it into the helper, and the helper until it sends its first event."""
import re
import struct
import os
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_R11, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_CPSR, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC

REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
T = [0] * 256
for _i in range(256):
    _v = _i
    for _ in range(8): _v = _v >> 1 ^ 0xEDB88320 if _v & 1 else _v >> 1
    T[_i] = _v
CODE, SERVICE, WINDOW, HANDLER, STACK, SHARE, HEAP = 0x11000, 0x20000100, 0x20000200, 0x20000300, 0x20010000, 0x20020000, 0x20030000
END, BACK, SLOTS = 0x20040000, 0x20040010, 76


def cars(path):                                        # the numbers of hud/cars.h
    t = re.sub(r"/\*.*?\*/", "", open(path, encoding="utf-8").read(), flags=re.S); t = t[t.index("programs[2]"):]
    n = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", t[t.index("{"):t.index("};")])]; k = len(n) // 2
    return [n[:k], n[k:]]


def forge(b, want):                                    # its last four bytes, so that the sum is `want`
    import zlib
    state = zlib.crc32(bytes(b[:-4])) ^ 0xFFFFFFFF; x = want ^ 0xFFFFFFFF; back = {v >> 24: i for i, v in enumerate(T)}
    for _ in range(4): i = back[x >> 24]; x = ((x ^ T[i]) << 8 & 0xFFFFFFFF) | i
    b[-4:] = struct.pack("<I", x ^ state); assert zlib.crc32(bytes(b)) == want


class Other:
    def __init__(self, path, build, stubs, name_at):
        """build: 0 a 3.2, 1 a 3.0; stubs: where the addresses of coredll's functions lie; name_at: the name of the one at an address"""
        c = cars(path)[build]; self.car, self.name_at, self.stubs = c, name_at, stubs
        self.stamp, self.code_size, code_sum, self.service, _, self.window_table, self.table = c[:7]
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_ARM); uc.reg_write(UC_ARM_REG_C1_C0_2, 0xF << 20); uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        uc.mem_map(0x10000, 0x180000); uc.mem_map(0x20000000, 0x50000); uc.mem_map(stubs, 0x100000); uc.mem_write(stubs, b"\x70\x47\x00\xbf" * 0x40000)
        code = bytearray(struct.pack("<I", 0xE12FFF1E) * (self.code_size // 4)); forge(code, code_sum); uc.mem_write(CODE, bytes(code))      # each word: back to whoever called
        self.real = [CODE + 0x100 + 16 * i for i in range(SLOTS)]
        for i, v in ((10, 0xB50C0), (13, 0), (40, 0xB5098)): self.real[i] = v      # no functions: what lies between the tables of its classes
        self.w(self.table - 4, 0xB50D4, *self.real, 0xFFFFFFFF); self.w(self.service, SERVICE); self.w(SERVICE + 48, WINDOW); self.w(WINDOW, self.window_table, HANDLER); self.w(HANDLER, self.table); self.w(HANDLER + 444, 1)
        self.make, self.post = CODE + 0x8000, CODE + 0x8010; self.w(c[-2], self.make); self.w(c[-1], self.post)
        self.regions, self.calls, self.threads, self.taken, self.wrote, self.clock, self.sleeps, self.heap = {}, [], [], [], [], 1000, 0, HEAP
        uc.hook_add(UC_HOOK_CODE, self.on_code, begin=CODE, end=CODE + self.code_size); uc.hook_add(UC_HOOK_CODE, self.on_stub, begin=stubs, end=stubs + 0xFFFFF)

    def w(self, a, *v): self.uc.mem_write(a, struct.pack("<%dI" % len(v), *v))
    def u(self, a): return struct.unpack("<I", self.uc.mem_read(a, 4))[0]

    def read(self, a, n):                              # from outside. The page of its header cannot be read, as in a car
        if a < CODE: return None
        try: return bytes(self.uc.mem_read(a, n))
        except UcError: return None

    def alloc(self, at, n):
        n = (n + 0xFFFF) & ~0xFFFF; at = 0 if at in self.taken else at
        if not at: at = 0x22000000 + 0x100000 * len(self.regions)
        self.uc.mem_map(at, n); self.regions[at] = n; return at

    def write(self, a, b):                             # only into what was asked for, and the one word of the object that says which table is its own
        assert any(x <= a and a + len(b) <= x + n for x, n in self.regions.items()) or (a == HANDLER and len(b) == 4), "written into DIMManager itself: %x, %d" % (a, len(b))
        self.uc.mem_write(a, bytes(b)); self.wrote.append((a, len(b)))
        if a == HANDLER: self.uc.ctl_flush_tb() if hasattr(self.uc, "ctl_flush_tb") else None

    def on_code(self, uc, at, size, _):
        if at == self.make: self.w(uc.reg_read(UC_ARM_REG_R0), self.table)      # an event has a table of its own; any will do
        self.calls.append((at, [uc.reg_read(r) for r in REGS], uc.reg_read(UC_ARM_REG_SP), uc.reg_read(UC_ARM_REG_LR)))

    def on_stub(self, uc, at, size, _):
        if (at - self.stubs) & 3: return
        n = self.name_at(at); a = [uc.reg_read(r) for r in REGS]; r = 1
        if n == "CreateThread": self.threads.append((a[2], a[3]))
        elif n in ("LocalAlloc", "HeapAlloc", "malloc"): r = self.heap; self.heap += (a[1 if n == "LocalAlloc" else 2 if n == "HeapAlloc" else 0] + 15) & ~7
        elif n == "GetTickCount": r = self.clock
        elif n == "Sleep":
            self.clock += a[0]; self.sleeps += 1
            if self.sleeps >= self.most: uc.emu_stop()
        elif n == "MapViewOfFile": r = SHARE
        elif n == "GetProcAddressW": r = self.stubs + 0xFFFF0 | 1       # AddVectoredExceptionHandler: that one works
        elif n == "GetModuleFileNameW": t = "\\APL\\DIMManager.exe"; uc.mem_write(a[1], t.encode("utf-16le") + b"\0\0"); r = len(t)
        elif n == "memcpy": uc.mem_write(a[0], bytes(uc.mem_read(a[1], a[2]))); r = a[0]
        uc.reg_write(UC_ARM_REG_R0, r)

    def run(self, at, *args):
        uc = self.uc; uc.reg_write(UC_ARM_REG_CPSR, 0x10)
        for r, v in zip(REGS, args): uc.reg_write(r, v)
        uc.reg_write(UC_ARM_REG_SP, STACK - 64); uc.reg_write(UC_ARM_REG_LR, BACK); uc.emu_start(at, BACK, timeout=20 * 1000000)

    def virtual(self, slot):                           # DIMManager calls one of its object's functions, as it always does. 1: that one has run, with all that it was given
        n = len(self.calls); keep = list(range(UC_ARM_REG_R4, UC_ARM_REG_R11 + 1)); [self.uc.reg_write(r, 0x700 + i) for i, r in enumerate(keep)]
        self.run(self.u(self.u(HANDLER) + 4 * slot), HANDLER, 0x11, 0x22, 0x33)
        return self.calls[n:] == [(self.real[slot], [HANDLER, 0x11, 0x22, 0x33], STACK - 64, BACK)] and self.uc.reg_read(UC_ARM_REG_PC) == BACK and [self.uc.reg_read(r) for r in keep] == [0x700 + i for i in range(len(keep))]

    def work(self, share, sleeps=3):                   # the helper's own thread, for so many rounds: the shared memory after them, and whether it has sent its event to the object
        self.uc.mem_write(SHARE, share); self.most, self.sleeps, n = sleeps, 0, len(self.calls); self.run(self.threads[0][0], self.threads[0][1])
        return bytes(self.uc.mem_read(SHARE, 4096)), [c[0] for c in self.calls[n:]]

"""For emulate.py: what a phone without a cable needs of the car, as read out of the unit's files: the Bluetooth library, the program Telematics with
the connectivity module behind it, the unit's network, and the phone's side of the talk over Bluetooth (written on its own, not from core/join.c)."""
import struct
from phone import pb, unpb


class Crash(Exception): """the program dies here, and the unit starts anew"""


class World:
    # the module
    mode, mode_takes, state_sets, radio, name, key, ignores = 1, 500, [], "00:10:02:1A:2B:40", b"Our car", b"a good password", False
    band, band_sets, may, band_works = 0, [], 3, True  # 1: 5 GHz; what the car's configuration allows (1: 2.4 GHz only); whether the module does it
    routes, replies, rules, echo, tcp = [], [], [], True, 0
    # Bluetooth
    callback, record, not_ready, sent, accepted, rejected, closed, credits, linked = 0, None, 0, b"", 0, 0, 0, 0, False
    on_car, told_of, asks_told, bt_up, crash_at, looks_again = 0, False, 0, 0, None, 6000      # which phone BT.exe has; who is told; when the program dies; the phone looks once more after this
    # the phone
    omits = False                                      # Google's other switch: told no address, it joins by the name alone
    bonded, corrects, wifi, tells, told, bssids, statuses, listens, pings, comes_back, joined_at, connects = True, True, True, [], None, [], [], None, 0, True, 0, True
    # the car's internet from the phone, and the module, which lets a guest of its hotspot through only while there is some, and to that address only
    tether, comes_from, pan, pan_takes, pan_ip, manager, from_sets, pan_asks, sooner, stick = True, 3, False, 2000, "10.72.9.31", True, [], [], False, ""
    # the records in the car's Bluetooth, and the short connection that has a phone look
    pieces, pieces_work, taken_back, shown_at, stays, nudged, nudge_cb, near_at, deaf, second, polls, ended = None, True, 0, [], False, [], 0, 0, False, False, [], False
    phone_mac, car_mac = bytes.fromhex("001122334455"), bytes.fromhex("0010021a2b01")
    due = []                                           # [(when, function)]
    activated, view_opens = [], True
    socket = 0x900
    car_asked, car_from, car_text, sound_told = [], 0, None, False      # when BT.exe was asked for the car's own address; from when on it knows it; what it says in place of it; who is told of a call's sound
    devices, blinks, left_behind, taken_away, signed_off, answers_pan, options, channel = 0, 0, None, [], [], True, [], 3     # on the hotspot; how long a new choice for the internet takes it away; a record of an earlier start
    # the app's side
    ear, waiting, ear_port, guests, listening, absent = None, [], 0, 0, False, False


class Module:
    """the connectivity module at 198.18.32.1:13400, written from what UGW.exe sends and from ISO 13400"""
    module, code, values, refuses, alone, tool_at, open, out, got, asked, bad, cars, silent_from, hang_at, entered, reads = 0x1001, 0x10, {}, 0x31, False, None, False, b"", b"", [], [], 1, None, set(), 0, 0
    refused, comes_back = False, True


W = World
M = Module


def bind(e):
    """e: emulate.py's own names"""
    g = e
    uc = lambda: g["uc"]
    arg, u32, w32, wstr, alloc = g["arg"], g["u32"], g["w32"], g["wstr"], g["alloc"]
    clock = lambda: g["now"]

    def at(ms, fn): W.due.append((clock() + ms, fn))

    def event(kind, data=b""):
        a = alloc(0x40); d = alloc(len(data) + 1); uc().mem_write(d, data)
        w32(a, kind, 0, 0, 0, len(data), d); g["later"](W.callback, a)

    def say(t, body): event(5, struct.pack(">HH", len(body), t) + body)

    # ---- the phone ----
    def near():
        """the phone connects to the car, and the car to all it wants of the phone; the internet comes last"""
        if not W.on_car: W.near_at = clock(); W.sooner = bool(W.record)      # shown too early: seen in a car, it never got to the internet
        W.on_car = 1; notice(); at(W.pan_takes, pan_up)

    def pan_up():
        if W.on_car and W.tether and W.comes_from == 3 and not W.sooner: W.pan = True

    def leaves():
        """out of the car, with its Bluetooth"""
        W.on_car = 0; W.pan = False; back, W.comes_back = W.comes_back, False; lets_go(); W.comes_back = back; notice()

    def comes():
        near()
        if W.linked: return
        if W.record: event(1)
        elif W.looks_again: at(W.looks_again, lambda: W.record and not W.linked and event(1))

    def notice():
        """as BT.exe packs it: address, name, what the phone is connected for, and more that is of no use here"""
        text = lambda s: struct.pack("<I", len(s) + 1) + (s + "\0").encode("utf-16le")
        if W.told_of: W.replies.append(struct.pack("<IIHII", 0x1140, 0, 0, 5, 5) + (text("001122334455") + text("Somebody's phone") if W.on_car else text("") + text("")) + struct.pack("<II", 0x0B if W.on_car else 0, 0x0F) + b"\0" * 260)
    W.notice = staticmethod(notice)

    def call_sound(state, why=0):
        """a call's sound over Bluetooth comes or goes: state, reason, the phone's address, two numbers more"""
        assert W.sound_told; s = "001122334455\0"; W.replies.append(struct.pack("<IIHIII", 0x1141, 0, 0, state, why, len(s)) + s.encode("utf-16le") + struct.pack("<II", 1, 0))
    W.call_sound = staticmethod(call_sound)

    def lets_go(back=5000):
        if not W.linked: return
        W.linked = False; event(4)
        if W.comes_back: at(back, comes)

    def hears(t, body):
        f = dict(unpb(body)) if t != 9 else {}
        W.tells.append((t, f))
        if t == 1:
            W.listens = (f[1].decode(), f[2])
            at(20, lambda: say(7, pb((1, f[1]), (2, f[2]), (3, 0)))); at(40, lambda: say(2, b""))
        elif t == 3:
            mac = f[3].decode() if 3 in f else ""; W.bssids.append(mac); there = W.mode == 2 and clock() >= W.on_at + 2000      # "": it was told none
            assert f[4] == 8 and mac == mac.upper() and len(mac) in (0, 17), f

            def status(s):
                W.statuses.append(s); say(6, pb((1, s))); W.devices = int(s == 0)
                if s: at(300, lets_go)
                elif W.connects and W.listens[0] == (W.stick or W.pan and W.pan_ip): at(200, connect)      # any other address: the module drops it
            if not W.wifi: at(200, lambda: status(-10))
            elif (f[1], f[2]) != (W.name, W.key): at(5000, lambda: status(-3))
            elif there and mac == W.radio: at(3000, lambda: status(0))
            elif there and not mac and W.omits: at(3000, lambda: status(0))
            elif there and mac and W.corrects and W.band: at(10000, lambda: status(0))     # it has looked around after 7 s, and has seen the name with another address
            else: at(36000, lambda: status(-11))
        elif t == 9: W.pings += 1

    def connect(): W.tcp += 1; W.arrives()
    W.arrives = staticmethod(lambda: None)
    W.near, W.leaves, W.pan_up = staticmethod(near), staticmethod(leaves), staticmethod(pan_up)
    W.comes, W.lets_go, W.at, W.say = staticmethod(comes), staticmethod(lets_go), staticmethod(at), staticmethod(say)

    def ping():
        if W.linked: say(8, pb((1, 1766800000000 + int(clock())))); at(1000, ping)

    # ---- the module ----
    def reply(command, data, kind=4):
        W.replies.append(struct.pack("<IIH", 0x100A, 0, 0) + struct.pack("<7I", 0, command, 0, 0, kind, len(data), 0)[:24] + data)

    def telematics(command, op, n, p):
        if W.ignores: return
        if command == 0x400 and op == 2:
            v = u32(p); W.state_sets.append(v); assert n == 4 and v in (1, 2)

            def done(): W.on_at = clock() if v == 2 and W.mode != 2 else W.on_at; W.mode = v; reply(0x400, struct.pack("<I", v))
            at(W.mode_takes, done)
        elif command == 0x400: at(12, lambda: reply(0x400, struct.pack("<I", W.mode)))
        elif command == 0x401:
            v = u32(p); W.band_sets.append(v); assert (op, n) == (2, 4) and v in (0, 1) and W.mode == 2

            def gone(): W.mode = 0                       # the radio begins anew
            def there(): W.mode, W.on_at, W.band = 2, clock(), v; reply(0x401, struct.pack("<I", v))
            if W.band_works: at(300, gone); at(1500, there)
            else: at(300, lambda: reply(0x401, b"", 0xE0))
        elif command == 0x40B: at(12, lambda: reply(0x40B, struct.pack("<I33s65sxxII", 1, W.name, W.key, W.devices, W.band)))
        elif command == 0x30F:
            if op == 2:
                v = u32(p); W.from_sets.append(v); assert n == 4 and (v, W.comes_from) in ((3, 1), (1, 3)), (n, v, W.comes_from)
                assert v == 1 or W.mode == 2, "with 1 the car may be online over Wi-Fi (seen in a car): only when the hotspot has ended that anyway"
                W.comes_from = v
                if v == 3: at(1500, pan_up)
                if v == 3 and W.blinks: at(1000, lambda: setattr(W, "mode", 1)); W.blinks > 0 and at(1000 + W.blinks, lambda: (setattr(W, "mode", 2), setattr(W, "on_at", clock())))
                else: W.pan = False
            at(12, lambda: reply(0x30F, struct.pack("<I", W.comes_from)))
        else: raise AssertionError(hex(command))
    W.on_at = -1e9

    # ---- its diagnostic connection ----
    def frame(t, b): M.out += b"\x02\xfd" + struct.pack(">HI", t, len(b)) + b

    def module_hears(d):
        M.got += d
        while len(M.got) >= 8 and len(M.got) >= 8 + struct.unpack(">I", M.got[4:8])[0]:
            n = struct.unpack(">I", M.got[4:8])[0]; t = struct.unpack(">H", M.got[2:4])[0]; assert M.got[:2] == b"\x02\xfd"; b, M.got = M.got[8:8 + n], M.got[8 + n:]
            if t == 5: M.entered += 1; assert b[:3] == b"\x0e\x80\0" and n == 11; M.code is not None and frame(6, b"\x0e\x80" + struct.pack(">HB", M.module, M.code) + b"\0" * 4); continue
            if t == 8: M.reads += 1; continue
            if t != 0x8001 or n != 7 or b[4] != 0x22: M.bad.append((t, b)); continue     # nothing but reading
            source, to, _, number = struct.unpack(">HHBH", b); M.asked.append(number); assert source == 0xE80
            if to != M.module: frame(0x8003, struct.pack(">HHB", to, source, 3)); continue
            if M.silent_from is not None and len(M.asked) > M.silent_from: continue
            if number in M.hang_at: M.open = False; return
            frame(0x8002, struct.pack(">HHB", to, source, 0))
            if len(M.asked) % 97 == 0: frame(7, b"")
            if len(M.asked) % 61 == 0: frame(0x8001, struct.pack(">HHBBB", to, source, 0x7F, 0x22, 0x78))
            v = M.values.get(number)
            if len(M.asked) == M.tool_at: frame(0x8001, struct.pack(">HH", 0xE80, 0x1201) + b"\x22\xf1\x90")
            elif len(M.asked) % 71 == 0: frame(0x8001, struct.pack(">HHBBB", to, source, 0x7F, 0x22, 0x21))      # busy: the same once more
            elif v is None: frame(0x8001, struct.pack(">HHBBB", to, source, 0x7F, 0x22, M.refuses))
            else: frame(0x8001, struct.pack(">HHBH", to, source, 0x62, number) + v)

    def module(n):
        if n == "GetTcpTable":
            rows = [(5, 0x012212C6, 1, 0x012012C6, 0x5834)] * (M.cars + M.open) + [(5, 1, 2, 0x012012C6, 80), (2, 0, 3, 0, 0)]
            w32(arg(0), len(rows), *[x for r in rows for x in r]); return 0
        if n == "socket": W.socket += 1; return W.socket
        if n == "ioctlsocket" or n == "setsockopt": return 0
        if n == "connect":
            fam, port, *ip = struct.unpack(">HH4B", uc().mem_read(arg(1), 8)); assert (port, ip) == (13400, [198, 18, 32, 1]) and (False, 6, 13400) in W.rules, (port, ip, W.rules)
            assert not M.open; M.sock, M.open, M.out, M.got = arg(0), not M.refused, b"", b""; g["Air"].error = 10035
            if M.alone and M.open:
                M.cars = 0
                if M.comes_back: at(700, lambda: setattr(M, "cars", 1))
            return 0xFFFFFFFF
        if n == "getsockopt": w32(arg(3), 0 if M.open else 10061); return 0
        if n == "select":
            rd, wr, bad, tv = arg(1), arg(2), arg(3), arg(4)

            def end():
                if wr or M.out or not M.open: w32(bad, 0); return 1
                return 0
            g["pause"]("select", clock() + u32(tv) * 1000 + u32(tv + 4) // 1000, lambda: wr or M.out or not M.open, end); return "waits"
        if n == "recv":
            assert arg(0) == M.sock
            if not M.out: return 0
            k = min(arg(2), len(M.out), g["rnd"].choice((1, 7, 300, 2048))); d, M.out = M.out[:k], M.out[k:]; uc().mem_write(arg(1), d); return k
        if n == "send":
            assert arg(0) == M.sock
            if not M.open: g["Air"].error = 10054; return 0xFFFFFFFF
            k = min(arg(2), g["rnd"].choice((3, 100))); module_hears(bytes(uc().mem_read(arg(1), k))); return k
        if n == "closesocket": M.open = False; return 0
        return None

    def time():
        for x in [x for x in W.due if x[0] <= clock()]: W.due.remove(x); x[1]()
    W.time = staticmethod(time)
    W.soon = staticmethod(lambda: [x[0] for x in W.due if x[0] > clock()])

    def on(n):
        """None: not one of these; else what it returns; "waits": the thread has been put to sleep"""
        if W.crash_at and n.startswith(W.crash_at): raise Crash(n)
        if n.startswith("?SubscribeConnectDeviceStatus@IPI_BT"):
            W.asks_told += 1
            if W.asks_told <= W.bt_up: return 4          # BT.exe is not there yet
            W.told_of = True; at(5, notice); return 0
        if n.startswith("?UnsubscribeConnectDeviceStatus@IPI_BT"): W.told_of = False; return 0
        if n.startswith("?RequestGetBluetoothInfo@IPI_BT"):
            W.car_asked.append(clock())
            if W.asks_told <= W.bt_up: return 4
            text = lambda s: struct.pack("<I", len(s) + 1) + (s + "\0").encode("utf-16le")      # as IPILib packs it: how it went, on or off, the car's name, its address
            at(8, lambda: W.replies.append(struct.pack("<IIHII", 0x114D, 0, 0, 0, 1) + text("My car") + text(W.car_text if W.car_text is not None else W.car_mac.hex().upper() if clock() >= W.car_from else ""))); return 0
        if n.startswith("?SubscribeSCOConnectStatus@IPI_BT"): W.sound_told = True; return 0
        if n.startswith("?UnsubscribeSCOConnectStatus@IPI_BT"): W.sound_told = False; return 0
        if n == "BT_Startup": W.not_ready -= 1; return 14 if W.not_ready >= 0 else 0
        if n == "BTRF_RegisterUser":
            if W.callback: assert not W.nudge_cb; W.nudge_cb = arg(0); w32(arg(1), 0x12); return 0
            W.callback = arg(0); w32(arg(1), 0x11); return 0
        if n == "XCBM_GetConnections":
            assert W.callback; 
            two = [W.phone_mac[::-1]] * W.on_car + [b"\x99" * 6] * bool(W.on_car and W.second); W.second and W.polls.append(1)
            uc().mem_write(arg(0), b"".join(two[::-1] if len(W.polls) % 2 == 0 else two)); w32(arg(1), len(two)); return 0
        if n == "XCBM_GetLocalAddress": uc().mem_write(arg(0), W.car_mac[::-1]); return 0
        if n == "BTDDB_AddDevice": assert bytes(uc().mem_read(arg(0), 6)) == W.phone_mac[::-1] and arg(1) == 0; w32(arg(2), 0x77); return 129
        if n == "BTRF_ConnectToProfile":
            assert [arg(i) for i in (0, 1, 2, 4, 8, 9, 10, 11)] == [0x12, 18, 0, 0x77, 2011, 0, 18, 0] and bytes(uc().mem_read(arg(3), 16)).hex() == "0000111200001000800000805f9b34fb" and all(wstr(arg(i)) == "" for i in (5, 6, 7))
            W.nudged.append(clock()); w32(arg(12), 0x34)

            def there(): a = alloc(0x40); w32(a, 2); g["later"](W.nudge_cb, a)
            at(400, there); at(1500, lambda: W.record and not W.linked and not W.deaf and event(1)); return 2
        if n == "SDPCreateRecord":
            assert W.record is None, "a second record"
            if not W.pieces_work: return 5
            W.pieces = {}; w32(arg(0), 0x10001); return 0
        if n == "SDPAddAttribute": assert arg(0) == 0x10001; W.pieces[arg(1) & 0xFFFF] = bytes(uc().mem_read(arg(2), arg(1) >> 16)); return 0
        if n == "SDPCommitRecord":
            u = "4de17a0052cb11e6bdf40800200c9a66"
            assert arg(0) == 0x10001 and {k: v.hex() for k, v in W.pieces.items()} == {1: "35111c" + u, 4: "350c35031901003505190003080%d" % W.channel, 5: "3503191002", 0x100: "2515" + b"Android Auto Wireless".hex()}, W.pieces
            W.record = (u, "Android Auto Wireless"); W.shown_at.append(clock()); return 0
        if n == "SDPDeleteRecord" and W.left_behind and arg(0) == W.left_behind: assert W.record is None and W.callback; W.taken_away.append(arg(0)); W.left_behind = None; return 0
        if n == "BTRF_DeregisterService": assert (arg(0), arg(1)) == (0x11, W.channel) and not W.linked and not W.record, (arg(0), arg(1), W.linked, W.record); W.signed_off.append("service"); return 0
        if n == "BTRF_DeregisterUser": W.signed_off.append(arg(0)); return 0
        if n == "SDPDeleteRecord":
            assert arg(0) == 0x10001 and W.record
            if W.stays: return 13
            W.record = None; W.taken_back += 1; return 0
        if n == "BTRF_RegisterServerChannelEx":
            assert [arg(i) for i in range(4)] == [0x11, 0x7DB, 0, 0] and (arg(6), arg(7)) == (0x12, 8) and u32(arg(4)) == 0; w32(arg(4), W.channel); w32(arg(5), 0x33); return 0
        if n == "BTRF_AddServiceRecord": assert (arg(0), arg(1), arg(2)) == (0x12, 0, 3); assert W.record is None; W.shown_at.append(clock()); W.record = (bytes(uc().mem_read(arg(3), 16)).hex(), wstr(arg(4))); wstr(arg(5)); wstr(arg(6)); w32(arg(8), 0x44); return 0
        if n == "BTRF_AcceptChannel": assert arg(0) == 0x33; W.accepted += 1; W.linked = True; W.sent = b""; at(5, lambda: event(2)); at(1000, ping); return 2
        if n == "BTRF_RejectChannel": assert arg(0) == 0x33; W.rejected += 1; return 0
        if n == "BTRF_CloseChannel" and arg(0) == 0x34: W.nudged.append("closed"); return 0
        if n.startswith("?RequestDataProfileConnect@IPI_BT"): assert arg(0) == 2; W.pan_asks.append(clock()); at(1500, pan_up); W.answers_pan and at(1600, lambda: W.replies.append(struct.pack("<IIHI", 0x114A, 0, 0, 0 if W.pan else 2))); return 0
        if n == "BTRF_CloseChannel": W.closed += 1; W.linked and lets_go(); return 0
        if n == "BTRF_CreditFlowEnabled": return 1
        if n == "BTRF_AdvanceCredit": W.credits += arg(1); return 0
        if n == "BTRF_SendData":
            assert arg(0) == 0x33 and arg(2) <= 0x7DB
            if not W.linked: return 7
            W.sent += bytes(uc().mem_read(arg(1), arg(2)))
            while len(W.sent) >= 4 and len(W.sent) >= 4 + struct.unpack(">H", W.sent[:2])[0]:
                k, t = struct.unpack(">HH", W.sent[:4]); b, W.sent = W.sent[4:4 + k], W.sent[4 + k:]; hears(t, b)
            return 2
        if n == "TerminateProcess":
            assert arg(0) == 66; W.ended = True; g["pause"]("the end", 1e18)
            for t in g["threads"]: t.wake, t.on = 1e18, None
            return "waits"
        if n.startswith("?GetInstance@IPI_ExternalInterface"): return 0
        if n.startswith("??_FIPI_ExternalInterface"): w32(arg(0) + 4, 0xABC); return 0
        if n.startswith("??0NProcMsgReceiver"): return arg(0)
        if n.startswith("?Create@NProcMsgReceiver"): assert wstr(arg(1)) == "ipi_server_ABC" and arg(3) == 1; W.size = arg(2); return 1
        if n.startswith("?ReceiveMsg@NProcMsgReceiver"):
            to, room, got = arg(1), arg(2), arg(3); ms = arg(4)

            def end():
                if not W.replies: return 3
                m = W.replies.pop(0); assert len(m) <= room; uc().mem_write(to, m); w32(got, len(m)); return 0
            g["pause"]("a message", clock() + ms, lambda: bool(W.replies), end); return "waits"
        if n.startswith("?RequestTelematicsCommand"): assert arg(2) == arg(3) == 0; telematics(arg(1), arg(4), arg(5), arg(6)); return 0
        if n == "??0APS_SystemSetting@@QAA@XZ": uc().mem_write(arg(0), b"\x5a" * 0xA0); W.setting = arg(0); return arg(0)
        if n.startswith("?GetWiFiFrequencyBand@"): assert arg(0) == W.setting; return W.may
        if n == "??1APS_SystemSetting@@UAA@XZ": assert arg(0) == W.setting; W.setting = None; return 0
        if n.startswith("??0NString@@QAA@PB_W"): w32(arg(0), arg(1)); return arg(0)
        if n.startswith("?RequestActivateQtApplication"):
            assert wstr(u32(arg(0))) == "0x000000DA" and arg(1) == 0; W.activated.append(clock())
            if W.view_opens and g["STORY"] not in ("160", "170"): at(5000, W.view_starts)
            return 0
        if n == "CreateFileMappingW" and arg(5) and wstr(arg(5)) == "AAProdigy_together":
            if W.absent: g["last_error"] = 0; h = g["handle"](None); g["maps"][h] = 0; return h      # no service has made it: what the app opens to look goes again as it is closed
            g["last_error"] = 183 if "together" in g["shared"] else 0
            if "together" not in g["shared"]: g["shared"]["together"] = alloc(arg(4))
            assert arg(0) == 0xFFFFFFFF and arg(2) == 4 and arg(4) == 196; h = g["handle"](None); g["maps"][h] = g["shared"]["together"]; return h
        if n == "MapViewOfFile" and g["maps"].get(arg(0)) == g["shared"].get("together", -1): assert arg(1) == 6; return g["maps"][arg(0)]
        if n == "FwpmFilterAdd0":
            a, c = arg(1), u32(arg(1) + 84); proto, port = u32(c + 24), u32(c + 28 + 24)
            layer, field = bytes(uc().mem_read(a + 40, 4)).hex(), bytes(uc().mem_read(c + 28, 4)).hex()
            if (proto, port) == (6, 5277): return None
            assert (u32(a + 24), u32(a + 80), u32(a + 88)) == (8, 2, 0x1002) and (u32(c + 20), u32(c + 28 + 20)) == (1, 2)
            incoming = layer == "e79fcde1"; assert incoming or layer == "d1578dc3", layer; ours = field == "afa11b0c"; assert ours or field == "4d605ac3" and not incoming, field
            if ours and not incoming: incoming = "out"
            W.rules.append((incoming, proto, port)); w32(arg(3), 10, 0); return 0
        if n == "CreateIpForwardEntry":
            r = struct.unpack("<14I", uc().mem_read(arg(0), 56))
            if r[9] < 50: return 87                      # below the network's own
            if any(x[:4] == r[:4] for x in W.routes): return 5010
            W.routes.append(r); return 0
        if n == "DeleteIpForwardEntry": r = struct.unpack("<14I", uc().mem_read(arg(0), 56)); W.routes.remove(r); return 0
        if n == "IcmpSendEcho" and not arg(4):
            if W.echo and W.mode == 2 and (W.routes or W.pan and W.manager): w32(arg(5), arg(1), 0); return 1
            return 0
        if n == "GetAdaptersInfo" and (g["STORY"] != "7") and g["STORY"] in g["COMES"]:
            has = [("a radio", "0.0.0.0", "0.0.0.0", 0, "", 5), ("the car's own", "198.18.34.1", *(("198.18.32.1", 1, "198.18.32.1") if g["STORY"] in ("163", "171") else ("0.0.0.0", 0, "")), 6)]
            if W.pan: has.append(("BTCENDIS1 of the unit", W.pan_ip, "0.0.0.0", 1, "10.72.9.1", 7))      # CE leaves the gateway out at times
            if W.stick: has.append(("a stick", W.stick, "192.168.8.1", 1, "192.168.8.1", 8))
            a = arg(0); assert u32(arg(1)) >= 0x280 * len(has); uc().mem_write(a, b"\0" * 0x280 * len(has))
            for i, (text, ip, gate, given, giver, index) in enumerate(has):
                x = a + 0x280 * i; w32(x, x + 0x280 if i + 1 < len(has) else 0); w32(x + 0x19C, index, 71, given)
                for o, t in ((0x10C, text), (0x1B0, ip), (0x1D8, gate), (0x200, giver)): uc().mem_write(x + o, t.encode())
            return 0
        if n == "GetIpForwardTable":
            row = lambda to, mask, by, index, metric: (to, mask, 0, by, index, 4, 3, 0, 0, metric, 0, 0, 0, 0)
            rows = [row(0, 0, 0x012012C6, 6, 100)] + [row(0, 0, 0x0109480A, 7, 20)] * W.pan + [row(0, 0, 0x0108A8C0, 8, 30)] * bool(W.stick) + W.routes + [row(0x37A8C0, 0xF0FFFFFF, 0x012012C6, 6, 1)] * (W.pan and W.manager)
            assert u32(arg(1)) >= 4 + 56 * len(rows); w32(arg(0), len(rows), *[x for r in rows for x in r]); return 0
        # connections from others (the app)
        if n == "socket" and g["STORY"] in ("160", "170"): W.socket += 1; return W.socket
        if n == "bind":
            fam, port, ip = struct.unpack(">HHI", uc().mem_read(arg(1), 8)); assert fam == 0x200 and ip == 0
            W.ear, W.ear_port = arg(0), port
            return 0
        if n == "setsockopt" and g["STORY"] in ("160", "170") and not W.listening: W.options.append((arg(1), arg(2), u32(arg(3)))); return 0
        if n == "listen": assert arg(0) == W.ear; W.listening = True; return 0
        if n == "accept":
            if not W.waiting or (True, 6, W.ear_port) not in W.rules: g["Air"].error = 10035; return 0xFFFFFFFF
            ip, phone = W.waiting.pop(0); uc().mem_write(arg(1), struct.pack(">HH4B", 0x200, 40000, *map(int, ip.split(".")))); W.socket += 1; W.guests = W.socket
            if phone: g["Air"].phone, g["Air"].open, g["Air"].ok = phone, True, True
            return W.socket
        if n == "closesocket" and g["STORY"] in ("160", "170") and arg(0) != W.guests: return 0
        return None
    return on

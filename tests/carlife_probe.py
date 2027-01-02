#!/usr/bin/env python3
"""CarLife+ 车机端（HU）探测脚本 —— 在 PC 上验证手机端 CarWith / Car+ / 官方 CarLife+ 的无线连接。

用法（PC 连上手机热点后运行）：
    python tests/carlife_probe.py                 # 自动找开 7240 的设备并连接
    python tests/carlife_probe.py --host 192.168.43.1
    python tests/carlife_probe.py --nonce time     # 真 CarLife 系手机（部分 CarWith）用时间串
    python tests/carlife_probe.py --nonce auto     # 先 hex 后 time 自动重试（默认）
    python tests/carlife_probe.py --tap 640,360    # 握手后点一下屏幕中央

产出在 --out 目录（默认 ./carlife-out）：
    carlife.h264   视频码流（解密后，可直接 ffplay 播放）
    media.pcm      MEDIA 通道 PCM（S16LE）
    tts.bin        TTS 通道原始负载
    probe.log      全过程日志

协议参考：taksssss/carone（GPL-3.0）与 QPlay 的 CarLife+ 车机端实现。
"""
import argparse, base64, os, socket, struct, sys, threading, time
from concurrent.futures import ThreadPoolExecutor

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import padding as apad, rsa
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

PORTS = {"CMD": 7240, "VIDEO": 8240, "MEDIA": 9240, "TTS": 9241, "VR": 9242, "TOUCH": 9340, "DATA": 9440}
HDR8 = {"CMD", "TOUCH", "DATA"}
CH_ORDER = ["CMD", "VIDEO", "MEDIA", "TTS", "VR", "TOUCH", "DATA"]

# ---- CMD 消息号 ----
HELLO = 0x18001
RECEIVER_INFO = 0x18003
CHANNEL_INFO = 0x18027
MD_INFO_ACK = 0x18048
PROOF_RESULT = 0x1804A
CAPABILITY = 0x18052
MODULE_CONTROL = 0x18028
RSA_KEY = 0x1806B
SEED_ACK = 0x1806D
ENCRYPT_READY = 0x18007
VIDEO_ACK = 0x18009
MSG_VIDEO_CHUNK = 0x20001
MSG_AUDIO_FORMAT = 0x30001
MSG_AUDIO_PCM = 0x30006
TOUCH_DOWN, TOUCH_UP, TOUCH_MOVE = 0x68002, 0x68003, 0x68004

RX_NAMES = {
    0x10002: "version", 0x10004: "MD_INFO", 0x10008: "VIDEO_INIT_DONE", 0x10049: "phone proof",
    0x1004B: "authenResult", 0x10051: "encrypt ready", 0x1006A: "RSA request", 0x1006C: "encrypted seed",
    0x1006E: "MD_ENCRYPT_READY", 0x10018: "handshake intermediate", 0x1001B: "heartbeat", 0x10022: "keepalive",
    0x10026: "MD channel status", 0x10031: "status", 0x10035: "media info", 0x10036: "progress",
}

_stop = False


def now_ms():
    return int(time.monotonic() * 1000)


def is_annexb(b):
    return b[:3] == b"\x00\x00\x01" or b[:4] == b"\x00\x00\x00\x01"


def varint(n):
    out = bytearray()
    n &= 0xFFFFFFFFFFFFFFFF
    while True:
        if n < 0x80:
            out.append(n)
            return bytes(out)
        out.append((n & 0x7F) | 0x80)
        n >>= 7


def tag(field, wire):
    return varint((field << 3) | wire)


def pb_str(field, s):
    b = s.encode("utf-8")
    return tag(field, 2) + varint(len(b)) + b


def pb_u32(field, v):
    return tag(field, 0) + varint(v)


def pb_parse(b):
    """极简 protobuf 解析 -> [(field, wire, value)]，解析失败返回 None。"""
    out, i = [], 0
    try:
        while i < len(b):
            t = 0
            sh = 0
            while True:
                x = b[i]; i += 1
                t |= (x & 0x7F) << sh
                if not (x & 0x80):
                    break
                sh += 7
                if sh > 70:
                    return None
            field, wire = t >> 3, t & 7
            if field == 0:
                return None
            if wire == 0:
                v, sh = 0, 0
                while True:
                    x = b[i]; i += 1
                    v |= (x & 0x7F) << sh
                    if not (x & 0x80):
                        break
                    sh += 7
                out.append((field, wire, v))
            elif wire == 2:
                ln, sh = 0, 0
                while True:
                    x = b[i]; i += 1
                    ln |= (x & 0x7F) << sh
                    if not (x & 0x80):
                        break
                    sh += 7
                out.append((field, wire, b[i:i + ln]))
                i += ln
            elif wire == 1:
                out.append((field, wire, b[i:i + 8])); i += 8
            elif wire == 5:
                out.append((field, wire, b[i:i + 4])); i += 4
            else:
                return None
    except (IndexError, ValueError):
        return None
    return out


def pb_first_str(b, field):
    for f, w, v in pb_parse(b) or []:
        if f == field and w == 2:
            return v
    return None


# ---- AES/ECB ----
def _ecb_dec_raw(key, data):
    d = Cipher(algorithms.AES(key), modes.ECB()).decryptor()
    return d.update(data) + d.finalize()


def _ecb_enc(key, data):
    e = Cipher(algorithms.AES(key), modes.ECB()).encryptor()
    return e.update(data) + e.finalize()


def aes_enc_pkcs7(key, data):
    n = 16 - (len(data) % 16)
    return _ecb_enc(key, data + bytes([n]) * n)


def aes_dec_pkcs7(key, data):
    if len(data) == 0 or len(data) % 16:
        raise ValueError("not block aligned")
    p = _ecb_dec_raw(key, data)
    n = p[-1]
    if n < 1 or n > 16 or p[-n:] != bytes([n]) * n:
        raise ValueError("bad padding")
    return p[:-n]


def normalize_key(raw):
    """手机 0x1006c 解出的内容密钥可能是裸字节，也可能是 ASCII hex / base64 文本。"""
    if raw is None:
        return None
    try:
        s = raw.decode("ascii").strip()
    except UnicodeDecodeError:
        s = ""
    if s and len(s) in (32, 48, 64) and all(c in "0123456789abcdefABCDEF" for c in s):
        return bytes.fromhex(s)
    if s and len(s) in (24, 32, 44, 64):
        try:
            b = base64.b64decode(s, validate=True)
            if len(b) in (16, 24, 32):
                return b
        except Exception:
            pass
    if len(raw) in (16, 24, 32):
        return raw
    return raw[:16] if len(raw) >= 16 else None


class Probe:
    def __init__(self, a):
        self.a = a
        self.out = a.out
        os.makedirs(self.out, exist_ok=True)
        self.logf = open(os.path.join(self.out, "probe.log"), "a", encoding="utf-8")
        self.verbose = not a.quiet
        self.sock = {}
        self.lock = threading.Lock()
        self.aes_key = None
        self.encrypted = False
        self.rsa = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        self.nonce_mode = a.nonce
        self.nonce_used = None
        self.video_crypto = 0
        self.video_f = None
        self.media_f = None
        self.tts_f = None
        self.handshake_done = threading.Event()
        self.first_rx = threading.Event()
        self.first_video = threading.Event()
        self.done = threading.Event()
        self.result = None
        self.video_len = 0
        self.video_chunks = 0
        self.audio_len = 0
        self.tts_len = 0
        self.msgs_seen = {}
        self.video_fmt = None
        self.refused_printed = False
        self.tapped = False
        self.started = time.time()
        self.enc_ready = False
        self.video_sent = False
        self.auth_passed = False
        self.closed = False

    def log(self, s):
        line = "[%6.2f] %s" % (time.time() - self.started, s)
        print(line, flush=True)
        if not self.closed and self.logf:
            try:
                self.logf.write(line + "\n"); self.logf.flush()
            except ValueError:
                pass

    # ---- 建链 ----
    def port(self, ch):
        return PORTS[ch] + self.a.offset

    def connect(self, host):
        for ch in CH_ORDER:
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            s.settimeout(3.0)
            try:
                s.connect((host, self.port(ch)))
                s.settimeout(None)
            except OSError as e:
                self.log("  x %s:%d 连接失败: %s" % (ch, self.port(ch), e))
                s.close()
                self.close_all()
                return False
            self.sock[ch] = s
            self.log("  ok %s:%d" % (ch, self.port(ch)))
        return True

    def close_all(self):
        for s in list(self.sock.values()):
            try:
                s.close()
            except OSError:
                pass
        self.sock.clear()

    # ---- 帧 ----
    def recv_exact(self, s, n):
        buf = bytearray()
        while len(buf) < n:
            try:
                p = s.recv(n - len(buf))
            except OSError:
                return None
            if not p:
                return None
            buf += p
        return bytes(buf)

    def read_frame(self, ch):
        s = self.sock[ch]
        hs = 8 if ch in HDR8 else 12
        h = self.recv_exact(s, hs)
        if h is None:
            return None
        if hs == 8:
            ln, rsv, msgid = struct.unpack(">HHI", h)
        else:
            ln, ts, msgid = struct.unpack(">III", h)
        body = self.recv_exact(s, ln) if ln else b""
        if body is None:
            return None
        return msgid, body

    def send(self, ch, msgid, body=b"", encrypt=False):
        s = self.sock.get(ch)
        if not s:
            return False
        if encrypt and self.encrypted and self.aes_key:
            body = aes_enc_pkcs7(self.aes_key, body)
        if ch in HDR8:
            hdr = struct.pack(">HHI", len(body), 0, msgid & 0xFFFFFFFF)
        else:
            hdr = struct.pack(">III", len(body), int(time.time()) & 0xFFFFFFFF, msgid & 0xFFFFFFFF)
        with self.lock:
            try:
                s.sendall(hdr + body)
                return True
            except OSError as e:
                self.log("  ! send %s 0x%x failed: %s" % (ch, msgid, e))
                return False

    def reply(self, msgid, body, what=""):
        ok = self.send("CMD", msgid, body, encrypt=self.encrypted)
        self.log("  TX 0x%x %s (%dB%s)" % (msgid, what, len(body), " 密文" if self.encrypted else ""))
        return ok

    # ---- 解密 ----
    def cmd_plain(self, body):
        if not self.encrypted or not self.aes_key or not body or len(body) % 16:
            return body
        try:
            return aes_dec_pkcs7(self.aes_key, body)
        except Exception:
            return body

    # ---- 握手 ----
    def start_handshake(self):
        self.log("-> 0x18001 hello")
        if not self.send("CMD", HELLO, pb_u32(1, 4) + pb_u32(2, 0)):
            return False
        threading.Thread(target=self.cmd_watchdog, daemon=True).start()
        return True

    def cmd_watchdog(self):
        t0 = time.time()
        while not self.handshake_done.is_set() and not _stop:
            if time.time() - t0 > 15:
                if not self.done.is_set() and self.result is None:
                    ids = sorted(self.msgs_seen.get("CMD", set()))
                    self.log("!! 15 秒内握手未完成；已收到的 CMD 消息: %s" % " ".join("0x%x" % x for x in ids))
                    self.result = "timeout"
                    self.done.set()
                return
            time.sleep(0.2)

    def on_cmd(self, msgid, body):
        self.first_rx.set()
        self.msgs_seen.setdefault("CMD", set()).add(msgid)
        name = RX_NAMES.get(msgid, "?")
        plain = self.cmd_plain(body)
        head = plain[:40].hex()
        self.log("  RX 0x%x [%s] %dB 明文头=%s" % (msgid, name, len(body), head))

        if msgid in (0x10002, 0x10018, 0x1001B, 0x10022, 0x10031, 0x10051, 0x10035, 0x10036):
            return

        if msgid == 0x10026:
            mods = []
            for f, w, v in pb_parse(plain) or []:
                if f == 2 and w == 2:
                    e = {ff: vv for ff, ww, vv in (pb_parse(v) or []) if ww == 0}
                    mods.append((e.get(1), e.get(2)))
            self.log("     MD 模块状态: %s" % mods)
            off = [m for m, st in mods if st == 0 and m != 3]
            if off and not self.a.no_modules:
                ctrl = pb_u32(1, len(off)) + b"".join(
                    tag(2, 2) + varint(len(sub)) + sub
                    for sub in (pb_u32(1, m) + pb_u32(2, 1) for m in off))
                self.reply(MODULE_CONTROL, ctrl, "打开模块 %s" % off)
            return

        if msgid == 0x1004B:
            passed = any(f == 1 and w == 0 and v == 1 for f, w, v in (pb_parse(plain) or []))
            self.log("     authenResult = %s (nonce=%s)" % ("PASSED" if passed else "REFUSED", self.nonce_used))
            if not passed:
                self.result = "refused"
                self.done.set()
                return
            self.auth_passed = True
            if not self.video_sent:
                # 关内容加密时对端跳过 0x1006a/0x1006c/0x1006e，这里补发 0x18007
                self.log("     对端未进入加密握手，补发 0x18007")
                self.send_video_format()
            self.log("     手机授权已通过，等手机发 0x10008（VIDEO_INIT_DONE）启动视频…")
            return

        if msgid == 0x10004:  # MD_INFO
            nonce = self.make_nonce(self.nonce_mode)
            self.nonce_used = nonce
            self.reply(MD_INFO_ACK, pb_str(1, nonce), "MD_INFO ack nonce=%s" % nonce)
            return

        if msgid == 0x10049:  # proof
            self.reply(PROOF_RESULT, pb_u32(1, 1), "proof PASSED")
            self.reply(RECEIVER_INFO, self.device_info(), "device info")
            self.reply(CHANNEL_INFO, self.channel_info(), "channel info")
            self.reply(CAPABILITY, self.feature_config(), "capability")
            return

        if msgid == 0x1006A:  # RSA request
            pub = self.rsa.public_key().public_bytes(
                serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
            self.reply(RSA_KEY, pb_str(1, base64.b64encode(pub).decode("ascii")), "RSA public key")
            return

        if msgid == 0x1006C:  # encrypted seed
            ct = pb_first_str(body, 1)
            if ct is None or len(ct) != 256:
                ct = body
                if len(ct) != 256:
                    try:
                        ct = base64.b64decode(ct)
                    except Exception:
                        pass
            try:
                seed = self.rsa.decrypt(ct, apad.PKCS1v15())
            except Exception as e:
                self.log("  ! RSA 解密失败: %s" % e)
                self.reply(SEED_ACK, b"", "seed ack（无密钥）")
                return
            key = normalize_key(seed)
            self.aes_key = key
            self.encrypted = key is not None
            self.log("     内容密钥: %s (%d 字节)" % (key.hex() if key else "无", len(key) if key else 0))
            self.reply(SEED_ACK, b"", "seed ack")
            return

        if msgid == 0x1006E:  # encrypt ready -> send 0x18007
            self.enc_ready = True
            self.send_video_format()
            return

        if msgid == 0x10008:  # VIDEO_INIT_DONE
            fmt = {f: v for f, w, v in (pb_parse(plain) or []) if w == 0}
            w, h, fps = fmt.get(1, 0), fmt.get(2, 0), fmt.get(3, 0)
            self.video_fmt = (w, h, fps)
            self.log("     手机编码格式: %dx%d@%d" % (w, h, fps))
            self.reply(VIDEO_ACK, b"", "VIDEO_ACK")
            self.handshake_done.set()
            self.log("★ 握手完成，等视频流")
            return

        self.log("     (未处理的消息，不回)")

    def make_nonce(self, mode):
        if mode == "time":
            return "2.0;" + time.strftime("%Y-%m-%d-%H-%M-%S", time.localtime())
        return "2.0;" + os.urandom(16).hex()

    def send_video_format(self):
        if self.video_sent:
            return
        self.video_sent = True
        w, h, fps = self.a.width, self.a.height, self.a.fps
        fmt = pb_u32(1, w) + pb_u32(2, h) + pb_u32(3, fps)
        self.log("     0x18007 明文 %s -> %dx%d@%d" % (fmt.hex(), w, h, fps))
        self.reply(ENCRYPT_READY, fmt, "encrypt ready + video %dx%d@%d" % (w, h, fps))

    def device_info(self):
        return (pb_str(1, "Android") + pb_str(4, "Baidu") + pb_str(14, "AAProdigy") +
                pb_str(20, "37") + pb_u32(21, 37) + pb_str(24, "4.1.9.3"))

    def channel_info(self):
        return (pb_str(1, "aaprodigy-receiver") + pb_str(2, "4.1.9.3") + pb_u32(3, 1) +
                pb_str(4, "20011100") + pb_u32(5, 1) + pb_u32(6, 0) + pb_u32(7, 0))

    def feature_config(self):
        def entry(k, v):
            e = pb_str(1, k) + pb_u32(2, v)
            return tag(2, 2) + varint(len(e)) + e
        enc = 0 if self.a.no_encrypt else 1
        return pb_u32(1, 2) + entry("CONTENT_ENCRYPTION", enc) + entry("DISABLE_RESOLUTION_OPTION", 1)

    # ---- 视频 ----
    def on_video(self, msgid, body):
        if msgid != MSG_VIDEO_CHUNK:
            self.log("  VIDEO 未知消息 0x%x %dB" % (msgid, len(body)))
            return
        plain = self.decrypt_video(body)
        if plain is None:
            plain = body
        if self.video_f is None:
            self.video_f = open(os.path.join(self.out, "carlife.h264"), "wb")
        self.video_f.write(plain)
        self.video_len += len(plain)
        self.video_chunks += 1
        if self.video_chunks <= 3 or self.video_chunks % 300 == 0:
            self.log("  VIDEO #%d %dB (累计 %d kB) head=%s" % (
                self.video_chunks, len(plain), self.video_len // 1024, plain[:16].hex()))
        if not self.first_video.is_set():
            self.first_video.set()
            self.log("★ 收到视频数据块")

    def decrypt_video(self, body):
        if len(body) < 16:
            return body if is_annexb(body) else None
        if self.video_crypto == 2:
            return body
        if self.video_crypto == 0 and is_annexb(body):
            self.video_crypto = 2
            self.log("  VIDEO 通道是明文")
            return body
        if not self.aes_key or len(body) % 16:
            return None
        cands = []
        try:
            cands.append(aes_dec_pkcs7(self.aes_key, body))
        except Exception:
            pass
        try:
            cands.append(_ecb_dec_raw(self.aes_key, body))
        except Exception:
            pass
        for c in cands:
            if is_annexb(c):
                self.video_crypto = 1
                return c
        if self.video_crypto == 1 and cands:
            return cands[0]
        if self.video_crypto == 0:
            self.log("  VIDEO 解密后无起始码，保持原样（可能密钥/分片不对）head=%s" % body[:16].hex())
        return None

    # ---- 音频 ----
    def on_media(self, msgid, body):
        if msgid == MSG_AUDIO_FORMAT:
            plain = body
            if self.aes_key and len(body) % 16 == 0:
                for fn in (aes_dec_pkcs7, _ecb_dec_raw):
                    try:
                        x = fn(self.aes_key, body)
                        if pb_parse(x) is not None:
                            plain = x
                            break
                    except Exception:
                        pass
            fmt = {f: v for f, w, v in (pb_parse(plain) or []) if w == 0}
            self.log("  MEDIA 音频格式: rate=%s ch=%s bits=%s (raw %s)" % (
                fmt.get(1), fmt.get(2), fmt.get(3), plain.hex()))
            return
        if msgid == MSG_AUDIO_PCM:
            if self.media_f is None:
                self.media_f = open(os.path.join(self.out, "media.pcm"), "wb")
            self.media_f.write(body)
            self.audio_len += len(body)
            if self.audio_len == len(body):
                self.log("★ 收到 MEDIA PCM 首块 %dB" % len(body))
            return
        if msgid not in self.msgs_seen.setdefault("MEDIA", set()):
            self.msgs_seen["MEDIA"].add(msgid)
            self.log("  MEDIA 新消息 0x%x %dB head=%s" % (msgid, len(body), body[:32].hex()))

    def on_tts(self, msgid, body):
        if self.tts_f is None:
            self.tts_f = open(os.path.join(self.out, "tts.bin"), "wb")
        self.tts_f.write(struct.pack(">III", len(body), msgid & 0xFFFFFFFF, int(time.time()) & 0xFFFFFFFF) + body)
        self.tts_len += len(body)
        if msgid not in self.msgs_seen.setdefault("TTS", set()):
            self.msgs_seen["TTS"].add(msgid)
            self.log("  TTS 新消息 0x%x %dB head=%s" % (msgid, len(body), body[:32].hex()))

    def reader(self, ch):
        while not _stop:
            if ch not in self.sock:
                return
            try:
                f = self.read_frame(ch)
            except OSError:
                f = None
            if f is None:
                self.log("  %s 通道结束" % ch)
                if ch == "CMD" and not self.done.is_set() and self.result is None:
                    self.result = self.result or "cmd_closed"
                    self.done.set()
                return
            msgid, body = f
            if ch == "CMD":
                try:
                    self.on_cmd(msgid, body)
                except Exception as e:
                    self.log("  ! CMD 处理异常: %r" % e)
            elif ch == "VIDEO":
                try:
                    self.on_video(msgid, body)
                except Exception as e:
                    self.log("  ! VIDEO 处理异常: %r" % e)
            elif ch == "MEDIA":
                try:
                    self.on_media(msgid, body)
                except Exception as e:
                    self.log("  ! MEDIA 处理异常: %r" % e)
            elif ch == "TTS":
                try:
                    self.on_tts(msgid, body)
                except Exception as e:
                    self.log("  ! TTS 处理异常: %r" % e)
            else:
                if msgid not in self.msgs_seen.setdefault(ch, set()):
                    self.msgs_seen[ch].add(msgid)
                    self.log("  %s 新消息 0x%x %dB head=%s" % (ch, msgid, len(body), body[:32].hex()))

    # ---- 触摸 ----
    def touch_tick(self):
        while not _stop:
            if self.handshake_done.is_set() and not self.tapped and self.a.tap:
                time.sleep(1.5)
                try:
                    x, y = [int(v) for v in self.a.tap.split(",")]
                except ValueError:
                    w, h = (self.video_fmt[0], self.video_fmt[1]) if self.video_fmt else (1280, 720)
                    x, y = w // 2, h // 2
                self.tapped = True
                self.log("-> 触摸测试 DOWN(%d,%d)" % (x, y))
                self.send("TOUCH", TOUCH_DOWN, pb_u32(1, x) + pb_u32(2, y), encrypt=True)
                time.sleep(0.08)
                self.log("-> 触摸测试 UP(%d,%d)" % (x, y))
                self.send("TOUCH", TOUCH_UP, pb_u32(1, x) + pb_u32(2, y), encrypt=True)
            time.sleep(0.2)

    # ---- 主流程 ----
    def run(self, host):
        self.log("连接 %s ..." % host)
        if not self.connect(host):
            return "connect_failed"
        threads = []
        for ch in CH_ORDER:
            t = threading.Thread(target=self.reader, args=(ch,), daemon=True)
            t.start(); threads.append(t)
        threading.Thread(target=self.touch_tick, daemon=True).start()
        time.sleep(0.1)
        self.start_handshake()
        deadline = time.time() + self.a.time
        asked = time.time()
        while not self.done.is_set() and time.time() < deadline:
            if not self.first_rx.is_set() and time.time() - asked > self.a.answer:
                self.result = "noanswer"
                break
            self.done.wait(0.1)
            if self.result:
                break
        if self.result is None:
            if self.handshake_done.is_set():
                self.result = "ok"
            elif self.first_video.is_set():
                self.result = "video_without_ack"
            else:
                self.result = "timeout"
        return self.result

    def summary(self):
        self.log("──────── 结果: %s ────────" % self.result)
        self.log("握手: %s, nonce=%s, 加密: %s, 视频格式: %s" % (
            "完成" if self.handshake_done.is_set() else "未完成", self.nonce_used, self.encrypted, self.video_fmt))
        self.log("视频: %d 块 / %d kB（carlife.h264），媒体 PCM: %d kB，TTS: %d kB" % (
            self.video_chunks, self.video_len // 1024, self.audio_len // 1024, self.tts_len // 1024))
        for ch in ("VIDEO", "MEDIA", "TTS", "VR", "TOUCH", "DATA"):
            v = self.msgs_seen.get(ch)
            if v:
                self.log("  %s 消息号: %s" % (ch, ", ".join("0x%x" % x for x in sorted(v))))
        if self.video_len:
            self.log("播放视频: ffplay -f h264 %s" % os.path.join(self.out, "carlife.h264"))
        self.log("日志: %s" % os.path.abspath(os.path.join(self.out, "probe.log")))

    def close(self):
        self.closed = True
        self.close_all()
        for f in (self.video_f, self.media_f, self.tts_f, self.logf):
            try:
                if f:
                    f.close()
            except OSError:
                pass


def local_ips():
    ips = set()
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ips.add(s.getsockname()[0]); s.close()
    except OSError:
        pass
    try:
        host = socket.gethostname()
        for info in socket.getaddrinfo(host, None, socket.AF_INET):
            ips.add(info[4][0])
    except OSError:
        pass
    return [ip for ip in ips if not ip.startswith("127.")]


def scan_7240():
    found = []
    cands = []
    for ip in local_ips():
        pre = ip.rsplit(".", 1)[0]
        for i in range(1, 255):
            if "%s.%d" % (pre, i) == ip:
                continue
            cands.append("%s.%d" % (pre, i))
    for ip in ("192.168.43.1", "192.168.44.1", "192.168.45.1", "192.168.0.1", "192.168.1.1"):
        if ip not in cands:
            cands.append(ip)

    def probe(ip):
        s = socket.socket()
        s.settimeout(0.35)
        try:
            s.connect((ip, PORTS["CMD"]))
            return ip
        except OSError:
            return None
        finally:
            s.close()

    with ThreadPoolExecutor(128) as ex:
        for ip in ex.map(probe, cands):
            if ip:
                found.append(ip)
    return found


def find_host(wait_s):
    """找开着 7240 的手机；默认优先网关地址。"""
    t0 = time.time()
    last = 0
    while time.time() - t0 < wait_s and not _stop:
        ips = scan_7240()
        if ips:
            return ips[0]
        if time.time() - last > 3:
            last = time.time()
            print("… 未发现开着 7240 的设备（手机端先打开 CarWith/CarLife 无线连接）", flush=True)
        time.sleep(1.0)
    return None


def main():
    global _stop
    ap = argparse.ArgumentParser(description="CarLife+ 车机端 PC 探测（对手机 CarWith / Car+ / CarLife+）")
    ap.add_argument("--host", default="", help="手机 IP，留空自动扫描 7240")
    ap.add_argument("--nonce", choices=["hex", "time", "auto"], default="auto", help="0x18048 的 nonce 形式")
    ap.add_argument("--width", type=int, default=1280, help="0x18007 请求的视频宽（默认 1280）")
    ap.add_argument("--height", type=int, default=720, help="视频高（默认 720，实际会按屏幕比例）")
    ap.add_argument("--fps", type=int, default=30, help="帧率（默认 30）")
    ap.add_argument("--tap", default="center", help="握手后点一下的坐标 x,y，或 center；留空字符串关闭")
    ap.add_argument("--no-tap", dest="tap", action="store_const", const="")
    ap.add_argument("--no-modules", action="store_true", help="收到 0x10026 时不回 0x18028 打开模块")
    ap.add_argument("--no-encrypt", action="store_true", help="0x18052 声明 CONTENT_ENCRYPTION=0（明文，免 RSA/AES）")
    ap.add_argument("--time", type=float, default=30.0, help="运行时长（秒，默认 30）")
    ap.add_argument("--answer", type=float, default=5.0, help="发出 hello 后等手机第一条消息的秒数（默认 5），超时断开换新连接")
    ap.add_argument("--wait", type=float, default=60.0, help="手机完全不应答时反复重连的总时长（秒，默认 60；0=只试一次）")
    ap.add_argument("--out", default="carlife-out")
    ap.add_argument("--offset", type=int, default=0, help="端口偏移（配合 adb forward：17240 组用 10000，此时 --host 127.0.0.1）")
    ap.add_argument("--quiet", action="store_true")
    a = ap.parse_args()

    modes = ["hex", "time"] if a.nonce == "auto" else [a.nonce]
    host = a.host
    result = "not_run"
    until = time.time() + a.wait
    attempt = 0
    for mode in modes:
        if not host:
            print("正在扫描开着 7240 端口的设备（最多 60 秒）…", flush=True)
            host = find_host(60)
            if not host:
                print("没有找到。请确认：PC 连着手机热点、手机已在 CarWith/CarLife 里点了无线连接。", flush=True)
                sys.exit(2)
            print("发现: %s" % host, flush=True)
        while True:
            attempt += 1
            p = Probe(a)
            p.nonce_mode = mode
            p.log("=== 第 %d 次尝试，nonce=%s，目标 %s ===" % (attempt, mode, host))
            result = p.run(host)
            passed = p.auth_passed
            if result in ("noanswer", "connect_failed"):
                p.close()
                p.log("──── 第 %d 次: %s ────" % (attempt, "手机端口能连上但完全不应答" if result == "noanswer" else "连不上端口"))
                if a.wait > 0 and time.time() < until:
                    left = int(until - time.time())
                    print("手机没有应答。请在手机上：设置 → 更多连接 / CarWith → 连接设置 → 点“热点”或“WLAN”，停在“前往蓝牙设置”那个页面别动。脚本继续重试（还剩 %d 秒）…" % left, flush=True)
                    time.sleep(0.8)
                    continue
            else:
                p.summary()
                p.close()
            if result == "ok" and p.handshake_done.is_set():
                sys.exit(0)
            if passed:
                print("手机已通过授权（authenResult=PASSED），但没发 0x10008 启动视频。", flush=True)
                print("最常见的原因：CarWith 的手机端在等蓝牙配对/界面上的确认，或 0x18007 的帧率它不接受（可试 --fps 60）。", flush=True)
                print("重试前需要在手机上重新点一次连接（CarWith 的会话断开后不再响应）。", flush=True)
                sys.exit(3)
            if result == "timeout" and a.wait > 0 and time.time() < until and not p.auth_passed:
                print("这一次手机只应答到一半就停了。请在手机上重新点一次“热点/WLAN”，脚本继续重试（还剩 %d 秒）…" % int(until - time.time()), flush=True)
                continue
            if result == "refused" and len(modes) > 1 and mode != modes[-1]:
                print("手机拒绝了该 nonce（%s），换另一种重试…" % mode, flush=True)
                time.sleep(1.0)
                break
            if len(modes) > 1 and mode != modes[-1]:
                print("以 %s 失败（%s），换另一种 nonce 重试…" % (mode, result), flush=True)
                time.sleep(1.0)
                break
            if result != "ok" and result != "refused":
                sys.exit(1)
            break
    sys.exit(0 if result == "ok" else 1)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        _stop = True
        print("\n已停止")

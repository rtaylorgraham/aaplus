/* carlife.c - Baidu CarLife+ (Xiaomi CarWith / OPPO Car+ / vivo Jovi InCar channel): the protocol core.
 *
 * The wire format and the handshake order were read from the open-source head unit implementations taksssss/carone
 * (GPL-3.0) and deku772/QPlay; see tests/carlife_probe.py for the same sequence written out in Python, which is the
 * one to reach for when something here does not agree with a phone. */
#include "carlife.h"
#include "carlife_key.h"
#include "aa.h"
#include "bearssl.h"
#ifdef __cplusplus
extern "C" {
#endif
extern void *memcpy(void *d, const void *s, size_t n);
extern void *memmove(void *d, const void *s, size_t n);
extern void *memset(void *d, int c, size_t n);
extern int memcmp(const void *a, const void *b, size_t n);
#ifdef __cplusplus
}
#endif

enum { K_CMD = 7240, K_VIDEO = 8240, K_MEDIA = 9240, K_TTS = 9241, K_VR = 9242, K_TOUCH = 9340, K_DATA = 9440 };

/* CMD message numbers */
enum { M_HELLO = 0x18001, M_DEVICE = 0x18003, M_PAUSE = 0x1800e, M_CHANNEL = 0x18027, M_MODULES = 0x18028, M_MD_ACK = 0x18048,
       M_PROOF_OK = 0x1804a, M_FEATURES = 0x18052, M_RSA_KEY = 0x1806b, M_SEED_ACK = 0x1806d, M_VIDEO_FMT = 0x18007, M_VIDEO_ACK = 0x18009,
       M_VIDEO_CHUNK = 0x20001, M_MEDIA_CFG = 0x30001, M_MEDIA_PCM = 0x30006,
       M_TOUCH_COMPOUND = 0x68001, M_TOUCH_DOWN = 0x68002, M_TOUCH_UP = 0x68003, M_TOUCH_MOVE = 0x68004, M_TOUCH_KEY = 0x68008 };
enum { R_VERSION = 0x10002, R_MD_INFO = 0x10004, R_VIDEO_INIT = 0x10008, R_PROOF = 0x10049, R_AUTH = 0x1004b, R_ENCRYPT_READY = 0x10051,
       R_RSA = 0x1006a, R_SEED = 0x1006c, R_MD_ENCRYPT = 0x1006e, R_MODULE_STATUS = 0x10026, R_MEDIA_INFO = 0x10035, R_PROGRESS = 0x10036 };

#define AVC_CAP (1024 * 1024)
#define AU_CAP (1024 * 1024)
#define DEC_CAP (640 * 1024)      /* the phone may send a video chunk of up to 600 KiB; decrypted in one piece */
#define PCM_CAP (64 * 1024)
#define CFG_CAP 1024
#define TEXT_CAP 512

typedef struct { u32 in_rate, in_ch, out_rate, out_ch, step, frac; int prev[2]; int have; } resampler;
typedef struct { int crypto; int mode; int votes, vplain; } astream;   /* crypto: 1 key is known (data plain or AES), 2 plain only; mode: 0 undecided, 1 plain, 2 AES */

struct carlife {
  cl_host h;
  cl_config cfg;
  void *(*alloc)(size_t);
  void (*free_mem)(void *);
  int stage;
  int failed;                                   /* CL_FAILED set, no more talking */
  u32 opened_ms;
  int handshake_done;
  int hello_sent, video_fmt_sent, auth_seen;
  char nonce[40];
  int encrypted;
  u8 key[32];
  int key_len;
  br_aes_ct_cbcenc_keys aenc;                   /* set up once when the content key arrives, not for every 16-byte block */
  br_aes_ct_cbcdec_keys adec;
  int aes_ready;
  int video_crypto;                             /* 0 unknown, 1 AES, 2 plaintext */
  int video_pad;                                /* with video_crypto 1: 1 PKCS#7 padding, 0 whole blocks only */
  int video_warned;
  u32 video_chunks;
  u32 vw, vh, vfps;
  int music_running;                            /* -1 unknown, 1 playing, 0 paused (0x10026 module 3) */
  int paused_by_car;                            /* the car took its sound away: the phone was told to pause */
  /* buffers */
  u8 *dec; u32 dec_cap;
  u8 *avc; u32 avc_len, avc_cap;
  u8 *au; u32 au_len, au_cap;
  u8 au_open, au_idr;
  u8 cfg_b[CFG_CAP]; u32 cfg_len; int cfg_dirty;
  int await_key;
  u8 *pcm; u32 pcm_cap;
  resampler rsm, rst, rsv;
  astream ast[3];
  u32 last_video_ms; int told_idle;
  u32 last_media_fmt_log, last_tts;
};

static void c_log(carlife *c, int level, const char *s) { if (c->h.log) c->h.log(c->h.ctx, level, s); }
static void c_event(carlife *c, int ev, int a, int b, const char *t) { if (c->h.event) c->h.event(c->h.ctx, ev, a, b, t); }
static u32 c_ms(carlife *c) { return c->h.ms ? c->h.ms(c->h.ctx) : 0; }

/* What the phone's music does, as far as it is known (-1 unknown, 1 playing, 0 paused): every change is told to the
 * session, also the one after the car had the phone paused (hard key 0x20) and the driver presses play on the phone,
 * so that the sound is asked for again. A phone that plays is no longer paused by the car, whoever set it going. */
static void set_music(carlife *c, int on)
{
  on = on != 0;
  if (on) c->paused_by_car = 0;
  if (c->music_running == on) return;
  c->music_running = on;
  c_event(c, CL_EV_PLAYING, on, 0, 0);
}

/* ---- protobuf helpers (the shared ones in util.c write; reading through pbr) ---- */
typedef struct { u8 b[TEXT_CAP]; pbw w; } pbuf;
static void pbi(pbuf *p) { pb_init(&p->w, p->b, sizeof p->b); }
static void pbu32(pbw *w, int field, u64 v) { pb_u64(w, field, v); }

/* ---- big-endian frame I/O ---- */
static void put_be16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void put_be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static int is_short_header(int ch) { return ch == CL_CMD || ch == CL_TOUCH || ch == CL_DATA; }

/* ---- base64 (for the seed as base64 text, and the public key) ---- */
static int b64_decode(const u8 *in, u32 n, u8 *out, u32 cap)
{
  u32 o = 0, acc = 0; int bits = 0;
  for (u32 i = 0; i < n; i++) {
    u8 ch = in[i]; int v;
    if (ch >= 'A' && ch <= 'Z') v = ch - 'A'; else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
    else if (ch >= '0' && ch <= '9') v = ch - '0' + 52; else if (ch == '+') v = 62; else if (ch == '/') v = 63;
    else if (ch == '=' || ch == '\r' || ch == '\n' || ch == ' ' || ch == '\t') continue; else return -1;
    acc = acc << 6 | (u32)v; bits += 6;
    if (bits >= 8) { bits -= 8; if (o < cap) out[o++] = (u8)(acc >> bits); else return -1; }
  }
  return (int)o;
}

/* ---- AES/ECB through BearSSL's CBC engine, one block at a time with a zero IV ----
 * The key schedule is made once, when the content key arrives (aes_setup), and kept in the session: a large video chunk
 * is tens of thousands of blocks, and setting the key up for each of them was most of the work. */
static void aes_setup(carlife *c)
{
  c->aes_ready = 0;
  if (!c->key_len) return;
  br_aes_ct_cbcenc_init(&c->aenc, c->key, (size_t)c->key_len);
  br_aes_ct_cbcdec_init(&c->adec, c->key, (size_t)c->key_len);
  c->aes_ready = 1;
}
static void aes_ecb_block_enc(carlife *c, u8 *blk)
{
  u8 iv[16];
  memset(iv, 0, sizeof iv);
  br_aes_ct_cbcenc_run(&c->aenc, iv, blk, 16);
}
static void aes_ecb_block_dec(carlife *c, u8 *blk)
{
  u8 iv[16];
  memset(iv, 0, sizeof iv);
  br_aes_ct_cbcdec_run(&c->adec, iv, blk, 16);
}
static u32 aes_encrypt_pkcs7(carlife *c, const u8 *in, u32 n, u8 *out, u32 cap)
{
  u32 pad = 16 - (n & 15), o = 0, i = 0;
  if (!c->aes_ready || n + pad > cap) return 0;
  for (i = 0; i < n; i++) out[i] = in[i];
  for (u32 k = 0; k < pad; k++) out[n + k] = (u8)pad;
  for (o = 0; o < n + pad; o += 16) aes_ecb_block_enc(c, out + o);
  return n + pad;
}
/* returns length of plaintext, 0 on error; pkcs7: strip the padding, else leave as is */
static u32 aes_decrypt(carlife *c, const u8 *in, u32 n, u8 *out, u32 cap, int pkcs7)
{
  if (!c->aes_ready || !n || (n & 15) || n > cap) return 0;
  for (u32 i = 0; i < n; i++) out[i] = in[i];
  for (u32 i = 0; i < n; i += 16) aes_ecb_block_dec(c, out + i);
  if (!pkcs7) return n;
  u8 p = out[n - 1];
  if (!p || p > 16 || p > n) return 0;
  for (u32 i = 0; i < p; i++) if (out[n - 1 - i] != p) return 0;
  return n - p;
}

/* ---- RSA: a fixed 2048-bit key (carlife_key.h), the phone encrypts the content key with its public half ---- */
static int rsa_decrypt(const u8 *ct, u32 n, u8 *out, u32 *outn)
{
  u8 buf[256];
  br_rsa_private_key sk;
  if (n != 256) return 0;
  memset(&sk, 0, sizeof sk);
  sk.n_bitlen = 2048;
  sk.p = (unsigned char *)cl_rsa_p; sk.plen = sizeof cl_rsa_p;
  sk.q = (unsigned char *)cl_rsa_q; sk.qlen = sizeof cl_rsa_q;
  sk.dp = (unsigned char *)cl_rsa_dp; sk.dplen = sizeof cl_rsa_dp;
  sk.dq = (unsigned char *)cl_rsa_dq; sk.dqlen = sizeof cl_rsa_dq;
  sk.iq = (unsigned char *)cl_rsa_iq; sk.iqlen = sizeof cl_rsa_iq;
  memcpy(buf, ct, 256);
  if (!br_rsa_i31_private(buf, &sk)) return 0;
  if (buf[0] || buf[1] != 2) return 0;
  u32 i = 2;
  while (i < 256 && buf[i]) i++;
  if (i >= 256 - 1) return 0;
  i++;
  if (256 - i > *outn) return 0;
  memcpy(out, buf + i, 256 - i);
  *outn = 256 - i;
  return 1;
}

static int hex_val(int ch) { return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1; }
/* the content key comes as raw bytes, or as ASCII hex or base64 */
static int normalize_key(const u8 *raw, u32 n, u8 *out, int *outn)
{
  int all_hex = (n == 32 || n == 48 || n == 64), all_b64 = 1;
  for (u32 i = 0; i < n && all_hex; i++) if (hex_val(raw[i]) < 0) all_hex = 0;
  if (all_hex) {
    u32 k = n / 2;
    if (k != 16 && k != 24 && k != 32) return 0;
    for (u32 i = 0; i < k; i++) out[i] = (u8)(hex_val(raw[2 * i]) << 4 | hex_val(raw[2 * i + 1]));
    *outn = (int)k;
    return 1;
  }
  for (u32 i = 0; i < n && all_b64; i++) {
    u8 ch = raw[i];
    if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '+' || ch == '/' || ch == '=' || ch == '\r' || ch == '\n')) all_b64 = 0;
  }
  if (all_b64 && n >= 16) {
    u8 tmp[64]; int k = b64_decode(raw, n, tmp, sizeof tmp);
    if ((k == 16 || k == 24 || k == 32)) { memcpy(out, tmp, (size_t)k); *outn = k; return 1; }
  }
  if (n == 16 || n == 24 || n == 32) { memcpy(out, raw, n); *outn = (int)n; return 1; }
  if (n >= 16) { memcpy(out, raw, 16); *outn = 16; return 1; }
  return 0;
}

/* ---- sending ---- */
static void reply(carlife *c, u32 msgid, const u8 *body, u32 n, const char *what, int encrypt)
{
  u8 out[16 + 768];
  u8 enc[16 + 768];
  u32 total;
  if (n > sizeof enc - 16) { c_log(c, 0, "[cl] reply body too large"); return; }
  if (encrypt && c->encrypted && c->key_len) {
    u32 en = aes_encrypt_pkcs7(c, body, n, enc, sizeof enc);
    if (!en) { c_log(c, 0, "[cl] encryption of a reply failed"); return; }
    body = enc; n = en;
  }
  if (is_short_header(CL_CMD)) {
    put_be16(out, n); put_be16(out + 2, 0); put_be32(out + 4, msgid); total = 8;
  } else {
    put_be32(out, n); put_be32(out + 4, c_ms(c) / 1000); put_be32(out + 8, msgid); total = 12;
  }
  memcpy(out + total, body, n);
  if (c->h.send) c->h.send(c->h.ctx, CL_CMD, out, total + n);
  if (what) {
    char line[128];
    fmt(line, sizeof line, "[cl] TX 0x%x %s (%u B%s)", msgid, what, n, encrypt && c->encrypted ? ", encrypted" : "");
    c_log(c, 1, line);
  }
}

/* ---- plaintext of an encrypted CMD body ---- */
static const u8 *cmd_plain(carlife *c, const u8 *body, u32 n, u32 *outn)
{
  *outn = n;
  if (!c->encrypted || !c->key_len || !n || (n & 15) || n > c->dec_cap) return body;
  u32 k = aes_decrypt(c, body, n, c->dec, c->dec_cap, 1);
  if (!k) k = aes_decrypt(c, body, n, c->dec, c->dec_cap, 0);
  if (!k) return body;
  *outn = k;
  return c->dec;
}

/* ---- handshake pieces ---- */
static void send_device_info(carlife *c)
{
  pbuf p; pbi(&p);
  pb_str(&p.w, 1, "Android");
  pb_str(&p.w, 4, "Baidu");
  pb_str(&p.w, 14, "AAProdigy");
  pb_str(&p.w, 20, "37");
  pbu32(&p.w, 21, 37);
  pb_str(&p.w, 24, "4.1.9.3");
  if (p.w.n > 0) reply(c, M_DEVICE, p.b, (u32)p.w.n, "device info", 1);
}
static void send_channel_info(carlife *c)
{
  pbuf p; pbi(&p);
  pb_str(&p.w, 1, "aaprodigy-receiver");
  pb_str(&p.w, 2, "4.1.9.3");
  pbu32(&p.w, 3, 1);
  pb_str(&p.w, 4, "20011100");
  pbu32(&p.w, 5, 1);
  pbu32(&p.w, 6, 0);
  pbu32(&p.w, 7, 0);
  if (p.w.n > 0) reply(c, M_CHANNEL, p.b, (u32)p.w.n, "channel info", 1);
}
static void send_features(carlife *c)
{
  pbuf p, e1, e2; pbi(&p); pbi(&e1); pbi(&e2);
  pb_str(&e1.w, 1, "CONTENT_ENCRYPTION"); pbu32(&e1.w, 2, c->cfg.encryption ? 1 : 0);
  pb_str(&e2.w, 1, "DISABLE_RESOLUTION_OPTION"); pbu32(&e2.w, 2, 1);
  pbu32(&p.w, 1, 2);
  pb_sub(&p.w, 2, &e1.w);
  pb_sub(&p.w, 2, &e2.w);
  if (p.w.n > 0) reply(c, M_FEATURES, p.b, (u32)p.w.n, "feature config", 1);
}
static void send_video_format(carlife *c)
{
  pbuf p; pbi(&p);
  if (c->video_fmt_sent) return;
  c->video_fmt_sent = 1;
  pbu32(&p.w, 1, (u32)c->cfg.width);
  pbu32(&p.w, 2, (u32)c->cfg.height);
  pbu32(&p.w, 3, (u32)c->cfg.fps);
  if (p.w.n > 0) reply(c, M_VIDEO_FMT, p.b, (u32)p.w.n, "encrypt ready + video format", 1);
  c_event(c, CL_EV_STAGE, c->stage, 0, 0);
}
static void make_nonce(carlife *c)
{
  if (c->cfg.nonce_time && c->h.time_text) {
    char t[32];
    c->h.time_text(c->h.ctx, t, sizeof t);
    fmt(c->nonce, sizeof c->nonce, "2.0;%s", t);
  } else {
    u8 r[16];
    if (c->h.random) c->h.random(c->h.ctx, r, 16);
    else for (int i = 0; i < 16; i++) r[i] = (u8)(0x5A ^ (c_ms(c) >> (i & 7)) ^ i);
    for (int i = 0; i < 16; i++) fmt(c->nonce + 4 + 2 * i, 3, "%02x", r[i]);
    c->nonce[0] = '2'; c->nonce[1] = '.'; c->nonce[2] = '0'; c->nonce[3] = ';';
    c->nonce[36] = 0;
  }
}

static void fail(carlife *c, const char *why)
{
  if (c->stage == CL_FAILED) return;
  c->stage = CL_FAILED; c->failed = 1;
  c_log(c, 0, why);
  c_event(c, CL_EV_STAGE, CL_FAILED, 0, why);
}

/* 0x18028: ask the phone to open the projection modules it reported as off (music module 3 is left alone: its state
 * is just "not playing", not disabled; opening it would make the music module flicker) */
static void send_modules(carlife *c, u32 off)
{
  pbuf all, sub;
  u32 ids[8]; int i, k = 0;
  for (i = 1; i <= 9 && k < 8; i++) if ((off >> i) & 1) ids[k++] = (u32)i;
  if (!k) return;
  pbi(&all);
  pbu32(&all.w, 1, (u64)k);
  for (i = 0; i < k; i++) {
    pbi(&sub);
    pbu32(&sub.w, 1, ids[i]);
    pbu32(&sub.w, 2, 1);
    pb_bytes(&all.w, 2, sub.b, (int)sub.w.n);
  }
  reply(c, M_MODULES, all.b, (u32)all.w.n, "open MD modules", 1);
}

/* 0x10026: module status; music module (3): 1 playing, 0 paused; other modules: 0 off, 1 on */
static void handle_module_status(carlife *c, const u8 *p, u32 n)
{
  pbr r; int music = -1; u32 off = 0;
  pb_read(&r, p, n);
  while (pb_next(&r)) {
    if (r.field == 2 && r.type == 2) {
      pbr s; u64 id = 0, st = 1;
      pb_read(&s, r.data, r.len);
      while (pb_next(&s)) {
        if (s.field == 1) id = s.v; else if (s.field == 2) st = s.v;
      }
      if (id == 3) music = st ? 1 : 0;
      else if (!st && id > 0 && id < 32) off |= 1u << (u32)id;
    }
  }
  if (off) send_modules(c, off);
  if (music >= 0) set_music(c, music);
}

static void handle_media_info(carlife *c, const u8 *p, u32 n)
{
  pbr r; char song[128] = "", artist[128] = "";
  pb_read(&r, p, n);
  while (pb_next(&r)) {
    if (r.type != 2) continue;
    if (r.field == 2) { u32 k = r.len < sizeof song - 1 ? r.len : sizeof song - 1; memcpy(song, r.data, k); song[k] = 0; }
    else if (r.field == 3) { u32 k = r.len < sizeof artist - 1 ? r.len : sizeof artist - 1; memcpy(artist, r.data, k); artist[k] = 0; }
  }
  if (song[0] || artist[0]) {
    char all[260];
    fmt(all, sizeof all, "%s\t%s", song, artist);
    c_event(c, CL_EV_SONG, 0, 0, all);
  }
}

static void on_cmd(carlife *c, u32 msgid, const u8 *body, u32 n)
{
  u32 pn = n;
  const u8 *p = body;
  char line[200];
  switch (msgid) {
  case R_VERSION: case 0x10018: case 0x1001b: case 0x10022: case 0x10031: case R_ENCRYPT_READY:
    fmt(line, sizeof line, "[cl] RX 0x%x (%u B)", msgid, n); c_log(c, 2, line);
    return;
  case R_MODULE_STATUS:
    p = cmd_plain(c, body, n, &pn);
    fmt(line, sizeof line, "[cl] RX 0x10026 module status (%u B)", n); c_log(c, 1, line);
    handle_module_status(c, p, pn);
    return;
  case R_MEDIA_INFO:
    if (n > c->dec_cap) { fmt(line, sizeof line, "[cl] RX 0x10035 media info %u B (too large)", n); c_log(c, 2, line); return; }
    p = cmd_plain(c, body, n, &pn);
    handle_media_info(c, p, pn);
    return;
  case R_PROGRESS:
    return;
  case R_AUTH: {
    int passed = 0;
    p = cmd_plain(c, body, n, &pn);
    pbr r; pb_read(&r, p, pn);
    while (pb_next(&r)) if (r.field == 1 && r.type == 0) passed = r.v == 1;
    c->auth_seen = 1;
    fmt(line, sizeof line, "[cl] 0x1004b authenResult = %s (nonce %s)", passed ? "PASSED" : "REFUSED", c->nonce);
    c_log(c, 1, line);
    c_event(c, CL_EV_AUTH, passed, 0, 0);
    if (!passed) { fail(c, "[cl] the phone refused this head unit (0x1004b = 0); try carlife_nonce = time"); return; }
    if (!c->video_fmt_sent) send_video_format(c);      /* plaintext path: the phone skips 0x1006e */
    return;
  }
  case R_MD_INFO: {
    pbuf b; pbi(&b);
    make_nonce(c);
    pb_str(&b.w, 1, c->nonce);
    if (b.w.n > 0) reply(c, M_MD_ACK, b.b, (u32)b.w.n, "MD_INFO ack", 1);
    return;
  }
  case R_PROOF:
    reply(c, M_PROOF_OK, (const u8 *)"\x08\x01", 2, "proof PASSED", 1);
    send_device_info(c);
    send_channel_info(c);
    send_features(c);
    return;
  case R_RSA: {
    pbuf b; pbi(&b);
    pb_str(&b.w, 1, cl_rsa_public_b64);
    if (b.w.n > 0) reply(c, M_RSA_KEY, b.b, (u32)b.w.n, "RSA public key", 1);
    return;
  }
  case R_SEED: {
    u8 ct[256 + 344]; u32 cn = 0;
    pbr r; int got = 0;
    pb_read(&r, body, n);
    while (pb_next(&r)) {
      if (r.field == 1 && r.type == 2 && r.len <= sizeof ct) {
        if (r.len == 256) { memcpy(ct, r.data, 256); cn = 256; got = 1; }
        else {
          int k = b64_decode(r.data, r.len, ct, 256);
          if (k == 256) { cn = 256; got = 1; }
        }
      }
    }
    if (!got && n == 256) { memcpy(ct, body, 256); cn = 256; got = 1; }
    u8 seed[256]; u32 sn = sizeof seed;
    u8 key[32]; int kn = 0;
    if (got && rsa_decrypt(ct, cn, seed, &sn)) {
      /* the decrypted seed may be raw key bytes, hex or base64 */
      if (!normalize_key(seed, sn, key, &kn)) {
        /* sometimes the decrypted text is longer than a key: try the printable prefix as text */
        u32 m = 0;
        while (m < sn && seed[m] >= 32 && seed[m] < 127) m++;
        if (m >= 16) normalize_key(seed, m, key, &kn);
      }
    }
    reply(c, M_SEED_ACK, 0, 0, "seed ack", 0);          /* plaintext: encryption starts after this */
    if (kn) {
      memcpy(c->key, key, (size_t)kn); c->key_len = kn; c->encrypted = 1;
      aes_setup(c);
      fmt(line, sizeof line, "[cl] content key ready: %d B, encryption from the next frame on", kn);
      c_log(c, 1, line);
    } else {
      c->encrypted = 0; c->key_len = 0; c->aes_ready = 0;
      c_log(c, 0, "[cl] the content key from 0x1006c could not be used");
    }
    return;
  }
  case R_MD_ENCRYPT:
    send_video_format(c);
    return;
  case R_VIDEO_INIT: {
    p = cmd_plain(c, body, n, &pn);
    pbr r; u64 w = 0, h = 0, fps = 0;
    pb_read(&r, p, pn);
    while (pb_next(&r)) {
      if (r.field == 1) w = r.v; else if (r.field == 2) h = r.v; else if (r.field == 3) fps = r.v;
    }
    if (w > 0 && h > 0) {
      c->vw = (u32)w; c->vh = (u32)h; c->vfps = (u32)fps;
      fmt(line, sizeof line, "[cl] phone video format %ux%u@%u", c->vw, c->vh, c->vfps);
      c_log(c, 1, line);
      c_event(c, CL_EV_VIDEO_FMT, (int)c->vw, (int)c->vh, line);
    } else {
      fmt(line, sizeof line, "[cl] 0x10008 has no usable video format (%u B after decrypt)", pn);
      c_log(c, 0, line);
    }
    reply(c, M_VIDEO_ACK, 0, 0, "VIDEO_ACK", 1);
    c->handshake_done = 1;
    c->stage = CL_RUNNING;
    c_event(c, CL_EV_STAGE, CL_RUNNING, 0, 0);
    return;
  }
  default:
    fmt(line, sizeof line, "[cl] RX 0x%x (%u B, not handled)", msgid, n);
    c_log(c, 2, line);
    return;
  }
}

/* ---- H.264: chunks -> pictures (Annex-B), SPS/PPS kept aside as the decoder's config ---- */
static int sc_len(const u8 *p, u32 n, u32 i, u32 *len)     /* start code at i? */
{
  if (i + 3 <= n && p[i] == 0 && p[i + 1] == 0) {
    if (p[i + 2] == 1) { *len = 3; return 1; }
    if (i + 4 <= n && p[i + 2] == 0 && p[i + 3] == 1) { *len = 4; return 1; }
  }
  return 0;
}
static int find_sc(const u8 *p, u32 n, u32 from, u32 *at, u32 *len)
{
  for (u32 i = from; i + 3 <= n; i++) {
    if (sc_len(p, n, i, len)) { *at = i; return 1; }
  }
  return 0;
}
static int put_sc(u8 *dst, u32 *len, u32 cap, const u8 *nal, u32 n)
{
  if (*len + 4 + n > cap) return 0;
  dst[(*len)++] = 0; dst[(*len)++] = 0; dst[(*len)++] = 0; dst[(*len)++] = 1;
  memcpy(dst + *len, nal, n); *len += n;
  return 1;
}
static void emit_picture(carlife *c, u32 ts)
{
  if (c->au_len == 0) return;
  if (c->await_key && !c->au_idr) { c->au_len = 0; c->au_open = 0; return; }
  if (c->cfg_dirty && c->cfg_len) {
    if (c->h.video_config) c->h.video_config(c->h.ctx, c->cfg_b, c->cfg_len);
    c->cfg_dirty = 0;
  }
  if (c->await_key) c->await_key = 0;
  if (c->h.video_frame) c->h.video_frame(c->h.ctx, c->au, c->au_len, ts ? ts : c_ms(c));
  c->au_len = 0; c->au_open = 0; c->au_idr = 0;
}
static void avc_nal(carlife *c, const u8 *nal, u32 n, u32 ts)
{
  u8 type;
  if (n < 1) return;
  type = nal[0] & 0x1f;
  if (type == 7 || type == 8) {                        /* SPS / PPS: the decoder's settings */
    if (type == 7) c->cfg_len = 0;
    if (c->cfg_len + 4 + n <= CFG_CAP) { put_sc(c->cfg_b, &c->cfg_len, CFG_CAP, nal, n); c->cfg_dirty = 1; }
    return;
  }
  if (type >= 1 && type <= 5) {
    int first = n > 1 && (nal[1] & 0x80);
    if (first) {
      if (c->au_open) emit_picture(c, ts);
      c->au_open = 1; c->au_idr = type == 5;
      ts = c_ms(c);
    } else if (!c->au_open) {
      return;                                           /* a slice of a picture whose start we never saw */
    }
    if (!put_sc(c->au, &c->au_len, AU_CAP, nal, n)) {
      static int told;
      if (told++ < 3) c_log(c, 0, "[cl] a picture did not fit into the buffer and is dropped");
      c->au_len = 0; c->au_open = 0; c->au_idr = 0; c->await_key = 1;
    }
    return;
  }
  /* SEI, AUD, filler: keep them with the picture they precede / belong to */
  if (c->au_open || type == 6 || type == 9) {
    if (!put_sc(c->au, &c->au_len, AU_CAP, nal, n)) { c->au_len = 0; c->au_open = 0; }
    if (c->au_len == 0) { c->au_open = 0; }
  }
  (void)ts;
}
static void avc_append(carlife *c, const u8 *chunk, u32 n)
{
  if (!n) return;
  if (c->avc_len + n > AVC_CAP) {
    static int told;
    if (told++ < 3) c_log(c, 0, "[cl] the H.264 buffer overflowed; starting over");
    c->avc_len = 0; c->au_len = 0; c->au_open = 0; c->await_key = 1;
    if (n > AVC_CAP) return;
  }
  memcpy(c->avc + c->avc_len, chunk, n);
  c->avc_len += n;
  for (;;) {
    u32 s1, l1, s2, l2;
    if (c->avc_len < 4) break;
    if (!find_sc(c->avc, c->avc_len, 0, &s1, &l1)) {     /* no start code at all: keep at most 3 bytes */
      c->avc_len = 0; break;
    }
    if (s1) { memmove(c->avc, c->avc + s1, c->avc_len - s1); c->avc_len -= s1; }
    if (!find_sc(c->avc, c->avc_len, l1, &s2, &l2)) break;   /* wait for the next start code (or more data) */
    avc_nal(c, c->avc + l1, s2 - l1, 0);
    memmove(c->avc, c->avc + s2, c->avc_len - s2);
    c->avc_len -= s2;
  }
}

/* ---- audio ----
 * Every channel has an INIT frame ({1: rate, 2: channels, 3: bits}, may itself be AES), then DATA frames of S16LE PCM.
 * The data may be plaintext or AES/ECB (PKCS#5 or none): decided once by scoring the first few frames for smoothness (the
 * way QPlay does, see THIRD-PARTY.md), plaintext when the init came in plaintext. */
static u32 pcm_score(const u8 *p, u32 n)               /* average step / average level, in 1/1024; noise ~1000, music ~100-300, silence 0 */
{
  if (n < 64) return 0xffffffffu;
  u32 cnt = n / 2, dsum = 0, msum = 0;
  int prev = 0;
  for (u32 i = 0; i < cnt; i++) {
    int v = (int16_t)(p[2 * i] | p[2 * i + 1] << 8);
    int a = v < 0 ? -v : v;
    if (i) { int d = v - prev; dsum += (u32)(d < 0 ? -d : d); }
    msum += (u32)a;
    prev = v;
  }
  u32 davg = dsum / (cnt - 1), mavg = msum / cnt;
  return davg * 1024u / (mavg + 1u);
}
static int parse_fmt(const u8 *p, u32 n, u32 *rate, u32 *ch, u32 *bits)
{
  pbr r; u32 r_ = 0, c_ = 2, b_ = 16; int got = 0;
  pb_read(&r, p, n);
  while (pb_next(&r)) {
    if (r.type != 0) continue;
    if (r.field == 1) { r_ = (u32)r.v; got = 1; }
    else if (r.field == 2) c_ = (u32)r.v;
    else if (r.field == 3) b_ = (u32)r.v;
  }
  if (!got || r_ < 8000 || r_ > 192000 || c_ < 1 || c_ > 2 || (b_ != 8 && b_ != 16)) return 0;
  *rate = r_; *ch = c_; *bits = b_;
  return 1;
}
static void rs_set(resampler *r, u32 in_rate, u32 in_ch, u32 out_rate, u32 out_ch)
{
  if (r->in_rate == in_rate && r->in_ch == in_ch && r->out_rate == out_rate && r->out_ch == out_ch) return;
  r->in_rate = in_rate; r->in_ch = in_ch; r->out_rate = out_rate; r->out_ch = out_ch;
  r->step = (in_rate / out_rate) << 16 | ((in_rate % out_rate) << 16) / out_rate;   /* in_rate * 65536 / out_rate without a 64-bit divide */
  r->frac = 0; r->have = 0; r->prev[0] = r->prev[1] = 0;
}
static u32 rs_run(resampler *r, const u8 *in, u32 n, u8 *out, u32 cap)
{
  u32 frames = n / (2 * r->in_ch), o = 0;
  if (r->in_rate == r->out_rate && r->in_ch == r->out_ch) {
    if (n > cap) n = cap & ~1u;
    memcpy(out, in, n); return n;
  }
  for (u32 f = 0; f < frames; f++) {
    int v[2], cur[2], o0 = (int)(int16_t)(in[2 * r->in_ch * f] | in[2 * r->in_ch * f + 1] << 8), o1;
    if (r->in_ch == 1) { o1 = o0; }
    else o1 = (int)(int16_t)(in[2 * r->in_ch * f + 2] | in[2 * r->in_ch * f + 3] << 8);
    if (r->out_ch == 1) cur[0] = r->in_ch == 2 ? (o0 + o1) / 2 : o0;
    else { cur[0] = o0; cur[1] = r->in_ch == 2 ? o1 : o0; }
    if (!r->have) { r->prev[0] = cur[0]; r->prev[1] = cur[1]; r->have = 1; r->frac = 0; }
    while (r->frac < 65536u) {
      for (u32 k = 0; k < r->out_ch; k++) {
        int a = r->prev[k], b = cur[k];
        v[k] = a + (int)(((int64_t)(b - a) * (int32_t)r->frac) >> 16);
        if (o + 2 > cap) return o;
        out[o++] = (u8)(v[k] & 0xff); out[o++] = (u8)((v[k] >> 8) & 0xff);
      }
      r->frac += r->step;
      if (!r->step) break;
    }
    r->frac -= 65536u;
    r->prev[0] = cur[0]; r->prev[1] = cur[1];
  }
  return o;
}
static void audio_play(carlife *c, int stream, const u8 *pcm, u32 n)
{
  resampler *rs = stream == 0 ? &c->rsm : stream == 1 ? &c->rst : &c->rsv;
  u32 outn = rs_run(rs, pcm, n, c->pcm, c->pcm_cap);
  if (outn && c->h.audio) c->h.audio(c->h.ctx, stream, c->pcm, outn);
}
static void audio_init(carlife *c, int stream, const u8 *body, u32 n)
{
  u32 rate = 0, ch = 0, bits = 16; int crypto = 0;
  if (c->key_len && n && (n & 15) == 0 && n <= c->dec_cap) {
    u32 k = aes_decrypt(c, body, n, c->dec, c->dec_cap, 1);
    if (!k) k = aes_decrypt(c, body, n, c->dec, c->dec_cap, 0);
    if (k && parse_fmt(c->dec, k, &rate, &ch, &bits)) crypto = 1;
  }
  if (!crypto && parse_fmt(body, n, &rate, &ch, &bits)) crypto = 2;
  if (!crypto) {
    static int told[3];
    if (told[stream]++ < 3) c_log(c, 0, "[cl] an audio INIT could not be read (neither AES nor plaintext); the channel is left as it was");
    return;
  }
  astream *a = &c->ast[stream];
  a->crypto = crypto; a->mode = crypto == 2 ? 1 : 0; a->votes = a->vplain = 0;
  char line[96];
  fmt(line, sizeof line, "[cl] audio %d: %u Hz, %u channel(s), %u bit, INIT %s", stream, rate, ch, bits, crypto == 1 ? "AES" : "plaintext");
  c_log(c, 1, line);
  c_event(c, CL_EV_AUDIO_FMT, stream, (int)rate, line);
  if (stream == 0) rs_set(&c->rsm, rate, ch, 48000, 2);
  else if (stream == 1) rs_set(&c->rst, rate, ch, 16000, 1);
  else rs_set(&c->rsv, rate, ch, 16000, 1);
}
static void audio_data(carlife *c, int stream, const u8 *body, u32 n)
{
  if (!n) return;
  astream *a = &c->ast[stream];
  if (a->crypto != 1 || !c->key_len || a->mode == 1) { audio_play(c, stream, body, n); return; }
  u32 half = c->dec_cap >> 1;
  u8 *buf_pk = c->dec, *buf_raw = c->dec + half;
  if (a->mode == 2) {                                  /* AES from here on */
    u32 k = 0;
    if ((n & 15) == 0 && n <= half) {
      k = aes_decrypt(c, body, n, buf_pk, half, 1);
      if (!k) k = aes_decrypt(c, body, n, buf_pk, half, 0);
    }
    if (k) audio_play(c, stream, buf_pk, k); else audio_play(c, stream, body, n);
    return;
  }
  /* undecided: score plain, PKCS#5 and no-padding readings; play the smoothest; after 6 frames set the channel */
  u32 best_s = pcm_score(body, n), best_n = n;
  const u8 *pick = body;
  if ((n & 15) == 0 && n <= half) {
    u32 k = aes_decrypt(c, body, n, buf_pk, half, 1);
    if (k) { u32 sc = pcm_score(buf_pk, k); if (sc < best_s) { best_s = sc; best_n = k; pick = buf_pk; } }
    k = aes_decrypt(c, body, n, buf_raw, half, 0);
    if (k) { u32 sc = pcm_score(buf_raw, k); if (sc < best_s) { best_s = sc; best_n = k; pick = buf_raw; } }
  }
  int enc = pick != body;
  a->votes++; if (!enc) a->vplain++;
  if (a->votes >= 6) {
    a->mode = a->vplain * 2 >= a->votes ? 1 : 2;
    char line[128];
    fmt(line, sizeof line, "[cl] audio %d: the PCM is %s (%d of %d frames said plaintext)", stream, a->mode == 1 ? "plaintext" : "AES/ECB", a->vplain, a->votes);
    c_log(c, 1, line);
  }
  audio_play(c, stream, pick, best_n);
}
static void on_audio(carlife *c, int stream, u32 msgid, const u8 *body, u32 n)
{
  u32 init_id = stream == 0 ? 0x30001 : stream == 1 ? 0x40001 : 0x50002;
  u32 data_id = stream == 0 ? 0x30006 : stream == 1 ? 0x40003 : 0x50003;
  if (msgid == init_id) { audio_init(c, stream, body, n); return; }
  if (msgid == data_id) { audio_data(c, stream, body, n); return; }
  if (stream == 0 && (msgid == 0x30002 || msgid == 0x30003 || msgid == 0x30004)) {
    set_music(c, msgid == 0x30004);
    return;
  }
  if (msgid == 0x40002 || msgid == 0x50004 || msgid == 0x50006) return;      /* TTS end, VR stop / interrupt */
  {
    char line[96]; fmt(line, sizeof line, "[cl] audio %d: message 0x%x %u B", stream, msgid, n);
    c_log(c, 2, line);
  }
}

/* ---- video chunk handling ----
 * The phone splits the H.264 stream into chunks that do not follow NAL boundaries: only a chunk that happens to
 * start with a start code can be recognised by looking at its first bytes. Once the channel is known to be AES/ECB
 * every chunk is decrypted, also the ones in the middle of a NAL (see tests/carlife_probe.py and carone's
 * decryptVideo: "帧中间的分片不一定以起始码开头：已确认加密时无脑按 PKCS5 解"). */
static int annexb_head(const u8 *p, u32 n)
{
  return n >= 3 && p[0] == 0 && p[1] == 0 && (p[2] == 1 || (n >= 4 && p[2] == 0 && p[3] == 1));
}
static void on_video(carlife *c, u32 msgid, const u8 *body, u32 n, u32 ts)
{
  (void)ts;
  if (msgid != M_VIDEO_CHUNK) {
    char line[96]; fmt(line, sizeof line, "[cl] VIDEO message 0x%x %u B", msgid, n); c_log(c, 2, line);
    return;
  }
  if (!n) return;
  if (!c->video_chunks++) {
    char line[128];
    fmt(line, sizeof line, "[cl] the first video chunk has come (%u bytes)", n);
    c_log(c, 1, line);
  }
  const u8 *data = body; u32 dn = n;
  if (c->video_crypto == 0) {
    if (annexb_head(body, n)) {
      c->video_crypto = 2;
      c_log(c, 1, "[cl] the video channel is plaintext");
    } else if (c->encrypted && c->key_len) {
      if ((n & 15) == 0 && n <= c->dec_cap) {
        u32 k = aes_decrypt(c, body, n, c->dec, c->dec_cap, 1);
        if (k && annexb_head(c->dec, k)) { c->video_pad = 1; data = c->dec; dn = k; }
        else {
          k = aes_decrypt(c, body, n, c->dec, c->dec_cap, 0);
          if (k && annexb_head(c->dec, k)) { c->video_pad = 0; data = c->dec; dn = k; }
        }
        if (data != body) {
          c->video_crypto = 1;
          c_log(c, 1, c->video_pad ? "[cl] the video channel is AES/ECB, PKCS#7 padding" : "[cl] the video channel is AES/ECB, whole blocks");
        }
      }
    }
  } else if (c->video_crypto == 1) {
    /* already known to be ciphertext: decrypt every chunk, with or without a start code at its front */
    if ((n & 15) == 0 && n <= c->dec_cap) {
      u32 k = c->video_pad ? aes_decrypt(c, body, n, c->dec, c->dec_cap, 1) : 0;
      if (!k) k = aes_decrypt(c, body, n, c->dec, c->dec_cap, 0);
      if (k) { data = c->dec; dn = k; }
      else if (!c->video_warned) { c->video_warned = 1; c_log(c, 1, "[cl] a video chunk did not decrypt; it is passed on as it is"); }
    } else if (!c->video_warned) {
      char line[160];
      c->video_warned = 1;
      fmt(line, sizeof line, "[cl] a video chunk of %u bytes cannot be decrypted (not a multiple of 16 or too large); passed on as it is", n);
      c_log(c, 1, line);
    }
  }
  if (c->video_crypto == 0 && c->encrypted && c->key_len && !c->video_warned && (n & 15) != 0) {
    c->video_warned = 1;
    c_log(c, 1, "[cl] a video chunk is not a multiple of 16 bytes and has no start code: passed on as it is");
  }
  c->last_video_ms = c_ms(c);
  avc_append(c, data, dn);
}

/* ---- public ---- */
carlife *cl_new(const cl_host *host, const cl_config *cfg, void *(*alloc)(size_t), void (*free_mem)(void *))
{
  carlife *c = alloc(sizeof *c);
  if (!c) return 0;
  memset(c, 0, sizeof *c);
  c->h = *host; c->cfg = *cfg; c->alloc = alloc; c->free_mem = free_mem;
  c->dec_cap = DEC_CAP; c->dec = alloc(c->dec_cap);
  c->avc_cap = AVC_CAP; c->avc = alloc(c->avc_cap);
  c->au_cap = AU_CAP; c->au = alloc(c->au_cap);
  c->pcm_cap = PCM_CAP; c->pcm = alloc(c->pcm_cap);
  rs_set(&c->rsm, 44100, 2, 48000, 2);
  rs_set(&c->rst, 16000, 1, 16000, 1);
  rs_set(&c->rsv, 16000, 1, 16000, 1);
  if (!c->dec || !c->avc || !c->au || !c->pcm) {
    if (c->dec) free_mem(c->dec);
    if (c->avc) free_mem(c->avc);
    if (c->au) free_mem(c->au);
    if (c->pcm) free_mem(c->pcm);
    free_mem(c);
    return 0;
  }
  c->stage = CL_IDLE; c->music_running = -1;
  return c;
}
void cl_free(carlife *c)
{
  if (!c) return;
  if (c->dec) c->free_mem(c->dec);
  if (c->avc) c->free_mem(c->avc);
  if (c->au) c->free_mem(c->au);
  if (c->pcm) c->free_mem(c->pcm);
  c->free_mem(c);
}
void cl_open(carlife *c)
{
  static const u8 hello[4] = { 0x08, 0x04, 0x10, 0x00 };
  c->opened_ms = c_ms(c);
  c->hello_sent = 1; c->stage = CL_HELLO;
  c_log(c, 1, "[cl] -> 0x18001 hello");
  if (!c->h.send) return;
  {
    u8 out[12]; put_be16(out, 4); put_be16(out + 2, 0); put_be32(out + 4, M_HELLO); memcpy(out + 8, hello, 4);
    c->h.send(c->h.ctx, CL_CMD, out, 12);
  }
}
void cl_frame(carlife *c, int ch, u32 msgid, const u8 *body, u32 n, u32 ts)
{
  if (!c || c->failed) return;
  switch (ch) {
  case CL_CMD: on_cmd(c, msgid, body, n); break;
  case CL_VIDEO: on_video(c, msgid, body, n, ts); break;
  case CL_MEDIA: on_audio(c, 0, msgid, body, n); break;
  case CL_TTS: on_audio(c, 1, msgid, body, n); break;
  case CL_VR: on_audio(c, 2, msgid, body, n); break;
  default: break;
  }
}
void cl_tick(carlife *c)
{
  if (!c || c->failed) return;
  u32 now = c_ms(c);
  if (!c->handshake_done && c->hello_sent && c->stage != CL_FAILED && now - c->opened_ms > 20000) {
    fail(c, "[cl] 20 s and the handshake is not done: the phone did not answer, or refused the nonce");
    return;
  }
  if (c->handshake_done && c->last_video_ms && now - c->last_video_ms > 20000 && !c->told_idle) {
    c->told_idle = 1; c_log(c, 1, "[cl] no video chunk for 20 s (the phone may have stopped it)");
  }
}
void cl_touch(carlife *c, int kind, int x, int y)
{
  u32 id;
  u8 body[16], enc[16], frame[32];
  u32 n, total;
  pbuf p;
  if (!c || !c->handshake_done) return;
  if (x < 0) x = 0; if (y < 0) y = 0;
  if (x > 0x2000) x = 0x2000; if (y > 0x2000) y = 0x2000;
  id = kind == 1 ? M_TOUCH_UP : kind == 2 ? M_TOUCH_MOVE : M_TOUCH_DOWN;
  pbi(&p);
  pbu32(&p.w, 1, (u32)x); pbu32(&p.w, 2, (u32)y);
  n = (u32)p.w.n;
  memcpy(body, p.b, n);
  if (c->encrypted && c->key_len) { n = aes_encrypt_pkcs7(c, body, n, enc, sizeof enc); if (!n) return; memcpy(body, enc, n); }
  put_be16(frame, n); put_be16(frame + 2, 0); put_be32(frame + 4, id); memcpy(frame + 8, body, n); total = 8 + n;
  if (c->h.send) c->h.send(c->h.ctx, CL_TOUCH, frame, total);
}
/* the protocol's own hard key codes (CarLife table 10.6-1), not Android's KeyEvent codes: 0x1f play, 0x20 pause */
static void send_hard_key(carlife *c, int code)
{
  pbuf p; pbi(&p); pbu32(&p.w, 1, (u64)code);
  u8 frame[32], body[16], enc[16]; u32 n = (u32)p.w.n;
  if (!code || !c->handshake_done) return;
  memcpy(body, p.b, n);
  if (c->encrypted && c->key_len) { u32 en = aes_encrypt_pkcs7(c, body, n, enc, sizeof enc); if (!en) return; memcpy(body, enc, en); n = en; }
  put_be16(frame, n); put_be16(frame + 2, 0); put_be32(frame + 4, M_TOUCH_KEY); memcpy(frame + 8, body, n);
  if (c->h.send) c->h.send(c->h.ctx, CL_TOUCH, frame, 8 + n);
}
void cl_key(carlife *c, int aa_key)
{
  /* AA_KEY_*: from aa.h - map to the CarLife hard key table (0x68008) */
  int code = 0;
  if (aa_key == AA_KEY_PLAY_PAUSE) code = c->music_running > 0 ? 0x20 : 0x1f;   /* pause (stop) / play (start): set-state, not toggle */
  else if (aa_key == AA_KEY_NEXT) code = 0x10;
  else if (aa_key == AA_KEY_PREVIOUS) code = 0x0f;
  else if (aa_key == AA_KEY_HOME) code = 1;
  else if (aa_key == AA_KEY_BACK) code = 14;
  else if (aa_key == AA_KEY_PLAY) code = 0x1f;
  else if (aa_key == AA_KEY_PAUSE) code = 0x20;
  if (!code || !c->handshake_done) return;
  if (aa_key == AA_KEY_PLAY_PAUSE || aa_key == AA_KEY_PLAY || aa_key == AA_KEY_PAUSE) {
    c->paused_by_car = 0;                               /* the user said it, not the car */
    set_music(c, code == 0x1f);                         /* until 0x10026 says otherwise */
  }
  send_hard_key(c, code);
}
/* The car took its sound away: the phone is told to pause (hard key 0x20, set-state), so that it does not play on unheard.
 * 1: the phone was told, 0: it was not playing anyway, or the link is not up. */
int cl_pause(carlife *c)
{
  if (!c || !c->handshake_done || c->music_running <= 0) return 0;
  c->paused_by_car = 1;
  set_music(c, 0);
  send_hard_key(c, 0x20);
  c_log(c, 1, "[cl] the car took its sound: the phone is told to pause");
  return 1;
}
/* The car's sound is ours again: if the car had paused the phone, tell it to play (hard key 0x1f, set-state).
 * 1: the phone was told, 0: the car had not paused it. */
int cl_play(carlife *c)
{
  if (!c || !c->handshake_done || !c->paused_by_car) return 0;
  c->paused_by_car = 0;
  set_music(c, 1);
  send_hard_key(c, 0x1f);
  c_log(c, 1, "[cl] the car's sound is ours again: the phone is told to play");
  return 1;
}
int cl_playing(const carlife *c) { return c ? c->music_running > 0 : 0; }
void cl_video_again(carlife *c)
{
  if (!c || !c->handshake_done) return;
  c->await_key = 1;
  c->au_len = 0; c->au_open = 0; c->au_idr = 0; c->avc_len = 0;
}
void cl_clear_key(carlife *c) { if (c) c->await_key = 0; }
void cl_drop(carlife *c, const char *why)
{
  if (!c || c->stage == CL_ENDED || c->stage == CL_FAILED) return;
  c->stage = CL_ENDED;
  c->failed = 1;
  if (why) c_log(c, 1, why);
  c_event(c, CL_EV_STAGE, CL_ENDED, 0, why);
}
int cl_stage(const carlife *c) { return c ? c->stage : CL_IDLE; }
int cl_running(const carlife *c) { return c ? c->handshake_done : 0; }
int cl_needs_key(const carlife *c) { return c ? c->await_key : 0; }
u32 cl_video_w(const carlife *c) { return c ? c->vw : 0; }
u32 cl_video_h(const carlife *c) { return c ? c->vh : 0; }

/* carlife_session.c - one CarLife+ connection: the phone's seven ports, the protocol core (core/carlife.c), the picture,
 * the sound and the pages.
 *
 * The phone is the server. It listens on 7240 (commands), 8240 (H.264), 9240 (music), 9241 (directions), 9242 (voice),
 * 9340 (touch) and 9440 (data); the head unit finds it on the Wi-Fi network (net.c: cl_net_find) and connects to each.
 * Xiaomi CarWith, OPPO Car+, vivo Jovi InCar and Baidu CarLife+ all speak this. The connection is over the Wi-Fi network
 * only so far; on the phone the user opens CarWith/Car+/CarLife and starts the wireless connection to this car.
 *
 * All of it runs on the reader thread of usb.c (cl_run); touches, keys and the place of the picture come from the page's
 * thread and take the same lock around the core. Everything the core gives is handed to video.c, sound.c and the pages
 * as Android Auto would hand it over. */
#include "unit.h"
#include "carlife.h"

#define NOSOCK 0xFFFFFFFFu
#define RX_FIRST 65536u
#define RX_MOST (5u * 1024u * 1024u)

/* the same order as enum { CL_CMD, CL_VIDEO, CL_MEDIA, CL_TTS, CL_VR, CL_TOUCH, CL_DATA } in carlife.h */
static const int ports[CL_CHANNELS] = { 7240, 8240, 9240, 9241, 9242, 9340, 9440 };

static carlife *core;
static lock lk;
static volatile int active, stop_asked, broken, auth_refused;
static u32 sock[CL_CHANNELS];
static u8 *rx[CL_CHANNELS];
static u32 rx_len[CL_CHANNELS], rx_cap[CL_CHANNELS];
static u8 tmp_rx[32768];

static volatile int vw, vh;                            /* the phone's picture size */
static int video_on, first_frame;
static int audio_on[3], focus_asked, playing_seen;
static int touch_id = -1;
static char fail_why[180];

/* where the page shows the picture (glass) and where within it the picture is drawn, letter-boxed */
static volatile int gx, gy, gw, gh, dx, dy, dw, dh;

/* ---- callbacks of the core (all on the reader thread, the core's lock held) ---- */
static void on_log(void *ctx, int level, const char *line)
{
  (void)ctx;
  log_line(level <= 0 ? AA_ERROR : level == 1 ? AA_INFO : AA_DETAIL, "%s", line);
}
static u32 on_ms(void *ctx) { (void)ctx; return GetTickCount(); }
static void on_random(void *ctx, u8 *out, u32 n) { (void)ctx; random_bytes(out, n); }
static void on_time(void *ctx, char *out, int cap)
{
  unsigned short t[8] = { 0 };
  (void)ctx;
  GetLocalTime(t);
  fmt(out, cap, "%04u-%02u-%02u-%02u-%02u-%02u", t[0], t[1], t[3], t[4], t[5], t[6]);
}
static void on_send(void *ctx, int ch, const u8 *p, u32 n)
{
  (void)ctx;
  if (ch < 0 || ch >= CL_CHANNELS || sock[ch] == NOSOCK) { broken = 1; return; }
  int k = cl_net_send(sock[ch], p, (int)n, 1200);
  if (k != (int)n) {
    LOG("[cl] sending %u bytes on channel %d failed (%d): the connection is taken as broken", n, ch, k);
    broken = 1;
  }
}
static void on_video_config(void *ctx, const u8 *annexb, u32 n)
{
  (void)ctx;
  video_push(annexb, n, GetTickCount(), 1);
}
static void on_video_frame(void *ctx, const u8 *p, u32 n, u32 ts)
{
  (void)ctx;
  if (!video_on) return;
  if (!first_frame) {
    first_frame = 1;
    LOG("[cl] the first picture has come (%u bytes, %dx%d)", n, (int)vw, (int)vh);
    ui_carlife_video(1);
  }
  video_push(p, n, ts, 0);
}
/* The phone has no audio focus of its own: the car's sound is asked for when it starts to play, and anew when the
 * user presses Play or the phone starts again after the car had paused it. sound.c answers through
 * session_audio_focus -> cl_focus_in: a loss pauses the phone, a gain plays on. */
static void ask_sound(const char *why)
{
  focus_asked = 1;
  LOG("[cl] asking the car for its sound (%s)", why);
  sound_focus(AA_FOCUS_GAIN);
}
static void on_audio(void *ctx, int stream, const u8 *pcm, u32 n)
{
  (void)ctx;
  if (stream < 0 || stream >= 3) return;
  if (!audio_on[stream]) {
    audio_on[stream] = 1;
    LOG("[cl] sound stream %d starts", stream);
    sound_stream(stream, 1);
  }
  if (!focus_asked) ask_sound("the phone plays");
  sound_data(stream, pcm, n);
}
static void on_event(void *ctx, int ev, int a, int b, const char *text)
{
  (void)ctx; (void)b;
  switch (ev) {
  case CL_EV_STAGE:
    if (a == CL_HELLO) ui_carlife(1, 1, "CarLife", "Connecting to the phone ...");
    else if (a == CL_AUTH) ui_carlife(2, 1, "CarLife", "The phone is checking this car ...");
    else if (a == CL_ENCRYPT) ui_carlife(3, 1, "CarLife", "Securing the connection ...");
    else if (a == CL_HANDSHAKE) ui_carlife(4, 1, "CarLife", "Telling the phone about the screen ...");
    else if (a == CL_RUNNING) { sound_runs(); ui_carlife(AA_RUNNING, 1, "CarLife", ""); }
    else if (a == CL_ENDED) { ui_carlife_video(0); ui_carlife(7, 1, "Disconnected", text ? text : ""); }
    else if (a == CL_FAILED) {
      ui_carlife_video(0);
      if (text) { fmt(fail_why, sizeof fail_why, "%s", text); }
      ui_carlife(8, 1, "It did not work", fail_why[0] ? fail_why : "see the log");
    }
    break;
  case CL_EV_VIDEO_FMT:
    if (a > 0 && b > 0) {
      vw = a; vh = b; video_on = 1;
      LOG("[cl] the phone's picture is %dx%d: starting the decoder", a, b);
      video_start(a, b, 0, 0, a, b);
      cl_place(gx, gy, gw, gh);
    }
    break;
  case CL_EV_AUTH:
    if (!a) { auth_refused = 1; LOG("[cl] the phone has refused this head unit (authentication failed)"); }
    break;
  case CL_EV_AUDIO_FMT:
    if (a >= 0 && a < 3 && !audio_on[a]) { audio_on[a] = 1; sound_stream(a, 1); }
    LOG("[cl] audio format, stream %d: %s", a, text ? text : "?");
    break;
  case CL_EV_SONG: {
    char title[170], artist[170];
    int i = 0, j = 0;
    if (!text) break;
    while (text[i] && text[i] != '\t' && i < 169) { title[i] = text[i]; i++; }
    title[i] = 0;
    if (text[i] == '\t') i++;
    while (text[i] && j < 169) artist[j++] = text[i++];
    artist[j] = 0;
    LOG("[cl] now playing: %s - %s", title, artist);
    ui_carlife_song(title, artist);
    break; }
  case CL_EV_PLAYING:
    sound_playing(a);
    ui_carlife_playing(a);
    /* the phone started to play again: the car may have paused it, and it asks for nothing by itself */
    if (a && !playing_seen && focus_asked && !sound_ours) ask_sound("the phone plays again");
    playing_seen = a != 0;
    break;
  }
}
static const cl_host host = { 0, on_log, on_send, on_ms, on_random, on_time, on_video_config, on_video_frame, on_audio, on_event };

/* ---- receive buffers ---- */
static int rx_reserve(int ch, u32 extra)
{
  if (rx_len[ch] + extra <= rx_cap[ch]) return 1;
  u32 cap = rx_cap[ch] ? rx_cap[ch] : RX_FIRST;
  while (cap < rx_len[ch] + extra) cap *= 2;
  if (cap > RX_MOST) return 0;
  u8 *nb = ihu_alloc(cap);
  if (!nb) return 0;
  if (rx_len[ch]) memcpy(nb, rx[ch], rx_len[ch]);
  if (rx[ch]) ihu_free(rx[ch]);
  rx[ch] = nb; rx_cap[ch] = cap;
  return 1;
}
static int rx_parse(int ch)                            /* 0 ok, -1 the stream does not make sense */
{
  u32 off = 0, len = rx_len[ch], hdr = (ch == CL_CMD || ch == CL_TOUCH || ch == CL_DATA) ? 8 : 12;
  for (;;) {
    if (len - off < hdr) break;
    const u8 *b = rx[ch] + off;
    u32 blen, msgid, ts = 0;
    if (hdr == 8) {
      blen = (u32)b[0] << 8 | b[1];
      msgid = (u32)b[4] << 24 | (u32)b[5] << 16 | (u32)b[6] << 8 | b[7];
    } else {
      blen = (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
      ts = (u32)b[4] << 24 | (u32)b[5] << 16 | (u32)b[6] << 8 | b[7];
      msgid = (u32)b[8] << 24 | (u32)b[9] << 16 | (u32)b[10] << 8 | b[11];
    }
    if (blen > 4u * 1024u * 1024u) return -1;
    if (len - off < hdr + blen) break;
    if (core) cl_frame(core, ch, msgid, blen ? b + hdr : 0, blen, ts);
    off += hdr + blen;
  }
  if (off) { memmove(rx[ch], rx[ch] + off, len - off); rx_len[ch] = len - off; }
  return 0;
}
static int rx_append(int ch, const u8 *p, u32 n)
{
  if (!rx_reserve(ch, n)) return 0;
  memcpy(rx[ch] + rx_len[ch], p, n);
  rx_len[ch] += n;
  return 1;
}

/* ---- sockets ---- */
static void close_socks(void)
{
  for (int i = 0; i < CL_CHANNELS; i++) { if (sock[i] != NOSOCK) { cl_net_close(sock[i]); sock[i] = NOSOCK; } }
}
static void free_rx(void)
{
  for (int i = 0; i < CL_CHANNELS; i++) { if (rx[i]) { ihu_free(rx[i]); rx[i] = 0; } rx_len[i] = rx_cap[i] = 0; }
}
static int dial_all(u32 ip, char *why, int cap)
{
  for (int i = 0; i < CL_CHANNELS; i++) {
    /* VR (voice) and DATA are not needed for the picture, the touch or the sound: go on without them when the phone has no such port */
    int optional = i == CL_VR || i == CL_DATA;
    u32 s = NOSOCK; int e = 0, tries = optional ? 1 : 3;
    for (int t = 0; t < tries && s == NOSOCK; t++) {
      s = cl_net_dial(ip, ports[i], 500, &e);
      if (s == NOSOCK && t + 1 < tries) Sleep(t == 0 ? 100 : 250);
    }
    if (s == NOSOCK) {
      if (optional) { LOG("[cl] port %d is not open (error %d): going on without it", ports[i], e); continue; }
      fmt(why, cap, "The phone does not answer on port %d (%s).", ports[i], e == 10061 ? "refused" : "no connection");
      LOG("[cl] port %d: %s, error %d", ports[i], e == 10061 ? "refused" : "no connection", e);
      return 0;
    }
    sock[i] = s;
    LOG("[cl] port %d connected", ports[i]);
  }
  return sock[CL_CMD] != NOSOCK && sock[CL_VIDEO] != NOSOCK && sock[CL_TOUCH] != NOSOCK;
}

/* ---- what the page asks for ---- */
int cl_active(void) { return active; }
void cl_stop(void) { stop_asked = 1; }

void cl_place(int x, int y, int w, int h)
{
  if (w <= 0 || h <= 0) { dx = dy = dw = dh = 0; if (!active) screen_place(0, 0, 0, 0, 10000); return; }
  gx = x; gy = y; gw = w; gh = h;
  if (vw > 0 && vh > 0) {
    int dw_, dh_;
    if (vw * h >= vh * w) { dw_ = w; dh_ = vh * w / vw & ~1; }   /* the sizes are small enough for int */
    else { dh_ = h; dw_ = vw * h / vh & ~1; }
    if (dw_ < 2) dw_ = 2;
    if (dh_ < 2) dh_ = 2;
    dx = x + (w - dw_) / 2; dy = y + (h - dh_) / 2; dw = dw_; dh = dh_;
    screen_place(dx, dy, dw, dh, 10000);
  } else {
    dx = x; dy = y; dw = w; dh = h;
    screen_place(x, y, w, h, 10000);
  }
}
int cl_touch_in(int kind, int id, int x, int y)
{
  if (!active || !core) return 1;
  if (kind == 3) return 1;
  if (x < 0) x = 0; else if (x > 10000) x = 10000;
  if (y < 0) y = 0; else if (y > 10000) y = 10000;
  int g_width = gw, g_height = gh, ox = dx - gx, oy = dy - gy, cw = dw, chh = dh;
  if (g_width <= 0 || g_height <= 0 || cw <= 0 || chh <= 0) return 1;
  int rx_ = x * g_width / 10000 - ox;
  int ry_ = y * g_height / 10000 - oy;
  if (rx_ < 0 || ry_ < 0 || rx_ >= cw || ry_ >= chh) {
    if (kind == 0) return 1;
    if (rx_ < 0) rx_ = 0; else if (rx_ >= cw) rx_ = cw - 1;
    if (ry_ < 0) ry_ = 0; else if (ry_ >= chh) ry_ = chh - 1;
  }
  int vx = rx_ * (vw > 0 ? vw : 1) / cw;
  int vy = ry_ * (vh > 0 ? vh : 1) / chh;
  lock_in(&lk);
  if (core) {
    if (kind == 0) {
      if (touch_id < 0) { touch_id = id; cl_touch(core, 0, vx, vy); }
    } else if (kind == 2) {
      if (id == touch_id) cl_touch(core, 2, vx, vy);
    } else if (kind == 1) {
      if (id == touch_id) { cl_touch(core, 1, vx, vy); touch_id = -1; }
    }
  }
  lock_out(&lk);
  return 1;
}
int cl_key_in(int code)
{
  int plays = 0;
  lock_in(&lk);
  if (core) {
    int key_plays = code == AA_KEY_PLAY || code == AA_KEY_PAUSE || code == AA_KEY_PLAY_PAUSE;
    if (key_plays) playing_seen = 1;                   /* the key is answered below: the phone's own word on it need not ask a second time */
    cl_key(core, code);
    plays = (code == AA_KEY_PLAY || code == AA_KEY_PLAY_PAUSE) && cl_playing(core);
  }
  lock_out(&lk);
  if (plays) ask_sound("play was pressed");            /* the phone asks for nothing: the car's sound is asked for here */
  return 1;
}
/* sound.c tells what the car answered to the phone's wish (session_audio_focus). CarLife has no focus protocol of its
 * own: the car took its sound -> pause the phone (0x20); the sound is ours again -> play on if the car had paused it (0x1f). */
void cl_focus_in(int state, int by_itself)
{
  (void)by_itself;
  lock_in(&lk);
  if (core) {
    if (state == AA_FOCUS_GAIN) cl_play(core);
    else if (state == AA_FOCUS_LOSS) cl_pause(core);
  }
  lock_out(&lk);
}
void cl_video_again_in(void)
{
  lock_in(&lk);
  if (core) cl_video_again(core);
  lock_out(&lk);
}

/* The picture asked of the phone (0x18007). The phone draws for the size it is asked for; an upright screen is
 * asked upright, in its own shape, so that the picture fills it instead of a landscape strip with bars above and
 * below. Whether the phone lays the pages out upright is its own affair: Xiaomi CarWith has a portrait display
 * switch for the car (CarWith > My car > this car), Baidu CarLife+ has its own. If the phone sends something else
 * than asked (0x10008 says so), the picture is letter-boxed into the screen as it comes. */
static void carlife_picture_size(int *pw, int *ph)
{
  int long_side = g_set.resolution == 480 ? 800 : g_set.resolution == 1080 ? 1920 : 1280;
  int fw = g_set.full_w, fh = g_set.full_h;
  if (fw <= 0 || fh <= 0) { fw = 768; fh = 1024; }
  if (fh > fw) {                                       /* an upright screen, as the 9 inch Sensus in the SPA and CMA cars */
    int w = fw, h = fh;
    if (h > long_side) { w = w * long_side / h; h = long_side; }
    w &= ~7; h &= ~7;                                  /* multiples of 8: whole macro-block rows, and even for the scaler */
    if (w < 240) w = 240;
    if (h < 240) h = 240;
    *pw = w; *ph = h;
  } else if (long_side == 800) { *pw = 800; *ph = 480; }
  else if (long_side == 1920) { *pw = 1920; *ph = 1080; }
  else { *pw = 1280; *ph = 720; }
}

/* ---- the session ---- */
static void reset_state(void)
{
  active = 0; broken = 0; auth_refused = 0;
  vw = vh = 0; video_on = 0; first_frame = 0; focus_asked = 0; playing_seen = 1; touch_id = -1;      /* the phone's first word on playing is not "again": on_audio asks for the sound then */
  for (int i = 0; i < 3; i++) audio_on[i] = 0;
  for (int i = 0; i < CL_CHANNELS; i++) { sock[i] = NOSOCK; rx_len[i] = 0; }
  fail_why[0] = 0;
}

int cl_run(void)
{
  static int auto_nonce;                               /* authentication refused with the hex nonce: try the time one after */
  static int inited;
  static int misses;                                   /* rounds in a row that found no phone: the subnet is searched less and less often */
  static u32 last_call;
  int nonce = g_set.carlife_nonce ? 1 : auto_nonce;
  int failed = 0, retry = 0;
  char why[260];
  char end_why[200];
  u32 ip = 0;
  u32 now0 = GetTickCount();

  if (!inited) { inited = 1; lock_init(&lk); }
  if (last_call && now0 - last_call > 60000) misses = 0;      /* CarLife was off for a while: the first look is a first one again */
  last_call = now0 | 1;
  reset_state();
  stop_asked = 0;
  end_why[0] = 0;

  ui_carlife(1, 0, "CarLife", "Looking for the phone on the Wi-Fi network ...");
  LOG("[cl] looking for a phone that listens for CarLife ...");
  if (!cl_net_find(&ip, why, sizeof why)) {
    if (why[0]) ui_carlife(1, 0, "Connect your phone", why);
    LOG("[cl] no phone found: %s", why);
    /* Wait longer after each round that found nothing, so that the whole subnet is not tried every few seconds;
     * "Try again" looks at once. */
    u32 wait = 2000u << (misses < 4 ? misses : 4);      /* 2, 4, 8, 16, 32 s */
    if (misses < 100) misses++;
    u32 from = GetTickCount();
    while (g_set.carlife && (int)(GetTickCount() - from) < (int)wait) {
      if (usb_again_take()) { misses = 0; break; }
      Sleep(100);
    }
    return 0;
  }
  misses = 0;
  LOG("[cl] a phone with CarLife was found on the network");
  ui_carlife(1, 1, "Phone found", "CarLife: connecting to the phone ...");
  if (!dial_all(ip, why, sizeof why)) {
    ui_carlife(8, 1, "It did not work", why);
    close_socks();
    return 0;
  }

  int w, h;
  carlife_picture_size(&w, &h);
  {
    cl_config cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.width = w; cfg.height = h; cfg.fps = g_set.fps == 60 ? 60 : 30; cfg.encryption = 1; cfg.nonce_time = nonce;
    sound_way(1);
    lock_in(&lk);
    core = cl_new(&host, &cfg, ihu_alloc, ihu_free);
    if (!core) {
      lock_out(&lk);
      close_socks();
      ui_carlife(8, 1, "It did not work", "There is no memory for the CarLife session.");
      return 0;
    }
    active = 1;
    LOG("[cl] all %d channels are connected; asking the phone for %dx%d at %d, nonce %s", CL_CHANNELS, w, h, cfg.fps, nonce ? "from the clock" : "random hex");
    cl_open(core);
    lock_out(&lk);
  }

  u32 last_tick = GetTickCount(), last_stat = last_tick;
  int stop = 0;
  while (!stop) {
    u32 ready[8];
    int nr = cl_net_wait(sock, CL_CHANNELS, ready, 8, 50);
    for (int r = 0; r < nr && !stop; r++) {
      int ch = -1;
      for (int i = 0; i < CL_CHANNELS; i++) if (sock[i] == ready[r]) { ch = i; break; }
      if (ch < 0) continue;
      for (int k = 0; k < 16 && !stop; k++) {
        int n = cl_net_recv(sock[ch], tmp_rx, (int)sizeof tmp_rx);
        if (n > 0) {
          if (!rx_append(ch, tmp_rx, (u32)n)) { fmt(end_why, sizeof end_why, "The phone sent more than fits on channel %d.", ch); stop = 1; break; }
          lock_in(&lk);
          int bad = rx_parse(ch);
          lock_out(&lk);
          if (bad) { fmt(end_why, sizeof end_why, "The phone sent something that does not fit the protocol on channel %d.", ch); stop = 1; break; }
        } else if (n == 0) break;
        else { fmt(end_why, sizeof end_why, "The phone closed the connection."); stop = 1; break; }
      }
    }
    u32 now = GetTickCount();
    if (!stop && now - last_tick >= 100) {
      last_tick = now;
      int st;
      lock_in(&lk);
      if (core) cl_tick(core);
      st = core ? cl_stage(core) : CL_FAILED;
      lock_out(&lk);
      if (st == CL_FAILED) {
        failed = 1; stop = 1;
        if (fail_why[0]) fmt(end_why, sizeof end_why, "%s", fail_why);
        break;
      }
      if (st == CL_ENDED) { stop = 1; break; }
      if (broken) { fmt(end_why, sizeof end_why, "The connection to the phone has broken."); stop = 1; break; }
      if (stop_asked) { stop = 1; break; }
      if (!g_set.carlife) { fmt(end_why, sizeof end_why, "CarLife is switched off."); stop = 1; break; }
      if (usb_again_take()) { retry = 1; stop = 1; break; }
      if (now - last_stat >= 5000) {
        last_stat = now;
        LOGD("[cl] running: %dx%d, %s", (int)vw, (int)vh, first_frame ? "picture has come" : "no picture yet");
      }
    }
  }

  /* ---- the end ---- */
  if (failed && auth_refused && !nonce) {
    auto_nonce = 1;
    LOG("[cl] authentication was refused with the random nonce: the next try uses the clock instead");
  }
  lock_in(&lk);
  active = 0;
  if (core) {
    cl_drop(core, end_why[0] ? end_why : "the connection ended");
    cl_free(core);
    core = 0;
  }
  touch_id = -1;
  lock_out(&lk);
  close_socks();
  video_stop();
  if (audio_on[0] || audio_on[1] || audio_on[2] || focus_asked) sound_quiet();
  for (int i = 0; i < 3; i++) audio_on[i] = 0;
  focus_asked = 0; video_on = 0; first_frame = 0;
  free_rx();
  ui_carlife_video(0);
  if (!retry && !stop_asked) {
    if (failed) {
      if (end_why[0]) ui_carlife(8, 1, "It did not work", end_why);
    } else {
      if (!end_why[0]) fmt(end_why, sizeof end_why, "%s", "The connection ended.");
      ui_carlife(7, 1, "Disconnected", end_why);
      LOG("[cl] session over: %s", end_why);
    }
  }
  return failed ? -1 : 0;
}

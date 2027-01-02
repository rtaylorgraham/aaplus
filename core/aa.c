/* aa.c - see aa.h.
 *
 * A frame: channel, flags, length (2 bytes), for the first of several the whole message's length (4 bytes), then the data,
 * encrypted once TLS is up. A message: its number (2 bytes), then a protobuf, or for sound and pictures a time and the data.
 * The numbers of the fields are those that Volvo's own Android Auto on the unit writes (read out of its serialisers). What is said
 * when, and the newer messages, follow OpenAuto Prodigy (libs/prodigy-oaa-protocol), aasdk and Hyundai-Gen15-AA-Mod. */
#include "aa.h"
#include "tls.h"

enum { F_FIRST = 1, F_LAST = 2, F_CONTROL = 4, F_CRYPT = 8 };
enum { CH_CONTROL, CH_VIDEO, CH_INPUT, CH_SENSOR, CH_MEDIA, CH_GUIDANCE, CH_SPEECH, CH_MIC, CH_BLUETOOTH, CH_NAVIGATION, CH_PLAYBACK, CH_MAP, CH_MAP_INPUT, CH_NONE, CH_WIFI, CHANNELS };
static const char *const channel_name[CHANNELS] = { "control", "video", "input", "sensors", "media sound", "guidance sound", "speech sound", "microphone", "bluetooth", "navigation", "playback", "map", "map input", "?", "hotspot" };
static int streams(int ch) { return ch == CH_VIDEO || ch == CH_MAP || (ch >= CH_MEDIA && ch <= CH_MIC); }

/* channel 0, and any channel when the frame says "control" */
enum { M_VERSION = 1, M_VERSION_ANSWER, M_TLS, M_AUTH, M_DISCOVER, M_SERVICES, M_OPEN, M_OPENED, M_CLOSE, M_PING = 11, M_PONG, M_NAV_ASK, M_NAV_FOCUS,
       M_BYE, M_BYE_ANSWER, M_VOICE, M_AUDIO_ASK, M_AUDIO_FOCUS };
/* sound, pictures, microphone */
enum { S_DATA = 0, S_CONFIG_DATA = 1, S_SETUP = 0x8000, S_START, S_STOP, S_CONFIG, S_ACK, S_MIC_ASK, S_MIC_ANSWER, S_VIDEO_ASK, S_VIDEO_FOCUS, S_LAYOUT, S_LAYOUT_PHONE, S_THEME = 0x8011, S_THEME_ANSWER };
enum { I_REPORT = 0x8001, I_BIND, I_BOUND };
enum { X_ASK = 0x8001, X_ANSWER, X_BATCH };            /* sensors */
enum { W_ASK = 0x8001, W_HOTSPOT };                    /* the hotspot */
enum { SENSOR_LOCATION = 1, SENSOR_NIGHT = 10, SENSOR_DRIVING = 13 };
enum { PLAIN = 1, AAC_ADTS = 4 };                      /* codings of sound */

static const char *message_name(int ch, int control, int id)
{
  static const char *const c[] = { "?", "version", "version answer", "TLS", "authentication", "service discovery", "services", "open channel", "channel opened", "close channel",
    "?", "ping", "ping answer", "navigation focus wanted", "navigation focus", "goodbye", "goodbye answer", "voice session", "sound focus wanted", "sound focus",
    "car devices wanted", "car devices", "user switch", "battery", "calls possible", "user switch answer", "services update" };
  static const char *const m[] = { "setup", "start", "stop", "config", "ack", "microphone wanted", "microphone answer", "screen wanted", "screen focus", "layout", "the phone's layout" };
  if (ch == CH_CONTROL || control) return id < (int)(sizeof c / sizeof *c) ? c[id] : id == 0xFF ? "UNEXPECTED MESSAGE" : id == 0xFFFF ? "FRAMING ERROR" : "?";
  if (streams(ch)) return id == 0 ? "data" : id == 1 ? "codec settings" : id >= 0x8000 && id < 0x800B ? m[id - 0x8000] : id == S_THEME ? "theme" : id == S_THEME_ANSWER ? "theme answer" : "?";
  if (ch == CH_INPUT || ch == CH_MAP_INPUT) return id == I_REPORT ? "input" : id == I_BIND ? "keys wanted" : id == I_BOUND ? "keys" : "?";
  if (ch == CH_WIFI) return id == W_ASK ? "hotspot wanted" : id == W_HOTSPOT ? "hotspot" : "?";
  if (ch == CH_SENSOR) return id == X_ASK ? "sensor wanted" : id == X_ANSWER ? "sensor answer" : id == X_BATCH ? "sensor values" : "?";
  return "";
}

typedef struct message { struct message *next; u8 ch, flags; u32 n, at; u8 data[4]; } message;
typedef struct { u8 *b; u32 n, cap, total; int open, busy; } channel;

struct aa {
  aa_host host;
  void *(*alloc)(size_t);
  void (*release)(void *);
  aa_config conf;
  identity id;
  tls tls;
  int stage, tls_on, plain_done, greeted_again, talking, voice_try, bluetooth_asked;
  char phone_bt[18];                                   /* the phone's own address in Bluetooth, as it told it with its question; never in a log */
  u8 flight[8192];                                     /* what TLS says in one go, see push_tls */
  u32 flight_n;
  u32 voice_at;
  /* coming in */
  u8 frame[8 + 65536];
  u32 have;
  channel ch[CHANNELS];
  int cur;                                             /* the channel of the frame being decrypted */
  /* going out: a queue in one ring of memory */
  u8 *ring;
  u32 ring_at, ring_from;
  message *first, *last;
  u8 plain[AA_FRAME_OUT];
  /* the channels */
  int session[CHANNELS];
  int map_on, map_set, map_told;                       /* wanted; the phone has set it up; what it was told: 1 the map is seen, 0 it is not */
  int below, below_told, layout_trouble, theme_told, theme_trouble;   /* aa_layout */
  u32 video_at, sent_at, theme_at;                     /* when the picture started, when the last layout went, when one with another theme did */
  u32 layout_at;
  char lanes[64];                                      /* as last told */
  int exit;                                            /* the same: of the roundabout ahead, 0: none */
  int exit_angle;                                      /* and the angle that came with it */
  u32 pictures;                                        /* of turns, so far: the first are told to the log */
  u32 input_ms; u64 input_now, input_us;               /* the time of touches and keys, see input_time */
  int video_focus, video_started, mic_open, mic_unacked, mic_window, mic_acked;
  int driving, night, want_driving, want_night;
  int location, want_location, placed, lat, lon;       /* offered; asked for; whether a position has come, and the last one */
  int focus_wanted; u32 focus_at;
  /* time */
  u32 started, heard, pinged, stage_at, summed, mic_at;
  int ping_open;
  aa_counts n, before;
  u32 told[CHANNELS];
  struct { u16 id; u8 ch, out, control; u32 at, n; } kind[56];      /* when each kind of message last came or went, for the log at the end */
  int kinds;
};
#define RING (512 * 1024u)

/* ---- the log ---- */
static void say(aa *s, int level, const char *f, ...)
{
  char line[900];
  va_list ap;
  va_start(ap, f);
  fmt_v(line, sizeof line, f, ap);
  va_end(ap);
  s->host.log(s->host.ctx, level, line);
}
static void tls_log(void *ctx, const char *text) { say(ctx, AA_INFO, "[tls] %s", text); }

/* the last of every kind of message, newest first: what a connection was doing when it broke */
static void note(aa *s, int out, int ch, int control, int id)
{
  int i = 0;
  while (i < s->kinds && !(s->kind[i].id == id && s->kind[i].ch == ch && s->kind[i].out == out && s->kind[i].control == control)) i++;
  if (i == s->kinds) {
    if (i == (int)(sizeof s->kind / sizeof *s->kind)) return;
    s->kinds++;
    s->kind[i].id = (u16)id; s->kind[i].ch = (u8)ch; s->kind[i].out = (u8)out; s->kind[i].control = (u8)control; s->kind[i].n = 0;
  }
  s->kind[i].at = s->host.ms(s->host.ctx); s->kind[i].n++;
}
static void tell_kinds(aa *s, u32 now)
{
  char t[800];
  int o = 0, k = 0;
  say(s, AA_DETAIL, "[aa] at the end: the last word from the phone %u ms ago, the last ping %u ms ago and %s, %u messages waiting to go out", now - s->heard, now - s->pinged, s->ping_open ? "not answered" : "answered", s->n.queued);
  for (; k < s->kinds; k++) {
    int b = -1;
    for (int i = 0; i < s->kinds; i++) if (s->kind[i].n && (b < 0 || now - s->kind[i].at < now - s->kind[b].at)) b = i;
    if (b < 0) break;
    o += fmt(t + o, (int)sizeof t - o, "%s%s %s %s, %u ms ago, %u in all", o ? "; " : "", s->kind[b].out ? ">" : "<", channel_name[s->kind[b].ch], message_name(s->kind[b].ch, s->kind[b].control, s->kind[b].id), now - s->kind[b].at, s->kind[b].n);
    s->kind[b].n = 0;
    if (o > 600) { say(s, AA_DETAIL, "[aa] %s", t); o = 0; }
  }
  if (o) say(s, AA_DETAIL, "[aa] %s", t);
  s->kinds = 0;
}

static const char *const stage_name[] = { "idle", "greeting the phone", "TLS handshake", "authentication", "waiting for the phone's questions", "opening channels", "running", "ended", "failed" };
static void set_stage(aa *s, int stage, const char *why)
{
  if (s->stage == stage) return;
  u32 now = s->host.ms(s->host.ctx);
  say(s, stage == AA_FAILED ? AA_ERROR : AA_INFO, "[aa] stage: %s -> %s after %u ms%s%s", stage_name[s->stage], stage_name[stage], now - s->stage_at, why ? ": " : "", why ? why : "");
  if (stage >= AA_ENDED && s->stage == AA_RUNNING) tell_kinds(s, now);
  if (stage >= AA_ENDED && s->layout_at) {             /* twice an end right after it: this phone does not bear it */
    if (now - s->layout_at < 3000 && s->layout_trouble < 2 && ++s->layout_trouble == 2) say(s, AA_ERROR, "[aa] the phone went twice after a new layout: it is not sent one again");
    s->layout_at = 0;
  }
  if (stage >= AA_ENDED && s->theme_at) {              /* seen in a car: asked for another theme, the phone said nothing more at all. Once is enough */
    if (now - s->theme_at < 12000) { s->theme_trouble = 1; say(s, AA_ERROR, "[aa] the phone went right after it was asked for another theme: it is not asked that again while it is connected"); }
    s->theme_at = 0;
  }
  s->stage = stage; s->stage_at = now;
  if (stage == AA_ENDED || stage == AA_FAILED) { s->first = s->last = 0; }
  s->host.event(s->host.ctx, AA_EV_STAGE, stage, 0, why ? why : "");
}
static int live(const aa *s) { return s->stage >= AA_VERSION && s->stage <= AA_RUNNING; }
static void event(aa *s, int e, int a, int b, const char *text) { s->host.event(s->host.ctx, e, a, b, text ? text : ""); }

/* ---- going out ---- */
/* messages lie one behind the other in the ring and leave in the same order; a gap at its end is skipped */
static message *room_for(aa *s, u32 n)
{
  u32 need = (u32)((sizeof(message) + n + 7) & ~7u);
  if (!s->first) s->ring_at = s->ring_from = 0;
  if (!s->first || s->ring_at > s->ring_from) {
    if (RING - s->ring_at >= need) goto fits;
    if (s->first && s->ring_from > need) { s->ring_at = 0; goto fits; }
    return 0;
  }
  if (s->ring_from - s->ring_at <= need) return 0;
fits:;
  message *m = (message *)(void *)(s->ring + s->ring_at);
  s->ring_at += need;
  return m;
}

static void post(aa *s, int ch, int flags, int id, const u8 *p, int n)
{
  static const u8 none[1];
  if (!live(s)) return;
  if (n < 0) { say(s, AA_ERROR, "[aa] a message of ours did not fit: %s, %s", channel_name[ch], message_name(ch, flags & F_CONTROL, id)); return; }
  message *m = room_for(s, (u32)n + 2);
  if (!m) { say(s, AA_ERROR, "[aa] the phone takes nothing any more, dropped: %s, %s", channel_name[ch], message_name(ch, flags & F_CONTROL, id)); return; }
  m->next = 0; m->ch = (u8)ch; m->flags = (u8)flags; m->n = (u32)n + 2; m->at = 0;
  m->data[0] = (u8)(id >> 8); m->data[1] = (u8)id;
  memcpy(m->data + 2, n ? p : none, (size_t)n);
  if (s->last) s->last->next = m; else s->first = m;
  s->last = m;
  s->n.queued++;
  note(s, 1, ch, (flags & F_CONTROL) != 0, id);
  int often = id == I_REPORT || id == S_ACK || id == M_PING || id == M_PONG || (ch == CH_MIC && id == S_DATA)
           || (ch == CH_SENSOR && id == X_BATCH && n > 0 && p[0] == (SENSOR_LOCATION << 3 | 2));      /* where the car is stays out of the log */
  if (!often) {
    char t[700];
    if (ch == CH_CONTROL && (id == M_TLS || id == M_VERSION)) say(s, AA_DETAIL, "[aa] > %s, %d bytes", message_name(ch, 1, id), n);
    else { pb_text(t, sizeof t, p, (u32)n); say(s, AA_DETAIL, "[aa] > %s: %s (%x) %s", channel_name[ch], message_name(ch, flags & F_CONTROL, id), id, t); }
  }
  s->host.wake(s->host.ctx);
}
static void send_pb(aa *s, int ch, int id, const pbw *w) { post(s, ch, F_CRYPT, id, w->b, w->n); }
static void flush_tls(aa *s) { if (s->flight_n) post(s, CH_CONTROL, 0, M_TLS, s->flight, (int)s->flight_n); s->flight_n = 0; }
static void send_tls(void *ctx, const u8 *p, u32 n)
{
  aa *s = ctx;
  if (n > sizeof s->flight - s->flight_n) flush_tls(s);
  if (n > sizeof s->flight) { post(s, CH_CONTROL, 0, M_TLS, p, (int)n); return; }
  memcpy(s->flight + s->flight_n, p, n);
  s->flight_n += n;
}
/* What TLS says in one go is one message, however many records it is: an ATOTO CB6A (a box that is a phone to the car) answered the first of
 * three with status -3, seen on a cable. */
static int push_tls(aa *s, const u8 *p, u32 n, void (*got)(void *, const u8 *, u32))
{
  int bad = tls_push(&s->tls, p, n, send_tls, got);
  flush_tls(s);
  return bad;
}
static void discard(void *ctx, const u8 *p, u32 n);
static void send_int(aa *s, int ch, int flags, int id, int field, int v)
{
  u8 b[16]; pbw w;
  pb_init(&w, b, sizeof b);
  pb_int(&w, field, v);
  post(s, ch, flags, id, w.b, w.n);
}

#define PLAIN_MOST 0x3C00
int aa_next_out(aa *s, u8 *out, int cap)
{
  message *m = s->first;
  if (!m || cap < AA_FRAME_OUT) return 0;
  u32 left = m->n - m->at, n = left > PLAIN_MOST ? PLAIN_MOST : left;
  int flags = (m->flags & (F_CONTROL | F_CRYPT)) | (m->at ? 0 : F_FIRST) | (n == left ? F_LAST : 0), h = 4;
  if ((flags & (F_FIRST | F_LAST)) == F_FIRST) { out[4] = (u8)(m->n >> 24); out[5] = (u8)(m->n >> 16); out[6] = (u8)(m->n >> 8); out[7] = (u8)m->n; h = 8; }
  int len = (int)n;
  if (flags & F_CRYPT) {
    len = tls_encrypt(&s->tls, m->data + m->at, n, out + h, (u32)(cap - h));
    if (len < 0) {
      char e[200];
      set_stage(s, AA_FAILED, tls_error(&s->tls, e, sizeof e));
      return 0;
    }
  } else memcpy(out + h, m->data + m->at, n);
  out[0] = m->ch; out[1] = (u8)flags; out[2] = (u8)(len >> 8); out[3] = (u8)len;
  m->at += n;
  if (m->at == m->n) {
    s->first = m->next;
    if (!s->first) s->last = 0;
    s->ring_from = s->first ? (u32)((u8 *)s->first - s->ring) : s->ring_at;
    s->n.queued--;
  }
  s->n.out_bytes += (u32)(h + len);
  return h + len;
}

/* ---- what we are, for the phone ---- */
static void add_service(pbw *all, int id, int field, const pbw *what)
{
  u8 b[600]; pbw w;
  pb_init(&w, b, sizeof b);
  pb_int(&w, 1, id);
  pb_sub(&w, field, what);
  pb_sub(all, 1, &w);
}
static void audio_format(pbw *w, int field, int rate, int channels)
{
  u8 b[24]; pbw a;
  pb_init(&a, b, sizeof b);
  pb_int(&a, 1, rate); pb_int(&a, 2, 16); pb_int(&a, 3, channels);
  pb_sub(w, field, &a);
}

/* A phone sends pictures in a few sizes only. Any other is the middle of one of them, with the rest left empty. By the number of points. */
int aa_map_coded(int w, int h, int *coded_w, int *coded_h)
{
  static const struct { int id, w, h; } has[] = { { 1, 800, 480 }, { 2, 1280, 720 }, { 6, 720, 1280 }, { 3, 1920, 1080 }, { 7, 1080, 1920 } };
  for (unsigned i = 0; i < sizeof has / sizeof *has; i++)
    if (w > 0 && h > 0 && w <= has[i].w && h <= has[i].h) { if (coded_w) *coded_w = has[i].w; if (coded_h) *coded_h = has[i].h; return has[i].id; }
  return 0;
}

static int map_wide(const aa_config *c) { return c->map_pic_w ? c->map_pic_w : c->map_w; }      /* what is used of the map's picture */
static int map_high(const aa_config *c) { return c->map_pic_w ? c->map_pic_h : AA_MAP_H; }

/* What of a picture is not to be used, in the newer way. A phone that finds this no longer looks at the two margins beside it, so they are in it again. */
static void more_of_it(pbw *v, int margin_w, int margin_h, int edge_x, int edge_top, int edge_y, int ours, int theme)     /* ours: what the phone leaves out as we show it. 1 the clock, 5 the next turn */
{
  u8 a[80], b[24]; pbw all, side;
  pb_init(&all, a, sizeof a);
  for (int i = 1; i <= (edge_x || edge_top || edge_y ? 3 : 1); i++) {      /* 1: nothing is drawn there; 2 and 3: drawn, but nothing that has to be read */
    int x = i == 1 ? margin_w / 2 : edge_x, top = i == 1 ? margin_h / 2 : edge_top;
    pb_init(&side, b, sizeof b);
    pb_int(&side, 1, top); pb_int(&side, 2, i == 1 ? margin_h - top : edge_y); pb_int(&side, 3, x); pb_int(&side, 4, i == 1 ? margin_w - x : x);
    pb_sub(&all, i, &side);
  }
  if (theme >= 0) pb_int(&all, 4, theme);              /* 0 as the night sensor says, 1 light, 2 dark; -1: not named at all */
  if (ours) pb_int(&all, 5, ours);
  pb_sub(v, 11, &all);
}

static int theme(aa *s) { return (s->conf.ui_theme == 1 || s->conf.ui_theme == 2) && s->conf.protocol >= 43 ? s->night ? 2 : 1 : 0; }
static int themed(aa *s) { return s->conf.ui_theme && s->conf.protocol >= 43; }      /* a theme is named to the phone at all; with ui_theme 3 it is 0, "automatic" */      /* what the phone is to draw its own bars and menus in; the map goes by the night sensor */
static int hands_over(const aa_config *c) { return c->bluetooth[0] && c->wifi_address[0] && c->wifi_name[0] && c->wifi_key[0]; }
static void send_hotspot(aa *s)                        /* asked for or not: a phone may only keep what it is given */
{
  const aa_config *c = &s->conf;
  u8 b[160]; pbw w;
  pb_init(&w, b, sizeof b);
  pb_str(&w, 1, c->wifi_key); pb_int(&w, 2, 5); pb_str(&w, 3, c->wifi_name);     /* 5: WPA2, personal. Over Bluetooth the same is 8, see join.c */
  if (c->wifi_channel) pb_int(&w, 4, c->wifi_channel);
  pb_int(&w, 5, 1);                                    /* on only while a phone needs it */
  send_pb(s, CH_WIFI, W_HOTSPOT, &w);
  memset(b, 0, sizeof b);
}
static void send_services(aa *s)
{
  static u8 all_b[2048];
  u8 b[600], b2[200]; pbw all, w, v;
  const aa_config *c = &s->conf;
  pb_init(&all, all_b, sizeof all_b);

  /* pictures */
  pb_init(&v, b2, sizeof b2);
  pb_int(&v, 1, c->width == 720 ? 6 : c->width == 1920 ? 3 : c->width == 1280 ? 2 : 1);     /* 6: 720x1280, upright */
  pb_int(&v, 2, c->fps == 60 ? 1 : 2);
  pb_int(&v, 3, c->margin_w);
  pb_int(&v, 4, c->margin_h);
  pb_int(&v, 5, c->dpi);
  pb_int(&v, 7, 800);                                  /* mm from the eyes to the screen, as the stock app says */
  pb_int(&v, 9, c->dpi);
  pb_int(&v, 10, 3);                                   /* H.264, for phones that look here */
  s->theme_told = theme(s);
  if (c->protocol >= 43 && (c->hide_clock || c->ui_theme)) more_of_it(&v, c->margin_w, c->margin_h, 0, 0, 0, c->hide_clock ? 1 : 0, themed(s) ? s->theme_told : -1);      /* its bars light or dark: seen in a car, a phone told day drew its map light and its bars dark */
      /* from 4.3 on the clock is left out for this, and no longer for field 13 below */
  pb_init(&w, b, sizeof b);
  pb_int(&w, 1, 3);                                    /* H.264 */
  pb_sub(&w, 4, &v);
  pb_int(&w, 5, 1);                                    /* also during a call */
  if (c->map_dpi && c->map_beside) { pb_int(&w, 6, 0); pb_int(&w, 7, 0); }      /* screen 0, the main one */
  add_service(&all, CH_VIDEO, 3, &w);

  /* the map for the driver display: a second screen, of the kind "cluster", as LIVI offers it; with keys of its own, of which there are none */
  if (c->map_dpi) {
    int cw = AA_MAP_W, ch = AA_MAP_H, size = c->map_pic_w ? aa_map_coded(c->map_pic_w, c->map_pic_h, &cw, &ch) : 0;
    int beside = size ? cw - c->map_pic_w : AA_MAP_W - c->map_w, above = size ? ch - c->map_pic_h : 0;      /* what of it is left empty, both sides together */
    pb_init(&v, b2, sizeof b2);
    pb_int(&v, 1, size ? size : 1); pb_int(&v, 2, 2);  /* 800x480 unless another picture is asked for; 30 */
    pb_int(&v, 3, beside); pb_int(&v, 4, above);
    pb_int(&v, 5, c->map_dpi);
    if (c->map_beside) { pb_int(&v, 7, 800); pb_int(&v, 9, c->map_dpi); } else pb_int(&v, 8, 10000);
    pb_int(&v, 10, 3);
    more_of_it(&v, beside, above, c->map_edge_x, c->map_edge_top, c->map_edge_y, c->map_no_card ? 5 : 0, c->map_theme ? c->map_theme : -1);      /* 5: turns are shown by the car, so the phone leaves its card out. Said only if that is wanted: from 3.8.23 to 3.8.30 it was said to every phone, and the app's own card was gone */
    pb_init(&w, b, sizeof b);
    pb_int(&w, 1, 3);
    pb_sub(&w, 4, &v);
    if (c->map_beside) pb_int(&w, 5, 1);               /* also during a call */
    pb_int(&w, 6, 1); pb_int(&w, 7, 1);                /* screen 1; a cluster */
    add_service(&all, CH_MAP, 3, &w);
    pb_init(&w, b, sizeof b);
    if (c->map_touch) { pb_init(&v, b2, sizeof b2); pb_int(&v, 1, map_wide(c)); pb_int(&v, 2, map_high(c)); pb_int(&v, 3, 1); pb_sub(&w, 2, &v); }
    pb_int(&w, 5, 1);
    add_service(&all, CH_MAP_INPUT, 4, &w);
  }

  /* touches and keys */
  static const int keys[] = { AA_KEY_HOME, AA_KEY_BACK, AA_KEY_CALL_END, AA_KEY_SEARCH, AA_KEY_PLAY_PAUSE, AA_KEY_NEXT, AA_KEY_PREVIOUS, AA_KEY_PLAY, AA_KEY_PAUSE, AA_KEY_ASSIST };
  pb_init(&v, b2, sizeof b2);
  pb_int(&v, 1, c->touch_w); pb_int(&v, 2, c->touch_h); pb_int(&v, 3, 1);
  pb_init(&w, b, sizeof b);
  pb_packed(&w, 1, keys, sizeof keys / sizeof *keys);
  pb_sub(&w, 2, &v);
  add_service(&all, CH_INPUT, 4, &w);

  /* sensors */
  pb_init(&w, b, sizeof b);
  static const int sensors[] = { SENSOR_DRIVING, SENSOR_NIGHT, SENSOR_LOCATION };
  for (int i = 0; i < (c->location ? 3 : 2); i++) { pb_init(&v, b2, sizeof b2); pb_int(&v, 1, sensors[i]); pb_sub(&w, 1, &v); }
  add_service(&all, CH_SENSOR, 2, &w);

  /* the three sounds. A service names one coding only */
  static const struct { int ch, type, rate, channels; } sounds[] = { { CH_MEDIA, 3, 48000, 2 }, { CH_GUIDANCE, 1, 16000, 1 }, { CH_SPEECH, 2, 16000, 1 } };
  for (int i = 0; i < 3; i++) {
    pb_init(&w, b, sizeof b);
    pb_int(&w, 1, c->aac && sounds[i].ch == CH_MEDIA ? AAC_ADTS : PLAIN); pb_int(&w, 2, sounds[i].type);
    audio_format(&w, 3, sounds[i].rate, sounds[i].channels);
    pb_int(&w, 5, 1);
    add_service(&all, sounds[i].ch, 3, &w);
  }
  if (c->mic) {
    pb_init(&w, b, sizeof b);
    pb_int(&w, 1, 1);
    audio_format(&w, 2, 16000, 1);
    pb_int(&w, 3, 1);
    add_service(&all, CH_MIC, 5, &w);
  }
  if (c->bluetooth[0]) {
    static const int ways[] = { 4, 3 };                /* numeric comparison, PIN */
    pb_init(&w, b, sizeof b);
    pb_str(&w, 1, c->bluetooth);
    pb_packed(&w, 2, ways, 2);
    add_service(&all, CH_BLUETOOTH, 6, &w);
  }
  if (hands_over(c)) { pb_init(&w, b, sizeof b); pb_str(&w, 1, c->wifi_address); add_service(&all, CH_WIFI, 14, &w); }
  pb_init(&w, b, sizeof b);
  pb_int(&w, 1, 1000);
  if (c->turn_pictures) {                              /* turns with the navigation app's own picture: 256x256, as other head units ask for it */
    u8 o[24]; pbw opt;
    pb_init(&opt, o, sizeof o);
    pb_int(&opt, 1, 256); pb_int(&opt, 2, 256); pb_int(&opt, 3, 16); pb_int(&opt, 4, 255);
    pb_int(&w, 2, 1); pb_sub(&w, 3, &opt);
  } else pb_int(&w, 2, 2);                             /* turns as numbers, not as pictures */
  add_service(&all, CH_NAVIGATION, 8, &w);
  pb_init(&w, b, sizeof b);
  add_service(&all, CH_PLAYBACK, 9, &w);

  pb_str(&all, 2, "Volvo"); pb_str(&all, 3, "Sensus"); pb_str(&all, 4, "2017"); pb_str(&all, 5, "aaprodigy");
  pb_int(&all, 6, c->right_hand_drive ? 1 : 0);
  pb_str(&all, 7, "Volvo"); pb_str(&all, 8, c->name); pb_str(&all, 9, c->version); pb_str(&all, 10, c->version);
  pb_int(&all, 11, 0);
  if (c->hide_clock) pb_int(&all, 13, 1);
  pb_str(&all, 14, c->name);
  pb_int(&all, 15, 0);
  send_pb(s, CH_CONTROL, M_SERVICES, &all);
}

/* ---- sensors ---- */
static void send_sensor(aa *s, int type, int value)
{
  u8 b[32], b2[16]; pbw w, v;
  if (!s->ch[CH_SENSOR].open) return;
  pb_init(&v, b2, sizeof b2); pb_int(&v, 1, value);
  pb_init(&w, b, sizeof b); pb_sub(&w, type, &v);      /* the field of a batch has the sensor's own number */
  send_pb(s, CH_SENSOR, X_BATCH, &w);
}
void aa_driving(aa *s, int bits) { if (s->driving == bits) return; s->driving = bits; say(s, AA_INFO, "[aa] driving restriction %d", bits); if (s->want_driving) send_sensor(s, SENSOR_DRIVING, bits); }
static void send_layout(aa *s);
void aa_night(aa *s, int night) { if (s->night == night) return; s->night = night; if (s->want_night) send_sensor(s, SENSOR_NIGHT, night); }      /* the theme follows from aa_tick, see send_layout */

/* latitude and longitude only: how exact it is, the height, the speed and the direction may be left out, and what the car says of them is not known yet */
static void send_location(aa *s)
{
  u8 b[40], b2[32]; pbw w, v;
  if (!s->ch[CH_SENSOR].open || !s->want_location || !s->placed) return;
  pb_init(&v, b2, sizeof b2); pb_int(&v, 2, s->lat); pb_int(&v, 3, s->lon);
  pb_init(&w, b, sizeof b); pb_sub(&w, SENSOR_LOCATION, &v);
  send_pb(s, CH_SENSOR, X_BATCH, &w);
}
void aa_location(aa *s, int lat_e7, int lon_e7) { s->placed = 1; s->lat = lat_e7; s->lon = lon_e7; send_location(s); }

/* ---- messages ---- */
static void on_control(aa *s, int ch, int id, const u8 *p, u32 n)
{
  u8 b[64]; pbw w;
  pbr r;
  char t[260];
  pb_init(&w, b, sizeof b);
  switch (id) {
  case M_VERSION_ANSWER: {
    int major = n >= 2 ? p[0] << 8 | p[1] : -1, minor = n >= 4 ? p[2] << 8 | p[3] : -1, status = n >= 6 ? p[4] << 8 | p[5] : 0;
    say(s, AA_INFO, "[aa] the phone speaks version %d.%d, status %x", major, minor, status);
    if (s->stage != AA_VERSION) return;
    if (status) { fmt(t, sizeof t, "the phone refuses our version (status %x)", status); set_stage(s, AA_FAILED, t); return; }
    if (!s->id.key_type) say(s, AA_ERROR, "[aa] we have no certificate to show");
    set_stage(s, AA_TLS, 0);
    tls_start(&s->tls, &s->id, s->conf.seed, tls_log, s);
    s->flight_n = 0;
    if (push_tls(s, 0, 0, discard) < 0) set_stage(s, AA_FAILED, tls_error(&s->tls, t, sizeof t));
    return;
  }
  case M_TLS:
    if (s->stage != AA_TLS) { say(s, AA_ERROR, "[aa] TLS data at the wrong time"); return; }
    if (push_tls(s, p, n, discard) < 0)      /* what a phone sends encrypted right behind its handshake is not sent back to it in the open */ { set_stage(s, AA_FAILED, tls_error(&s->tls, t, sizeof t)); return; }
    if (!tls_ready(&s->tls)) return;
    say(s, AA_INFO, "[tls] encrypted: %s; our certificate was %s", tls_cipher(&s->tls, t, sizeof t), s->tls.asked ? "asked for" : "NOT asked for");
    pb_int(&w, 1, 0);
    set_stage(s, AA_AUTH, 0);
    post(s, CH_CONTROL, 0, M_AUTH, w.b, w.n);
    s->tls_on = 1;
    return;
  case M_AUTH: {
    int status = (int)pb_get(p, n, 1, 0);
    if (status) { fmt(t, sizeof t, "the phone refuses us, status %d%s", status, status < 0 ? " (it does not accept our certificate, or not our values)" : ""); set_stage(s, AA_FAILED, t); }
    return;
  }
  case M_DISCOVER:
    pb_read(&r, p, n);
    t[0] = 0;
    while (pb_next(&r)) if ((r.field == 4 || r.field == 5) && r.type == 2) {
      int l = (int)strlen(t), k = 0;
      if (l >= 120) break;                             /* a phone with hundreds of such fields: each one more put a space further on, past the end of t */
      if (l) t[l++] = ' ';
      for (; k < (int)r.len && l < 120; k++) t[l++] = (char)r.data[k];
      t[l] = 0;
    }
    say(s, AA_INFO, "[aa] accepted: the phone asks what we have");       /* its name stays out of the log */
    event(s, AA_EV_PHONE, 0, 0, t);
    set_stage(s, AA_DISCOVERY, 0);
    send_services(s);
    set_stage(s, AA_CHANNELS, 0);
    return;
  case M_OPEN: {
    int service = (int)pb_get(p, n, 2, 0), known = ch > 0 && ch < CHANNELS;
    if (service != ch) say(s, AA_ERROR, "[aa] channel %d opened for service %d", ch, service);
    if (known) { s->ch[ch].open = 1; say(s, AA_INFO, "[aa] channel open: %s", channel_name[ch]); }
    if (known) send_int(s, ch, F_CONTROL | F_CRYPT, M_OPENED, 1, 0);
    if (ch == CH_WIFI && hands_over(&s->conf)) { say(s, AA_INFO, "[aa] the phone takes the car's hotspot, for the next time without a cable"); send_hotspot(s); }
    return;
  }
  case M_CLOSE: if (ch > 0 && ch < CHANNELS) { s->ch[ch].open = 0; say(s, AA_INFO, "[aa] channel closed: %s", channel_name[ch]); } return;
  case M_PING: pb_u64(&w, 1, pb_get(p, n, 1, 0)); post(s, CH_CONTROL, 0, M_PONG, w.b, w.n); return;     /* pings go in the clear */
  case M_PONG: s->ping_open = 0; s->n.ping_ms = s->host.ms(s->host.ctx) - s->pinged; return;
  case M_NAV_ASK: pb_int(&w, 1, 2); send_pb(s, CH_CONTROL, M_NAV_FOCUS, &w); return;       /* the phone may guide */
  case M_BYE:
    say(s, AA_INFO, "[aa] the phone says goodbye, reason %d", (int)pb_get(p, n, 1, 0));
    send_pb(s, CH_CONTROL, M_BYE_ANSWER, &w);
    s->plain_done = 1;                                 /* aa_tick ends it once the answer has left */
    return;
  case M_BYE_ANSWER: set_stage(s, AA_ENDED, "goodbye said"); return;
  case M_VOICE: s->talking = pb_get(p, n, 1, 0) == 1; if (s->talking && s->voice_try) { say(s, AA_INFO, "[aa] the phone listens, after way %d of asking", s->voice_try); s->voice_try = 0; } say(s, AA_INFO, "[aa] voice session %s", s->talking ? "starts" : "ends"); return;
  case M_AUDIO_ASK: {
    static const char *const what[] = { "?", "all", "for a moment", "for a moment, others softer", "released" };
    int type = (int)pb_get(p, n, 1, 0);
    say(s, AA_INFO, "[aa] sound focus wanted: %s", type >= 1 && type <= 4 ? what[type] : what[0]);
    s->focus_wanted = type; s->focus_at = s->host.ms(s->host.ctx);
    event(s, AA_EV_AUDIO_FOCUS, type, 0, 0);
    return;
  }
  case 0xFF: say(s, AA_ERROR, "[aa] the phone did not expect a message of ours"); return;
  case 0xFFFF: set_stage(s, AA_FAILED, "the phone cannot follow our frames"); return;
  }
}

static void ack(aa *s, int ch, int frames)
{
  u8 b[24]; pbw w;
  pb_init(&w, b, sizeof b);
  pb_int(&w, 1, s->session[ch]); pb_int(&w, 2, frames);
  send_pb(s, ch, S_ACK, &w);
}
void aa_video_done(aa *s, int frames) { if (live(s) && s->ch[CH_VIDEO].open && frames > 0) ack(s, CH_VIDEO, frames); }

static void send_video_focus(aa *s, int by_itself)
{
  u8 b[16]; pbw w;
  if (!s->ch[CH_VIDEO].open) return;
  pb_init(&w, b, sizeof b);
  pb_int(&w, 1, s->video_focus ? 1 : 2); pb_int(&w, 2, by_itself);
  send_pb(s, CH_VIDEO, S_VIDEO_FOCUS, &w);
}
/* The margins of the running picture anew, each edge for itself (the first field of what the phone calls additional video config).
 * Size and dpi of the picture stay. From the notes on Android Auto 17.3 in mrmees' open-android-auto: the phone lays itself out anew. No answer comes. */
static void send_layout(aa *s)
{
  u8 b[40], b2[32], b3[24]; pbw w, u, m;
  const aa_config *c = &s->conf;
  u32 now = s->host.ms(s->host.ctx);
  int th = s->theme_told;                              /* another theme only with ui_theme 2, and only into a picture that has run in peace for a while: with its start it stopped the phone */
  if (c->ui_theme == 2 && !s->theme_trouble && theme(s) != th && now - s->video_at >= 3000 && now - s->sent_at >= 3000) th = theme(s);
  if (s->video_started != 1 || (s->below == s->below_told && th == s->theme_told) || s->layout_trouble >= 2) return;
  int top = c->margin_h / 2, left = c->margin_w / 2;
  pb_init(&m, b3, sizeof b3);
  pb_int(&m, 1, top); pb_int(&m, 2, c->margin_h - top + s->below); pb_int(&m, 3, left); pb_int(&m, 4, c->margin_w - left);
  pb_init(&u, b2, sizeof b2); pb_sub(&u, 1, &m); if (themed(s)) pb_int(&u, 4, th);      /* the theme with it each time, and by itself at dusk and dawn */
  pb_init(&w, b, sizeof b); pb_sub(&w, 1, &u);
  send_pb(s, CH_VIDEO, S_LAYOUT, &w);
  if (th != s->theme_told) { s->theme_at = now | 1; say(s, AA_INFO, "[aa] the phone is asked to draw its bars %s", th == 2 ? "dark" : "light"); }
  s->below_told = s->below; s->theme_told = th; s->layout_at = now | 1; s->sent_at = now;
  say(s, AA_INFO, "[aa] a new layout for the phone: %d lines less at the bottom", s->below);
}
void aa_layout(aa *s, int below) { s->below = below; if (live(s)) send_layout(s); }
int aa_layout_trouble(const aa *s) { return s->layout_trouble >= 2; }
int aa_theme_trouble(const aa *s) { return s->theme_trouble; }

void aa_video_focus(aa *s, int ours)
{
  if (s->video_focus == ours) return;
  s->video_focus = ours;
  say(s, AA_INFO, "[aa] the screen is %s", ours ? "the phone's" : "the car's");
  if (live(s) && s->video_started >= 0) send_video_focus(s, 1);
}

/* the map waits for the big picture: that one comes first */
static void map_focus(aa *s)
{
  u8 b[16]; pbw w;
  int seen = s->map_on && (s->n.video_frames > 0 || s->conf.map_beside);
  if (!s->map_set || !s->ch[CH_MAP].open || s->map_told == seen) return;
  if (s->map_told < 0 && !seen) return;
  s->map_told = seen;
  say(s, AA_INFO, "[aa] the map is %s", seen ? "wanted" : "not wanted");
  pb_init(&w, b, sizeof b);
  pb_int(&w, 1, seen ? 1 : 2);
  send_pb(s, CH_MAP, S_VIDEO_FOCUS, &w);
}
void aa_map(aa *s, int on) { s->map_on = on; if (live(s)) map_focus(s); }
void aa_map_again(aa *s) { if (!live(s) || !s->map_on) return; s->map_on = 0; map_focus(s); s->map_on = 1; map_focus(s); }
void aa_map_done(aa *s, int frames) { if (live(s) && s->ch[CH_MAP].open && frames > 0) ack(s, CH_MAP, frames); }

static u32 time_ms(const u8 *p)                        /* microseconds, 8 bytes -> ms, without a 64-bit division */
{
  u32 hi = (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3], lo = (u32)p[4] << 24 | p[5] << 16 | p[6] << 8 | p[7];
  u32 a = hi % 1000, b = a << 16 | lo >> 16;
  u32 q1 = b / 1000, c = (b % 1000) << 16 | (lo & 0xFFFF);
  return (q1 << 16) + c / 1000;
}

static void on_stream(aa *s, int ch, int id, const u8 *p, u32 n)
{
  int stream = ch - CH_MEDIA;                          /* for the sounds */
  u8 b[32]; pbw w;
  pb_init(&w, b, sizeof b);
  switch (id) {
  case S_DATA: case S_CONFIG_DATA: {
    u32 ts = 0;
    if (id == S_DATA) {
      if (n < 8) { say(s, AA_ERROR, "[aa] %s: data of %u bytes", channel_name[ch], n); return; }
      ts = time_ms(p); p += 8; n -= 8;
    }
    if (ch == CH_VIDEO) {
      if (id == S_DATA && !s->n.video_frames++) map_focus(s);
      s->n.video_bytes += n;
      s->host.video(s->host.ctx, p, n, ts, id == S_CONFIG_DATA);
    } else if (ch == CH_MAP) s->host.map(s->host.ctx, p, n, ts, id == S_CONFIG_DATA);
    else if (stream >= 0 && stream < AA_STREAMS) {
      s->n.audio_bytes[stream] += n;
      if (ch == CH_MEDIA && s->n.music_kind == AAC_ADTS) { if (id == S_DATA) s->host.aac(s->host.ctx, p, n); }      /* its settings are in every frame's header */
      else if (id == S_DATA) s->host.audio(s->host.ctx, stream, p, n);
      ack(s, ch, 1);
    }
    return;
  }
  case S_SETUP:
    if (ch == CH_MEDIA) s->n.music_kind = (u32)pb_get(p, n, 1, PLAIN);
    say(s, AA_INFO, "[aa] %s: setup, kind %d", channel_name[ch], (int)pb_get(p, n, 1, 0));
    pb_int(&w, 1, 2);                                  /* ready */
    pb_int(&w, 2, ch == CH_VIDEO ? s->conf.unacked : ch == CH_MIC ? 1 : ch == CH_MAP ? s->conf.map_ahead > 1 ? s->conf.map_ahead : 1 : s->conf.sound_ahead > 0 ? s->conf.sound_ahead : 4);
    pb_int(&w, 3, 0);
    send_pb(s, ch, S_CONFIG, &w);
    if (ch == CH_VIDEO) { s->video_started = 0; s->below_told = 0; send_video_focus(s, 0); }
    if (ch == CH_MAP) { s->map_set = 1; s->map_told = -1; map_focus(s); return; }
    if (s->stage == AA_CHANNELS) set_stage(s, AA_RUNNING, 0);
    return;
  case S_START:
    s->session[ch] = (int)pb_get(p, n, 1, 0);
    say(s, AA_INFO, "[aa] %s: start, session %d, setting %d", channel_name[ch], s->session[ch], (int)pb_get(p, n, 2, 0));
    if (ch == CH_VIDEO) { s->video_started = 1; s->video_at = s->host.ms(s->host.ctx); event(s, AA_EV_VIDEO, 1, 0, 0); send_layout(s); }
    else if (ch == CH_MAP) event(s, AA_EV_MAP, 1, 0, 0);
    else if (stream >= 0 && stream < AA_STREAMS) event(s, AA_EV_AUDIO, stream, 1, 0);
    return;
  case S_STOP:
    say(s, AA_INFO, "[aa] %s: stop", channel_name[ch]);
    if (ch == CH_VIDEO) { s->video_started = 0; event(s, AA_EV_VIDEO, 0, 0, 0); }
    else if (ch == CH_MAP) event(s, AA_EV_MAP, 0, 0, 0);
    else if (stream >= 0 && stream < AA_STREAMS) event(s, AA_EV_AUDIO, stream, 0, 0);
    return;
  case S_ACK: if (ch == CH_MIC) { s->mic_acked = 1; int k = (int)pb_get(p, n, 2, 1); s->mic_unacked = s->mic_unacked > k ? s->mic_unacked - k : 0; } return;
  case S_MIC_ASK: {
    int on = (int)pb_get(p, n, 1, 0);
    say(s, AA_INFO, "[aa] microphone %s", on ? "opened" : "closed");
    s->mic_unacked = s->mic_acked = 0;
    s->mic_window = (int)pb_get(p, n, 4, 2);           /* so many pieces may be under way */
    s->mic_window = s->mic_window < 1 ? 1 : s->mic_window > 24 ? 24 : s->mic_window;
    pb_int(&w, 1, 0); pb_int(&w, 2, s->session[ch]);
    send_pb(s, ch, S_MIC_ANSWER, &w);
    s->mic_open = on;
    event(s, AA_EV_MIC, on, 0, 0);
    return;
  }
  case S_VIDEO_ASK: {
    int mode = (int)pb_get(p, n, 2, 1), reason = (int)pb_get(p, n, 3, 0);
    if (ch == CH_MAP) { say(s, AA_INFO, "[aa] map: focus asked for, mode %d", mode); s->map_told = -1; map_focus(s); return; }
    say(s, AA_INFO, "[aa] the phone %s, reason %d", mode == 1 || mode == 4 ? "wants the screen" : "gives the screen back", reason);
    event(s, AA_EV_VIDEO_FOCUS, mode == 1 || mode == 4, reason, 0);
    send_video_focus(s, 0);
    return;
  }
  case S_THEME: if (ch == CH_VIDEO || ch == CH_MAP) send_int(s, ch, F_CRYPT, S_THEME_ANSWER, 1, 1); return;     /* its colours: taken note of */
  }
}

static void on_input(aa *s, int ch, int id, const u8 *p, u32 n)
{
  (void)p; (void)n;
  if (id == I_BIND) send_int(s, ch, F_CRYPT, I_BOUND, 1, 0);
}

static void on_sensor(aa *s, int id, const u8 *p, u32 n)
{
  if (id != X_ASK) return;
  int type = (int)pb_get(p, n, 1, 0);
  say(s, AA_INFO, "[aa] sensor %d wanted", type);
  send_int(s, CH_SENSOR, F_CRYPT, X_ANSWER, 1, type == SENSOR_DRIVING || type == SENSOR_NIGHT || (type == SENSOR_LOCATION && s->location) ? 0 : -1);
  if (type == SENSOR_DRIVING) { s->want_driving = 1; send_sensor(s, type, s->driving); }
  if (type == SENSOR_NIGHT) { s->want_night = 1; send_sensor(s, type, s->night); }
  if (type == SENSOR_LOCATION && s->location) { s->want_location = 1; send_location(s); }
}

static void bluetooth_answer(aa *s)
{
  u8 b[24]; pbw w;
  pb_init(&w, b, sizeof b);
  pb_int(&w, 1, s->conf.bluetooth_waits ? -10 : 0);    /* -10: later, the phone waits for another answer */
  pb_int(&w, 2, !s->conf.bluetooth_waits);             /* already paired: the car's own Bluetooth sees to that. The phone then connects, and looks after it */
  send_pb(s, CH_BLUETOOTH, 0x8002, &w);
}
static void on_bluetooth(aa *s, int id, const u8 *p, u32 n)
{
  pbr r;                                               /* its own address, and how it would pair */
  if (id != 0x8001) return;
  pb_read(&r, p, n);
  while (pb_next(&r)) if (r.field == 1 && r.type == 2 && r.len == 17) { memcpy(s->phone_bt, r.data, 17); s->phone_bt[17] = 0; }
  say(s, AA_INFO, "[aa] the phone asks for the car's Bluetooth, for calls: %s", s->conf.bluetooth_waits ? "it is to wait until the car has one there" : "it may connect");
  s->bluetooth_asked = 1;
  bluetooth_answer(s);
}
void aa_phone_bluetooth(aa *s, char out[18]) { memcpy(out, s->phone_bt, 18); out[17] = 0; }
void aa_calls(aa *s)
{
  if (!s->conf.bluetooth_waits) return;
  s->conf.bluetooth_waits = 0;
  if (!live(s) || !s->bluetooth_asked) return;
  say(s, AA_INFO, "[aa] the car has a phone in its Bluetooth: this one may connect, for calls");
  bluetooth_answer(s);
}

static void copy_text(char *out, int cap, const pbr *r)
{
  int i = 0;
  for (; i < (int)r->len && i < cap - 1; i++) out[i] = (char)r->data[i];
  if (i < (int)r->len) while (i && ((u8)r->data[i] & 0xC0) == 0x80) i--;     /* no half letters at the end */
  out[i] = 0;
}
/* ---- the next turn ---- */
/* the kinds of a "maneuver" of the newer messages, 0 to 50, as signs */
static const u8 sign_of[51] = {
  0, AA_SIGN_STRAIGHT, AA_SIGN_STRAIGHT, AA_SIGN_FORK_LEFT, AA_SIGN_FORK_RIGHT, AA_SIGN_SLIGHT_LEFT, AA_SIGN_SLIGHT_RIGHT, AA_SIGN_LEFT, AA_SIGN_RIGHT, AA_SIGN_SHARP_LEFT,
  AA_SIGN_SHARP_RIGHT, AA_SIGN_U_LEFT, AA_SIGN_U_RIGHT, AA_SIGN_SLIGHT_LEFT, AA_SIGN_SLIGHT_RIGHT, AA_SIGN_LEFT, AA_SIGN_RIGHT, AA_SIGN_SHARP_LEFT, AA_SIGN_SHARP_RIGHT, AA_SIGN_U_LEFT,
  AA_SIGN_U_RIGHT, AA_SIGN_SLIGHT_LEFT, AA_SIGN_SLIGHT_RIGHT, AA_SIGN_LEFT, AA_SIGN_RIGHT, AA_SIGN_FORK_LEFT, AA_SIGN_FORK_RIGHT, AA_SIGN_MERGE, AA_SIGN_MERGE, AA_SIGN_MERGE,
  0, 0, AA_SIGN_ROUND_LEFT, AA_SIGN_ROUND_LEFT, AA_SIGN_ROUND_RIGHT, AA_SIGN_ROUND_RIGHT, AA_SIGN_STRAIGHT, AA_SIGN_FERRY, AA_SIGN_FERRY, AA_SIGN_THERE,
  AA_SIGN_THERE, AA_SIGN_THERE, AA_SIGN_THERE, AA_SIGN_ROUND_LEFT, AA_SIGN_ROUND_LEFT, AA_SIGN_ROUND_RIGHT, AA_SIGN_ROUND_RIGHT, AA_SIGN_FERRY, AA_SIGN_FERRY, AA_SIGN_FERRY, AA_SIGN_FERRY };

/* Which way round, when the phone does not say: as the traffic goes. Driving on the left, a roundabout is entered to the left. */
static int round_sign(const aa *s) { return s->conf.right_hand_drive ? AA_SIGN_ROUND_LEFT : AA_SIGN_ROUND_RIGHT; }
static int is_round(int what) { return (what >= 30 && what <= 35) || (what >= 43 && what <= 46); }
static int new_sign(const aa *s, int what) { return what == 30 || what == 31 ? round_sign(s) : what > 0 && what < 51 ? sign_of[what] : AA_SIGN_NONE; }

static int old_sign(const aa *s, int what, int side)   /* the older messages have the kind and the side apart, 1 left, 2 right. Without a side: no arrow, rather than a wrong one */
{
  int right = side == 2, known = side == 1 || right;
  if (what >= 11 && what <= 13) return known ? AA_SIGN_ROUND_LEFT + right : round_sign(s);
  if (!known && what >= 3 && what <= 9) return AA_SIGN_NONE;
  switch (what) {
  case 1: case 2: case 14: return AA_SIGN_STRAIGHT;
  case 3: return AA_SIGN_SLIGHT_LEFT + right;
  case 4: case 7: case 8: return AA_SIGN_LEFT + right;
  case 5: return AA_SIGN_SHARP_LEFT + right;
  case 6: return AA_SIGN_U_LEFT + right;
  case 9: return AA_SIGN_FORK_LEFT + right;
  case 10: return AA_SIGN_MERGE;
  case 16: case 17: return AA_SIGN_FERRY;
  case 19: return AA_SIGN_THERE;
  }
  return AA_SIGN_NONE;
}

static const char *unit_name(int unit)
{
  static const char *const units[] = { "", "m", "km", "km", "mi", "mi", "ft", "yd" };
  return unit > 0 && unit < 8 ? units[unit] : "";
}

/* the first text or message with this number */
static int inner(const u8 *p, u32 n, int field, pbr *found)
{
  pbr r;
  pb_read(&r, p, n);
  while (pb_next(&r)) if (r.field == field && r.type == 2) { *found = r; return 1; }
  return 0;
}

static void lanes(aa *s, const u8 *step, u32 n)        /* see AA_EV_LANES. Twelve lanes of four arrows fit. */
{
  char t[sizeof s->lanes];
  int o = 0, count = 0;
  pbr l, d;
  pb_read(&l, step, n);
  while (count < 12 && pb_next(&l)) if (l.field == 3 && l.type == 2) {
    int arrows = 0;
    if (count++) t[o++] = ' ';
    pb_read(&d, l.data, l.len);
    while (arrows < 4 && pb_next(&d)) if (d.field == 1 && d.type == 2) {
      u32 shape = (u32)pb_get(d.data, d.len, 1, 0);
      t[o++] = (char)((pb_get(d.data, d.len, 2, 0) ? 'A' : '0') + (shape < 10 ? shape : 0));
      arrows++;
    }
    if (!arrows) t[o++] = '0';
  }
  t[o] = 0;
  if (str_eq(t, s->lanes)) return;
  memcpy(s->lanes, t, sizeof t);
  event(s, AA_EV_LANES, count, 0, t);
}

static void meters(char *d, int cap, int m)            /* negative: just past it */
{
  if (m < 0) m = 0;
  if (m >= 1000) fmt(d, cap, "%d.%d km", m / 1000, m % 1000 / 100); else fmt(d, cap, "%d m", m);
}

static void leave_at(aa *s, int round, int number, int angle)     /* see AA_EV_EXIT */
{
  if (!round || number < 1 || number > 30) number = 0;
  if (!number) angle = 0;
  if (number == s->exit && (!angle || angle == s->exit_angle)) return;      /* the same exit again without an angle, as inside the ring (kind 43), says nothing new */
  s->exit = number; s->exit_angle = angle;
  if (number) say(s, AA_INFO, "[aa] a roundabout: the phone says exit %d, angle %d%s", number, angle, angle ? "" : " (none: no arrow is drawn from the number, which Waze does not fill with the exit)");      /* 0: the phone gave none, as with most. Seen in a car: 90 and 135 at a first exit */
  event(s, AA_EV_EXIT, number, angle, 0);
}

/* the navigation app's own picture of a turn: a PNG or a JPEG among the fields of this message, or of the one inside it */
static int is_picture(const pbr *r) { return r->type == 2 && r->len >= 16 && ((r->data[0] == 0x89 && r->data[1] == 'P' && r->data[2] == 'N' && r->data[3] == 'G') || (r->data[0] == 0xFF && r->data[1] == 0xD8 && r->data[2] == 0xFF)); }
static void turn_picture(aa *s, int id, const u8 *p, u32 n, const u8 *p2, u32 n2)
{
  pbr r;
  const u8 *at = 0; u32 size = 0; int field = 0;
  if (!s->conf.turn_pictures || !s->host.turn_picture) return;
  for (int k = 0; k < 2 && !at; k++) {
    if (!(k ? p2 : p)) continue;
    pb_read(&r, k ? p2 : p, k ? n2 : n);
    while (pb_next(&r)) if (is_picture(&r)) { at = r.data; size = r.len; field = r.field + 100 * k; break; }
  }
  if (at && s->pictures++ < 12) say(s, AA_INFO, "[aa] the navigation app's own picture of the turn: %u bytes, field %d of message %x", size, field, id);
  s->host.turn_picture(s->host.ctx, at, at ? size : 0);
}

static void on_navigation(aa *s, int id, const u8 *p, u32 n)
{
  char t[160] = "", d[60] = "";
  pbr r, q, x;
  if (id == 0x8003) { int state = (int)pb_get(p, n, 1, 0); if (state != 1 && state != 3) { s->lanes[0] = 0; s->exit = s->exit_angle = 0; event(s, AA_EV_TURN, 0, 0, ""); } }     /* 1 it guides, 3 it looks for another way */
  else if (id == 0x8004) {
    int side = 0, what = 0, number = 0, angle = 0;
    pb_read(&r, p, n);
    while (pb_next(&r)) if (r.field == 1 && r.type == 2) copy_text(t, sizeof t, &r); else if (r.field == 2) side = (int)r.v; else if (r.field == 3) what = (int)r.v;
      else if (r.field == 5) number = (int)r.v; else if (r.field == 6) angle = (int)r.v;
    leave_at(s, what >= 11 && what <= 13, number, angle);
    turn_picture(s, id, p, n, 0, 0);
    event(s, AA_EV_TURN, old_sign(s, what, side), 1, t);
  } else if (id == 0x8005) {
    int m = (int)pb_get(p, n, 1, 0), shown = (int)pb_get(p, n, 3, 0), unit = (int)pb_get(p, n, 4, 0);
    if (shown > 0 && unit > 0 && unit < 8) {               /* as the phone shows it, in its own unit, in thousandths */
      if (unit == 3 || unit == 5 || ((unit == 2 || unit == 4) && shown < 10000 && shown % 1000 >= 100)) fmt(d, sizeof d, "%d.%d %s", shown / 1000, shown % 1000 / 100, unit_name(unit));
      else fmt(d, sizeof d, "%d %s", shown / 1000, unit_name(unit));
    } else meters(d, sizeof d, m);
    event(s, AA_EV_DISTANCE, 0, 0, d);
  } else if (id == 0x8006) {                           /* the steps ahead: the first is the next */
    if (!inner(p, n, 1, &r)) return;
    int there = inner(r.data, r.len, 1, &q), what = there ? (int)pb_get(q.data, q.len, 1, 0) : 0;
    leave_at(s, is_round(what), there ? (int)pb_get(q.data, q.len, 2, 0) : 0, there ? (int)pb_get(q.data, q.len, 3, 0) : 0);
    turn_picture(s, id, r.data, r.len, there ? q.data : 0, there ? q.len : 0);
    if (inner(r.data, r.len, 2, &q) && inner(q.data, q.len, 1, &x)) copy_text(t, sizeof t, &x);
    if (!t[0] && inner(r.data, r.len, 4, &q) && inner(q.data, q.len, 1, &x)) copy_text(t, sizeof t, &x);
    event(s, AA_EV_TURN, new_sign(s, what), 1, t);
    lanes(s, r.data, r.len);
  } else if (id == 0x8007) {
    if (!inner(p, n, 1, &r) || !inner(r.data, r.len, 1, &q)) return;
    int unit = (int)pb_get(q.data, q.len, 3, 0);
    if (inner(q.data, q.len, 2, &x)) { copy_text(t, 40, &x); fmt(d, sizeof d, "%s%s%s", t, unit_name(unit)[0] ? " " : "", unit_name(unit)); }
    else meters(d, sizeof d, (int)pb_get(q.data, q.len, 1, 0));
    event(s, AA_EV_DISTANCE, 0, 0, d);
  }
}

static int seconds(const u8 *p, u32 n, int field) { u64 v = pb_get(p, n, field, 0); return v < 360000 ? (int)v : 0; }      /* under a hundred hours, or it is no time of a song */
static void on_playback(aa *s, int id, const u8 *p, u32 n)
{
  char t[160];
  pbr r;
  if (id == 0x8001) event(s, AA_EV_PLAYING, pb_get(p, n, 1, 0) == 2, seconds(p, n, 3), 0);
  if (id == 0x8003) {
    event(s, AA_EV_SONG, 3, seconds(p, n, 6), 0);
    for (int i = 0; i < 3; i++) { t[0] = 0; if (inner(p, n, 1 + i, &r)) copy_text(t, sizeof t, &r); event(s, AA_EV_SONG, i, 0, t); }
    if (inner(p, n, 4, &r)) s->host.cover(s->host.ctx, r.data, r.len); else s->host.cover(s->host.ctx, 0, 0);
  }
}

static void on_message(aa *s, int ch, int control, const u8 *p, u32 n)
{
  if (n < 2) { say(s, AA_ERROR, "[aa] an empty message on channel %d", ch); return; }
  int id = p[0] << 8 | p[1];
  int data = !control && streams(ch) && (id == S_DATA || id == S_CONFIG_DATA || id == S_ACK);
  p += 2; n -= 2;
  if (ch >= CHANNELS) { say(s, AA_ERROR, "[aa] < channel %d, which is not ours: %x, %u bytes", ch, id, n); return; }
  note(s, 0, ch, control != 0, id);
  if (data ? s->told[ch]++ < 5 : id != M_PING && id != M_PONG) {
    char t[700];
    int raw = data || (ch == CH_CONTROL && (id == M_TLS || id == M_VERSION_ANSWER));
    if (raw) hex_text(t, sizeof t, p, n, 24); else pb_text(t, sizeof t, p, n);
    say(s, AA_DETAIL, "[aa] < %s: %s (%x), %u bytes: %s", channel_name[ch], message_name(ch, control, id), id, n, t);
  }
  if (ch == CH_CONTROL || control) on_control(s, ch, id, p, n);
  else if (streams(ch)) on_stream(s, ch, id, p, n);
  else if (ch == CH_INPUT || ch == CH_MAP_INPUT) on_input(s, ch, id, p, n);
  else if (ch == CH_SENSOR) on_sensor(s, id, p, n);
  else if (ch == CH_BLUETOOTH) on_bluetooth(s, id, p, n);
  else if (ch == CH_NAVIGATION) on_navigation(s, id, p, n);
  else if (ch == CH_PLAYBACK) on_playback(s, id, p, n);
  else if (ch == CH_WIFI && id == W_ASK && hands_over(&s->conf)) send_hotspot(s);
}

/* ---- coming in ---- */
#define MESSAGE_MOST (8u * 1024 * 1024)
static void discard(void *ctx, const u8 *p, u32 n) { (void)ctx; (void)p; (void)n; }

static void collect(void *ctx, const u8 *p, u32 n)
{
  aa *s = ctx;
  channel *c = &s->ch[s->cur];
  if (!live(s)) return;
  if (c->total > MESSAGE_MOST || n > MESSAGE_MOST || c->n > MESSAGE_MOST - n) {
    set_stage(s, AA_FAILED, "a message is too large, or there is no memory for it");
    return;
  }
  if (!n) return;
  u32 need = c->n + n;
  if (need > c->cap) {
    u32 said = c->total > 1024 * 1024 ? 1024 * 1024 : c->total;      /* what the phone says the message will be is believed up to this; beyond it, room is made as the bytes come */
    u32 cap = need > said ? need : said;
    cap = cap < 32768 ? 32768 : cap + cap / 4;
    u8 *b = s->alloc(cap);
    if (!b) { set_stage(s, AA_FAILED, "a message is too large, or there is no memory for it"); return; }
    if (c->n) memcpy(b, c->b, c->n);
    if (c->b) s->release(c->b);
    c->b = b; c->cap = cap;
  }
  memcpy(c->b + c->n, p, n);
  c->n += n;
}

static void on_frame(aa *s, int ch, int flags, u32 total, const u8 *p, u32 n)
{
  char t[260];
  int drop = 0;
  s->n.in_frames++;
  if (ch >= CHANNELS) {
    /* encrypted data must pass through TLS all the same, or everything after it is unreadable */
    say(s, AA_ERROR, "[aa] a frame for channel %d, which is not ours", ch);
    if (!s->tls_on) s->n.foreign++;
    drop = 1;
  } else {
    channel *c = &s->ch[ch];
    if (flags & F_FIRST) {
      if (c->busy) say(s, AA_ERROR, "[aa] %s: a message was not finished", channel_name[ch]);
      c->n = 0; c->total = total; c->busy = 1;
    } else if (!c->busy) {
      say(s, AA_ERROR, "[aa] %s: the middle of a message without its start", channel_name[ch]);
      if (!s->tls_on) s->n.foreign++;
      drop = 1;
    }
    s->cur = ch;
  }
  if (flags & F_CRYPT) {
    if (!s->tls_on) { s->n.foreign++; say(s, AA_ERROR, "[aa] an encrypted frame before TLS is up: is another program talking to the phone as well?"); return; }
    if (push_tls(s, p, n, drop ? discard : collect) < 0) { set_stage(s, AA_FAILED, tls_error(&s->tls, t, sizeof t)); return; }
  } else if (!drop) collect(s, p, n);
  if (drop || !live(s) || !(flags & F_LAST)) return;
  channel *c = &s->ch[ch];
  c->busy = 0;
  if (c->total && c->total != c->n) say(s, AA_ERROR, "[aa] %s: a message of %u bytes should have had %u", channel_name[ch], c->n, c->total);
  on_message(s, ch, (flags & F_CONTROL) != 0, c->b, c->n);
}

void aa_feed(aa *s, const u8 *p, u32 n)
{
  s->n.in_bytes += n;
  s->heard = s->host.ms(s->host.ctx);
  while (n && live(s)) {
    u32 need = 4, head = 4, len = 0;
    if (s->have >= 4) {
      head = (s->frame[1] & (F_FIRST | F_LAST)) == F_FIRST ? 8 : 4;
      len = (u32)s->frame[2] << 8 | s->frame[3];
      need = head + len;
    }
    if (s->have < need) {
      u32 k = need - s->have < n ? need - s->have : n;
      memcpy(s->frame + s->have, p, k);
      s->have += k; p += k; n -= k;
      if (s->have < need || s->have == 4) {
        if (s->have != 4) continue;
        head = (s->frame[1] & (F_FIRST | F_LAST)) == F_FIRST ? 8 : 4;
        len = (u32)s->frame[2] << 8 | s->frame[3];
        if (head + len > 4) continue;
      }
    }
    u32 total = head == 8 ? (u32)s->frame[4] << 24 | (u32)s->frame[5] << 16 | (u32)s->frame[6] << 8 | s->frame[7] : 0;
    s->have = 0;
    on_frame(s, s->frame[0], s->frame[1], total, s->frame + head, len);
  }
}

/* ---- the rest ---- */
static void greet(aa *s)
{
  int v = s->conf.protocol;
  const u8 wanted[4] = { 0, (u8)(v < 10 ? 1 : v / 10), 0, (u8)(v < 1 ? 1 : v % 10) };
  post(s, CH_CONTROL, 0, M_VERSION, wanted, 4);
}

aa *aa_new(const aa_host *host, void *(*alloc)(size_t), void (*release)(void *))
{
  aa *s = alloc(sizeof *s);
  if (!s) return 0;
  s->host = *host;
  s->alloc = alloc; s->release = release;
  s->ring = alloc(RING);
  s->driving = AA_DRIVE_RESTRICTED;                    /* until the car says otherwise */
  if (!s->ring) { release(s); return 0; }
  return s;
}

int aa_identity(aa *s, const u8 *cert, u32 cert_n, const u8 *key, u32 key_n)
{
  char why[200];
  if (id_load(&s->id, cert, cert_n, key, key_n, why, sizeof why)) { say(s, AA_ERROR, "[id] not usable: %s", why); return -1; }
  say(s, AA_INFO, "[id] %d certificate(s), first %u bytes, %s key", s->id.count, (u32)s->id.chain[0].data_len, s->id.key_type == BR_KEYTYPE_RSA ? "RSA" : "EC");
  return 0;
}

void aa_start(aa *s, const aa_config *c)
{
  u32 now = s->host.ms(s->host.ctx);
  s->conf = *c;
  s->have = 0; s->tls_on = 0; s->plain_done = 0; s->greeted_again = 0; s->talking = 0; s->voice_try = 0; s->bluetooth_asked = 0; s->phone_bt[0] = 0; s->ping_open = 0; s->first = s->last = 0;
  s->kinds = 0;
  s->map_on = 1; s->map_set = 0; s->map_told = -1;
  s->below = s->below_told = 0; s->layout_at = 0; s->theme_at = s->sent_at = s->video_at = 0;
  s->video_started = -1; s->mic_open = 0; s->want_driving = s->want_night = s->want_location = s->placed = 0; s->location = c->location; s->focus_wanted = 0; s->mic_window = 2; s->lanes[0] = 0; s->exit = s->exit_angle = 0;
  for (int i = 0; i < CHANNELS; i++) { s->ch[i].n = 0; s->ch[i].open = s->ch[i].busy = 0; s->session[i] = 0; s->told[i] = 0; }
  memset(&s->n, 0, sizeof s->n); memset(&s->before, 0, sizeof s->before);
  s->started = s->heard = s->summed = s->stage_at = s->input_ms = now;
  s->input_now = now; s->input_us = 0;
  say(s, AA_INFO, "[aa] a new session: picture %dx%d at %d, margins %d,%d, %d dpi, touch %dx%d, %d ahead, microphone %d, bluetooth %s", c->width, c->height, c->fps, c->margin_w,
      c->margin_h, c->dpi, c->touch_w, c->touch_h, c->unacked, c->mic, c->bluetooth[0] ? "offered" : "not offered");
  s->stage = AA_IDLE;
  set_stage(s, AA_VERSION, 0);
  greet(s);
}

int aa_stage_of(const aa *s) { return s->stage; }
void aa_get_counts(const aa *s, aa_counts *c) { *c = s->n; }
void aa_drop(aa *s, const char *why) { if (live(s)) set_stage(s, AA_ENDED, why); }
void aa_bye(aa *s)
{
  if (!live(s)) return;
  if (!s->tls_on) { set_stage(s, AA_ENDED, "stopped"); return; }
  send_int(s, CH_CONTROL, F_CRYPT, M_BYE, 1, 1);
}

static int key(aa *s, int code, int down, int held);
void aa_tick(aa *s)
{
  static const u32 patience[] = { 0, 25000, 15000, 15000, 15000, 20000 };
  static const char *const late[] = { "", "no answer to our greeting. Another program (the car's own Android Auto) may be talking to the phone, or the phone waits for its user",
    "the TLS handshake does not go on", "no word after the authentication: a phone that does not accept our certificate goes quiet here", "the phone does not answer", "the phone opens no picture channel" };
  if (!live(s)) return;
  u32 now = s->host.ms(s->host.ctx);
  if (s->plain_done && !s->first) { set_stage(s, AA_ENDED, "the phone said goodbye"); return; }
  if (s->stage < AA_RUNNING && now - s->stage_at > patience[s->stage]) { set_stage(s, AA_FAILED, late[s->stage]); return; }
  if (s->stage == AA_VERSION && !s->greeted_again && now - s->stage_at > 10000) {
    s->greeted_again = 1;
    say(s, AA_INFO, "[aa] no answer yet, greeting the phone once more");
    greet(s);
  }
  send_layout(s);                                      /* a theme that waits for its moment */
  if (s->focus_wanted && now - s->focus_at > 1500) {   /* the car has not answered: the phone must not wait for ever */
    say(s, AA_ERROR, "[aa] no answer from the car about the sound");
    aa_audio_focus(s, AA_FOCUS_LOSS, 0);
  }
  if (s->voice_try && now - s->voice_at > 1500) {      /* asked for its assistant, and it does not listen: the other ways, as some phones may want them */
    int k = s->voice_try == 1 ? AA_KEY_SEARCH : AA_KEY_ASSIST;
    if (s->voice_try == 3) { s->voice_try = 0; say(s, AA_ERROR, "[aa] the phone does not start to listen, whichever way it is asked"); }
    else { s->voice_try++; s->voice_at = now; say(s, AA_INFO, "[aa] the phone does not listen yet: key %d, down and up", k); key(s, k, 1, 0); key(s, k, 0, 0); }
  }
  if (s->stage >= AA_CHANNELS && now - s->pinged > 2000) {
    if (s->ping_open && now - s->heard > (u32)s->conf.silence) { set_stage(s, AA_FAILED, "nothing heard from the phone any more"); return; }
    u8 b[16]; pbw w;
    pb_init(&w, b, sizeof b);
    pb_u64(&w, 1, (u64)now * 1000);
    post(s, CH_CONTROL, 0, M_PING, w.b, w.n);
    s->pinged = now; s->ping_open = 1;
  }
  if (now - s->summed >= 5000) {
    u32 t = now - s->summed;
    aa_counts *a = &s->before, *b = &s->n;
#define PER_SECOND(f) ((b->f - a->f) / (t / 100) * 10)
    say(s, AA_DETAIL, "[aa] last %u ms: in %u B/s, out %u B/s, pictures %u of %u B/s, sound %u %u %u B/s, microphone %u B/s, touches %u, ping %u ms, %u waiting", t, PER_SECOND(in_bytes),
        PER_SECOND(out_bytes), b->video_frames - a->video_frames, PER_SECOND(video_bytes), PER_SECOND(audio_bytes[0]), PER_SECOND(audio_bytes[1]), PER_SECOND(audio_bytes[2]),
        PER_SECOND(mic_bytes), b->touches - a->touches, b->ping_ms, b->queued);
#undef PER_SECOND
    s->before = s->n; s->summed = now;
  }
}

/* The time of a touch or a key, in microseconds. No two have the same and none is earlier than the last: to Android a movement without time has no speed,
 * and several come within one tick of the unit's clock. That clock begins anew after 49 days; this one goes on. */
static u64 input_time(aa *s)
{
  u32 now = s->host.ms(s->host.ctx);
  s->input_now += now - s->input_ms;
  s->input_ms = now;
  u64 us = s->input_now * 1000;
  s->input_us = us > s->input_us ? us : s->input_us + 1000;
  return s->input_us;
}

static void touch(aa *s, int ch, int wide, int high, int action, int index, const aa_point *p, int n)
{
  u8 b[400], t[300], one[24]; pbw w, v, q;
  if (!live(s) || !s->ch[ch].open || n < 1 || n > 10) return;
  pb_init(&v, t, sizeof t);
  for (int i = 0; i < n; i++) {
    int x = p[i].x < 0 ? 0 : p[i].x >= wide ? wide - 1 : p[i].x, y = p[i].y < 0 ? 0 : p[i].y >= high ? high - 1 : p[i].y;
    pb_init(&q, one, sizeof one);
    pb_int(&q, 1, x); pb_int(&q, 2, y); pb_int(&q, 3, p[i].id);
    pb_sub(&v, 1, &q);
  }
  pb_int(&v, 2, index); pb_int(&v, 3, action);
  pb_init(&w, b, sizeof b);
  pb_u64(&w, 1, input_time(s) * (s->conf.touch_micros ? 1 : 1000));      /* nanoseconds, see aa_config */
  pb_sub(&w, 3, &v);
  send_pb(s, ch, I_REPORT, &w);
  if (action != AA_MOVE && s->n.touches++ < 40) say(s, AA_DETAIL, "[aa] > %stouch %s %d of %d at %d,%d", ch == CH_INPUT ? "" : "map ", action == AA_DOWN || action == AA_DOWN_MORE ? "down" : "up", index, n, p[index < n ? index : 0].x, p[index < n ? index : 0].y);
}

void aa_touch(aa *s, int action, int index, const aa_point *p, int n) { touch(s, CH_INPUT, s->conf.touch_w, s->conf.touch_h, action, index, p, n); }
void aa_map_touch(aa *s, int action, int index, const aa_point *p, int n) { if (s->conf.map_touch) touch(s, CH_MAP_INPUT, map_wide(&s->conf), map_high(&s->conf), action, index, p, n); }

static int key(aa *s, int code, int down, int held)
{
  u8 b[64], t[32], one[24]; pbw w, v, q;
  if (!live(s) || !s->ch[CH_INPUT].open) return 0;
  pb_init(&q, one, sizeof one);
  pb_int(&q, 1, code); pb_int(&q, 2, down); pb_int(&q, 3, 0); pb_int(&q, 4, held);
  pb_init(&v, t, sizeof t); pb_sub(&v, 1, &q);
  pb_init(&w, b, sizeof b);
  pb_u64(&w, 1, input_time(s));
  pb_sub(&w, 4, &v);
  send_pb(s, CH_INPUT, I_REPORT, &w);
  say(s, AA_DETAIL, "[aa] > key %d %s", code, held ? "held" : down ? "down" : "up");
  return 1;
}
void aa_key(aa *s, int code, int down) { key(s, code, down, 0); }

int aa_talking(const aa *s) { return live(s) && s->talking; }

/* The unit's own Android Auto sends just this one message: the search key, down, as a long press. No "up" follows.
 * If the phone does not listen after that, aa_tick asks in other ways. */
int aa_voice(aa *s)
{
  if (!live(s)) return 0;
  if (s->talking || s->voice_try) return -1;
  if (!key(s, AA_KEY_SEARCH, 1, 1)) return 0;
  s->voice_try = 1; s->voice_at = s->host.ms(s->host.ctx);
  return 1;
}

void aa_audio_focus(aa *s, int state, int by_itself)
{
  static const char *const what[] = { "?", "gain", "gain for a moment", "loss", "loss, may go on softly", "loss for a moment", "media only", "guidance only" };
  u8 b[16]; pbw w;
  if (!live(s) || !s->tls_on || s->stage < AA_CHANNELS) return;
  if (!by_itself) s->focus_wanted = 0;
  pb_init(&w, b, sizeof b);
  pb_int(&w, 1, state); pb_int(&w, 2, by_itself);
  say(s, AA_INFO, "[aa] sound focus: %s%s", state > 0 && state < 8 ? what[state] : what[0], by_itself ? " (the car's doing)" : "");
  send_pb(s, CH_CONTROL, M_AUDIO_FOCUS, &w);
}

void aa_mic(aa *s, const short *pcm, int samples)
{
  static u8 b[8 + 4096];
  if (!live(s) || !s->mic_open || samples <= 0 || samples * 2 > 4096) return;
  u32 now = s->host.ms(s->host.ctx);
  /* The phone is behind: this piece is left out. After a second without an answer, on again. Only for a phone that has shown that it
   * does confirm what it gets: one that never does must not lose what is said. */
  if (s->mic_acked && s->mic_unacked >= s->mic_window) {
    if (now - s->mic_at < 1000) { s->n.mic_left_out++; return; }
    s->mic_unacked = 0;
  }
  s->mic_at = now;
  u64 us = (u64)now * 1000;
  for (int i = 0; i < 8; i++) b[i] = (u8)(us >> (56 - 8 * i));
  memcpy(b + 8, pcm, (size_t)samples * 2);
  s->mic_unacked++;
  s->n.mic_bytes += (u32)samples * 2;
  post(s, CH_MIC, F_CRYPT, S_DATA, b, 8 + samples * 2);
}

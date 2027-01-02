/* session.c - one connection to a phone: the protocol core (core/aa.c) with the picture, the sound, the car and the screen tied to
 * it. One lock is around the core; what it calls back only takes over what it is given. */
#include "cluster.h"
#include "round.h"
#include "fingers.h"
#define H_PLANE 480
#include "strip.h"
#include "graph30.h"

static aa *core;
static lock lk, ui_lk;
static ui_state ui;
static int placed, place_lat, place_lon;               /* the last position the car told */
static int restricted, at_night, on_screen, crop_x, crop_y, used_w, used_h, by_air;
static int part = 10000, part_h, look;                 /* session_part; the lines shown; look: tell the log whether the phone took the new layout */
static u32 stats_at, started_at, part_at, link_asked;
static int map_ours, map_over;                         /* an IHU 3.0 with the live map: this session's map goes to cluster.c; over: not in this session any more */
static u32 map_quiet;                                  /* since when the phone has stopped it, 0: it has not */
static aa_counts before;
static int aac_asked, aac_proven, aac_refused, got_to;   /* this session's music is asked for as AAC; it came once; a phone broke off over it, or so it seems; the last stage */
static u32 runs_at;
static const char *volatile plain_why;                 /* session_plain_sound */
static struct { int on, in, step, x, y; } pinch;       /* session_map_pinch: whether the phone knows of fingers there, which way, how far it is (0: none under way), and around which point */
static u32 far_at;                                     /* when the phone last said how far it is */

/* A map that stays black. Asked to lay itself out anew, Google Maps on some phones now and then loses its map: speed and speed limit are there, on
 * black, and it stays so (#43, S60 of 2019). What helps is to take the screen from the phone and give it back, as a look at the settings does. So the
 * picture is looked at two seconds after a change: was it no black one before and is it now, that is done here, twice at most.
 * It may also lose only a part of it: the map is cut off half way down, black below, and the bar at the bottom is there (XC90 of 2021). So a black strip
 * across the picture that was not there before counts as well. */
enum { DARK_WAIT = 2000, DARK_AWAY = 600, DARK_BEFORE = 40, DARK_NOW = 70, BAND_BEFORE = 10, BAND_NOW = 25, DARK_TRIES = 2 };
static u32 dark_at;                                    /* when the view changed or the screen was taken; 0: nothing to look at */
static int dark_was, band_was, dark_away, dark_tries, dark_given_up;
static void dark_look(void)                            /* the view is about to change */
{
  int band, d = dark_at ? -1 : video_dark(part_h, &band);      /* the last change is not through: what was before that one counts */
  if (d >= 0) { dark_was = d; band_was = band; }
}
static void dark_wait(void) { if (!dark_given_up && !dark_away) { dark_at = GetTickCount() | 1; dark_tries = 0; } }
static void dark_tick(u32 now)
{
  if (!dark_at) return;
  if (!on_screen || aa_stage_of(core) != AA_RUNNING) { dark_at = 0; dark_away = 0; return; }
  if (dark_away) {
    if (now - dark_at < DARK_AWAY) return;
    dark_away = 0; dark_at = now | 1;
    aa_video_focus(core, 1);
    return;
  }
  if (now - dark_at < DARK_WAIT) return;
  dark_at = 0;
  int band, d = video_dark(part_h, &band), cut = band >= BAND_NOW && band_was <= BAND_BEFORE;
  if ((d < DARK_NOW && !cut) || dark_was > DARK_BEFORE) { if (dark_tries) LOG("[session] the picture is there again (%d%% black)", d); return; }
  if (dark_tries == DARK_TRIES) { dark_given_up = 1; LOGE("[session] still black: left alone until the next connection"); return; }
  dark_tries++; dark_away = 1; dark_at = now | 1;
  LOG("[session] %d%% of the picture is black after the change of the view, %d%% before (a strip of %d%%, before %d%%): the phone draws it anew", d, dark_was, band, band_was);
  aa_video_focus(core, 0);
}

/* ---- what the screen shows ---- */
static void put(char *to, int cap, const char *t) { fmt(to, cap, "%s", t ? t : ""); }

void ui_link(int connected, const char *head, const char *detail)
{
  lock_in(&ui_lk);
  static char last[80];                                /* in English, as the log is */
  int news = !str_eq(last, head);
  put(last, sizeof last, head);
  ui.connected = connected;
  put(ui.head, sizeof ui.head, tr(head));
  put(ui.detail, sizeof ui.detail, tr(detail ? detail : ""));
  lock_out(&ui_lk);
  if (news) LOG("[ui] %s%s%s", head, detail[0] ? ": " : "", detail);
}

void session_ui(ui_state *u)
{
  lock_in(&ui_lk);
  ui.stock_app = car_stock_app;
  memcpy(u, &ui, sizeof ui);
  lock_out(&ui_lk);
}

void ui_far(char *to, int cap, const ui_state *u)
{
  char e[60] = "";
  if (u->exit > 0) fmt(e, sizeof e, tr("exit %d"), u->exit);
  if (!u->distance[0] && e[0] >= 'a' && e[0] <= 'z') e[0] = (char)(e[0] - 32);      /* it begins the line: "Exit 2" */
  fmt(to, cap, "%s%s%s", u->distance, u->distance[0] && e[0] ? ", " : "", e);
}

void ui_video_bad(int bad) { lock_in(&ui_lk); ui.video_bad = bad; lock_out(&ui_lk); }

/* ---- what CarLife (carWith, Car+, CarLife+) puts on the pages; the same ui_state as Android Auto uses ---- */
void ui_carlife(int stage, int connected, const char *head, const char *detail)
{
  lock_in(&ui_lk);
  static char last[80];                                /* in English, as the log is */
  int news = !str_eq(last, head);
  put(last, sizeof last, head);
  ui.connected = connected;
  ui.stage = stage;
  if (stage != AA_RUNNING) { ui.projecting = ui.guiding = ui.playing = ui.exit = ui.exit_angle = ui.lanes[0] = 0; }
  if (stage < AA_RUNNING) { ui.title[0] = ui.artist[0] = ui.album[0] = 0; }
  put(ui.head, sizeof ui.head, tr(head));
  put(ui.detail, sizeof ui.detail, tr(detail ? detail : ""));
  lock_out(&ui_lk);
  if (news) LOG("[ui] %s%s%s", head, detail[0] ? ": " : "", detail);
}
void ui_carlife_video(int on) { lock_in(&ui_lk); ui.projecting = on; lock_out(&ui_lk); }
void ui_carlife_song(const char *title, const char *artist)
{
  lock_in(&ui_lk);
  put(ui.title, sizeof ui.title, title ? title : "");
  put(ui.artist, sizeof ui.artist, artist ? artist : "");
  lock_out(&ui_lk);
}
void ui_carlife_playing(int on) { lock_in(&ui_lk); ui.playing = on; lock_out(&ui_lk); }

static int has(const char *t, const char *what)
{
  for (; *t; t++) { int i = 0; while (what[i] && t[i] == what[i]) i++; if (!what[i]) return 1; }
  return 0;
}

static volatile int silent;                            /* over Wi-Fi: it took the connection and never answered */
int session_silent(void) { return silent; }
static volatile int refused;
int session_refused(void) { return refused; }

static void show_stage(int stage, const char *why)
{
  static const char *const heads[] = { "", "Greeting the phone", "Securing the connection", "Waiting for the phone's consent", "Telling the phone about this screen", "Opening the channels", "Android Auto" };
  char d[400];
  if (stage >= AA_VERSION && stage <= AA_RUNNING) { ui_link(1, heads[stage], stage == AA_VERSION ? "Look at the phone: it may ask for permission." : ""); goto out; }
  if (stage == AA_ENDED) { ui_link(1, "Disconnected", why); goto out; }
  if (stage != AA_FAILED) goto out;
  refused = has(why, "refuses us, status");
  if (has(why, "alert 4") || has(why, "authenti") || has(why, "certificate"))
    fmt(d, sizeof d, "%s", session_built_in() ? "The phone did not accept the app's own certificate. The log has its answer." : "The phone did not accept the certificate from your USB stick. The log has its answer.");
  else if (by_air && has(why, "no answer to our greeting")) {   /* its server is still busy with a visitor that has gone */
    silent = 1;
    fmt(d, sizeof d, "The phone does not answer. In its Android Auto settings, menu: Stop head unit server, then Start head unit server. Then press Try again.");
  }
  else fmt(d, sizeof d, "%s", why);
  ui_link(1, "It did not work", d);
out:
  if (stage == AA_VERSION) dim_cover(0, 0);            /* the last song belongs to the last session */
  lock_in(&ui_lk);
  ui.stage = stage;
  if (stage != AA_RUNNING) ui.projecting = ui.guiding = ui.playing = ui.exit = ui.exit_angle = ui.lanes[0] = 0;
  if (stage == AA_VERSION) ui.title[0] = ui.artist[0] = ui.album[0] = 0, ui.at = ui.lasts = 0;
  lock_out(&ui_lk);
}

/* ---- called by the core, with its lock held ---- */
static void on_log(void *c, int level, const char *t) { (void)c; log_line(level, "%s", t); }
static u32 on_ms(void *c) { (void)c; return GetTickCount(); }
static void on_wake(void *c) { (void)c; usb_wake(); }
static void on_video(void *c, const u8 *p, u32 n, u32 ts, int config) { (void)c; video_push(p, n, ts, config); }
static volatile int map_pic;                           /* this session's live map in a size of its own: width * 65536 + height, or 0 */
static volatile int map_wide;                          /* this session's map has the live one's size */
static void on_map(void *c, const u8 *p, u32 n, u32 ts, int config)
{
  (void)c;
  if (!map_ours) map_push(p, n, config);
  else if (map_over) aa_map_done(core, 1);
  else if (cluster_push(p, n, ts, config)) aa_map_done(core, 1);
}
static void on_cover(void *c, const u8 *p, u32 n) { (void)c; dim_cover(p, n); }
static void on_turn_picture(void *c, const u8 *p, u32 n) { (void)c; dim_turn_picture(p, n); }
static void on_audio(void *c, int stream, const u8 *p, u32 n) { (void)c; sound_data(stream, p, n); }

static void on_aac(void *c, const u8 *p, u32 n) { (void)c; sound_aac(p, n); }

static int turn_ours, turn_refused, turn_proven;                    /* the next turn on the driver display's map is ours to show; the phone would not have it */
int session_turn_ours(void) { return turn_ours; }
static volatile int map_low;                           /* 1: this phone keeps its map above the song's place; -1: there is no room for the song at all; 0: it was not asked to */
int session_map_low(void) { return map_over ? 0 : map_low; }
int session_song_fits(void) { return map_low >= 0 && !map_over; }      /* Music switched on in a session that began without it: the song is there at once, over the map's lower edge, and from the next connection on the map is above it */
int session_map_light(void) { return g_set.map_theme ? g_set.map_theme == 1 : !at_night; }

static void on_event(void *c, int e, int a, int b, const char *t)
{
  static int other_exit, last_song;                    /* last_song: how far the one before this was, */
  static u32 last_song_at;                             /* when the next one came */
  (void)c;
  switch (e) {
  case AA_EV_STAGE:
    if (a == AA_ENDED || a == AA_FAILED) { video_stop(); map_start(0); cluster_stop(); sound_quiet(); mic_open(0); }
    if ((a == AA_ENDED || a == AA_FAILED) && g_set.ui_theme == 2 && core && aa_theme_trouble(core)) { g_set.ui_theme = 1; settings_save(); LOGE("[session] the phone does not bear another theme while it runs: from now on it is told one as it connects only"); }
    if (a == AA_RUNNING) turn_proven = 1;              /* what goes wrong after that has another cause */
    if (a == AA_FAILED && turn_ours && !turn_proven) { turn_refused = 1; LOGE("[session] it failed with version 4.3: from now on 1.6 is asked for, and the phone draws the next turn itself"); }
    if ((a == AA_ENDED || a == AA_FAILED) && aac_asked && !aac_proven && got_to >= AA_DISCOVERY && got_to < AA_RUNNING && !aac_refused) { aac_refused = 1; LOGE("[session] it ended while the channels were being set up, with the music offered as AAC: as plain samples from now on, until the app is started again"); }
    got_to = a;
    if (a == AA_RUNNING) { runs_at = GetTickCount(); sound_runs(); }
    show_stage(a, t);
    break;
  case AA_EV_PHONE: lock_in(&ui_lk); put(ui.phone, sizeof ui.phone, t); lock_out(&ui_lk); break;
  case AA_EV_VIDEO: LOG("[session] the picture %s", a ? "starts" : "stops"); lock_in(&ui_lk); ui.projecting = a; lock_out(&ui_lk); break;
  case AA_EV_VIDEO_FOCUS:
    LOG("[session] %s", a ? "the phone wants the screen" : "the user leaves Android Auto");
    if (a) aa_video_focus(core, on_screen); else { aa_video_focus(core, 0); lock_in(&ui_lk); ui.projecting = 0; lock_out(&ui_lk); }
    break;
  case AA_EV_MAP:
    LOG("[session] the map %s", a ? "starts" : "stops");
    if (!map_ours) { map_start(a && g_set.map && !car_small_display()); break; }
    if (map_over) break;
    map_quiet = a ? 0 : GetTickCount() | 1;            /* session_tick ends it: when a whole picture is asked for, it stops and starts at once */
    if (a) cluster_start(AA_MAP_W, AA_MAP_H, (AA_MAP_W - CLUSTER_W) / 2, 0, CLUSTER_W, CLUSTER_H);
    break;
  case AA_EV_AUDIO: sound_stream(a, b); break;
  case AA_EV_AUDIO_FOCUS: sound_focus(a); break;
  case AA_EV_MIC: mic_open(a); break;
  case AA_EV_EXIT: lock_in(&ui_lk); ui.exit = b >= 1 && b <= 360 ? a : 0; ui.exit_angle = b >= 1 && b <= 360 ? b : 0; other_exit = 1;      /* a number without an angle is not shown, nor an arrow drawn from it: Waze's is not the exit */ lock_out(&ui_lk); break;
  case AA_EV_TURN:                                     /* how far it was to the last turn is not left standing beside a new one. Some phones say how far first, and then which turn */
    lock_in(&ui_lk);
    if ((a != ui.sign || other_exit || !str_eq(ui.turn, t)) && GetTickCount() - far_at > 100) ui.distance[0] = 0;
    other_exit = 0;
    put(ui.turn, sizeof ui.turn, t); ui.sign = a; ui.guiding = b;
    if (!b) ui.distance[0] = ui.lanes[0] = 0, ui.exit = ui.exit_angle = 0;
    lock_out(&ui_lk);
    break;
  case AA_EV_DISTANCE: lock_in(&ui_lk); put(ui.distance, sizeof ui.distance, t); far_at = GetTickCount(); lock_out(&ui_lk); break;
  case AA_EV_SONG:
    lock_in(&ui_lk);
    if (!a && ui.title[0] && !str_eq(ui.title, t)) { if (ui.at) last_song = ui.at, last_song_at = GetTickCount(); ui.at = 0; }      /* the next song: how far it is comes a second later, and until then the last one's stood there */
    if (a == 3) ui.lasts = b; else if (a == 2) put(ui.album, sizeof ui.album, t); else if (a) put(ui.artist, sizeof ui.artist, t); else put(ui.title, sizeof ui.title, t); lock_out(&ui_lk); break;
  case AA_EV_LANES: lock_in(&ui_lk); put(ui.lanes, sizeof ui.lanes, t); lock_out(&ui_lk); break;
  case AA_EV_PLAYING:
    sound_playing(a);
    lock_in(&ui_lk); ui.playing = a;
    if (last_song && b >= last_song && b <= last_song + 2 && GetTickCount() - last_song_at < 1500) last_song = 0;      /* once more the last one's, after the next one's title: the phone does so, and 0:00 0:06 0:01 was seen */
    else ui.at = b, last_song = 0;
    lock_out(&ui_lk); break;
  }
}

/* ---- the identity: a certificate with its key, which the user brings on a stick (log.c, take_from) ----
 * A phone talks to nobody without one that the authority behind Android Auto has signed, so none is made here and none is in the package. */
static int identity_from(const wchar_t *dirp, const wchar_t *cert, const wchar_t *key)     /* ID_... */
{
  wchar_t a[320], b[320];
  DWORD an = 0, bn = 0;
  wsprintfW(a, L"%s%s", dirp, cert);
  wsprintfW(b, L"%s%s", dirp, key);
  if (!ihu_file_exists(a) || !ihu_file_exists(b)) return ID_MISSING;
  u8 *c = ihu_read_file(a, &an), *k = ihu_read_file(b, &bn);
  int ok = c && k && !aa_identity(core, c, an, k, bn);
  if (c) ihu_free(c);
  if (k) { memset(k, 0, bn); ihu_free(k); }
  return ok ? ID_GOOD : ID_UNUSABLE;
}

static volatile int identity_news = 1, built_in;
void session_identity(void) { identity_news = 1; }
int session_built_in(void) { return built_in; }
int session_ready(void)                                /* only while there is no session, and always on the thread of usb.c */
{
  static int state;
  if (identity_news) {
    identity_news = 0;
    touch_stack(40);
    state = ID_MISSING; built_in = 0;
    if (core) {
      state = identity_from(g_data, L"user-cert.pem", L"user-key.pem");   /* your own, brought on a stick, comes first */
      if (state == ID_MISSING) { state = identity_from(g_app, L"default-cert.pem", L"default-key.pem"); built_in = state == ID_GOOD; }
    }
    LOG("[id] identity: %s", state == ID_GOOD ? (built_in ? "the built-in certificate is in use" : "your own certificate from the stick is in use")
        : state == ID_MISSING ? "none could be loaded, not even the built-in one" : "your certificate from the stick cannot be used, see above (take it off the stick to fall back to the built-in one)");
    lock_in(&ui_lk); ui.identity = state; lock_out(&ui_lk);
  }
  return state == ID_GOOD;
}

void random_bytes(u8 *out, u32 n)
{
  int ok = CeGenRandom(n, out);
  u32 t = GetTickCount();
  for (u32 i = 0; i < n && i < 4; i++) out[i] ^= (u8)(t >> 8 * i);
  if (!ok) LOGE("[id] the unit gives no random numbers, error %u: the connection is not safe from others", GetLastError());
}

/* the compiler does not probe large frames and Windows CE commits a stack page by page: touch them in order */
__attribute__((noinline)) void touch_stack(int pages)
{
  char page[3800];
  page[0] = page[3799] = (char)pages;
  __asm__ volatile("" : : "r"(page) : "memory");       /* or the compiler keeps only the two bytes */
  if (pages > 1) touch_stack(pages - 1);
  __asm__ volatile("" : : "r"(page) : "memory");       /* not a tail call */
}

/* ---- the connection ---- */
#define FINGERS 10
static struct { int used, id, x, y; } finger[FINGERS];      /* as the page reports them */

void session_start(void)
{
  static const aa_host host = { 0, on_log, on_event, on_video, on_audio, on_wake, on_ms, on_cover, on_map, on_turn_picture, on_aac };
  lock_init(&lk);
  lock_init(&ui_lk);
  core = aa_new(&host, ihu_alloc, ihu_free);
  if (!core) LOGE("[session] no memory");
}

/* An IHU 3.0 is the one without libomxr_core.dll. Its driver display is reached in another way than that of a 3.2: clusterout.c, not plane.c */
int old_unit(void)
{
  static volatile int old_state, old_at_it;
  int st = __atomic_load_n(&old_state, __ATOMIC_ACQUIRE);
  if (st) return st == 1;
  while (__atomic_exchange_n(&old_at_it, 1, __ATOMIC_ACQUIRE)) Sleep(1);
  st = __atomic_load_n(&old_state, __ATOMIC_ACQUIRE);
  if (!st) { st = LoadLibraryW(L"libomxr_core.dll") ? 2 : 1; __atomic_store_n(&old_state, st, __ATOMIC_RELEASE); }
  __atomic_store_n(&old_at_it, 0, __ATOMIC_RELEASE);
  return st == 1;
}

/* the picture the phone is asked for, and the part of it that is shown */
static void shape(int *pw, int *ph, int *uw, int *uh)
{
  int h = g_set.resolution, w = h == 480 ? 800 : h == 1080 ? 1920 : 1280, used_w, used_h, plane = video_plane();
  if (plane) h = g_set.lines_30, w = h * 16 / 9;       /* an IHU 3.0: 1280x720 or 1920x1080, and the middle 640 or 960 columns of it, both seen on its video plane in a car */
  if (g_set.portrait && h != 480 && !plane) {          /* 480 lines are what is left when nothing else works: always lying */
    w = 720; h = 1280;
    used_w = w;
    used_h = (w * g_set.full_h / g_set.full_w + 2) & ~3;
    if (used_h > h) used_h = h;
  } else if (g_set.exact && h == 1080 && !plane && g_set.full_w <= w && g_set.full_h <= h) {      /* nothing is scaled: a point of the phone is a point here. Even, as the colours have half the points */
    used_w = g_set.full_w & ~1; used_h = g_set.full_h & ~1;
  } else {
    used_h = h;
    used_w = plane ? h * 8 / 9 : (h * g_set.full_w / g_set.full_h + 2) & ~3;
    if (used_w > w) used_w = w;
  }
  *pw = w; *ph = h; *uw = used_w; *uh = used_h;
}

static int dpi_of(int uw, int h) { return g_set.dpi ? video_plane() ? g_set.dpi * h / 720 : g_set.dpi : 160 * uw * g_set.size / (g_set.full_w * 100); }

/* The small view has the scale of full screen, which is that of the car's own Android Auto there: 748x480 points at 160 to the inch, one for each of the screen's (read from
 * the program of an IHU 3.2). A phone puts its bar at the lower edge when its picture is high enough, else at the left. Seen with Android Auto 18.2: below at 467 points, at
 * the left at 441 */
int session_bar(int high)
{
  enum { BAR = 80, HIGH = 467 };                       /* both in points of 160 to the inch */
  int w, h, uw, uh, dpi;
  if (cl_active() || video_plane() || !g_set.small_layout || (core && aa_layout_trouble(core))) return 0;
  shape(&w, &h, &uw, &uh);
  dpi = dpi_of(uw, h);
  return high * uw * 160 >= HIGH * dpi * g_set.full_w ? (BAR * dpi * g_set.full_w + 80 * uw) / (160 * uw) : 0;
}
int session_corner(void) { return cl_active() ? -1 : video_corner(part_h); }

int session_dpi_normal(void)
{
  int w, h, uw, uh;
  shape(&w, &h, &uw, &uh);
  return 160 * (video_plane() ? uw * 720 / h : uw) / g_set.full_w;      /* on an IHU 3.0 as at 720 lines, whichever is used */
}

static int of_picture(int rows, int ph, int dh)        /* rows of the plane from its edge on, in rows of a picture of ph that is shown dh high in the middle of it */
{
  rows -= (H_PLANE - dh) / 2;
  return rows > 0 ? rows * ph / dh : 0;
}

void session_open(int wireless)
{
  static aa_config c;
  int w, h, uw, uh, cx, cy, wide, ours_map, t_ours = 0, song = 0;
  touch_stack(40);
  silent = refused = 0;
  shape(&w, &h, &uw, &uh);
  memset(&c, 0, sizeof c);
  c.width = w; c.height = h; c.fps = video_plane() ? 30 : g_set.fps;
  c.margin_w = w - uw; c.margin_h = h - uh;
  cx = c.margin_w / 2; cy = c.margin_h / 2;
  c.dpi = dpi_of(uw, h);
  c.touch_w = uw; c.touch_h = uh;
  c.unacked = wireless && g_set.unacked < 8 ? 8 : g_set.unacked;      /* an answer takes longer through the air */
  c.touch_micros = g_set.touch_micros; c.ui_theme = g_set.ui_theme;
  c.turn_pictures = g_set.turn_pictures;
  c.right_hand_drive = g_set.right_hand_drive; c.mic = 1 /* switched off it is silent, see mic.c */; c.hide_clock = g_set.hide_clock;
  c.protocol = g_set.protocol;
  c.silence = wireless ? 10000 : 5000;                 /* seen on the cable: a phone that takes and gives nothing until it is reset */
  c.map_dpi = g_set.map && g_set.display && !car_small_display() ? g_set.map_dpi : 0;
  wide = g_set.map == MAP_LIVE;
  c.map_w = wide ? AA_MAP_LIVE_W : AA_MAP_H;
  c.map_theme = g_set.map_theme;     /* 0: the phone switches this map between day and night, like the main screen. 1: always light, 2: always dark. A theme sent here can't change until the phone reconnects */
  wide = wide && c.map_dpi;
  ours_map = wide && old_unit();                       /* a 3.2 has the same map, and shows it with map.c and plane.c */
  c.map_ahead = ours_map ? 2 : wide ? 3 : 1;           /* the faster units take one more, and pass over what is late */
  if (wide) {                                          /* seen in a car with a 3.0 */
    c.map_beside = 1;
    c.map_dpi = g_set.live_dpi;
    static const int covered[3][3] = { { 80, 44, 72 }, { 40, 22, 36 }, { 0, 0, 0 } };      /* the car's own theme: the gauges lie over both sides, and the car's frame over some rows above
                                                                                            and below, there from row 411 on, measured on photographs. A theme with a larger opening: half
                                                                                            of that, until one is measured. And all of the plane */
    const int *cov = covered[g_set.live_area == 3 ? 2 : g_set.live_area < 0 || g_set.live_area > 2 ? 0 : g_set.live_area];      /* 3, a picture of one's own size: nothing covered either */
    c.map_edge_x = g_set.live_edge_x >= 0 ? g_set.live_edge_x : cov[0]; c.map_edge_top = g_set.live_edge_top >= 0 ? g_set.live_edge_top : cov[1]; c.map_edge_y = g_set.live_edge_y >= 0 ? g_set.live_edge_y : cov[2];
    if (c.map_edge_x > 300) c.map_edge_x = 300;        /* something of 640x480 stays */
    if (c.map_edge_top + c.map_edge_y > 400) { c.map_edge_top = 44; c.map_edge_y = 72; }
    LOG("[session] the live map: %d dpi; the phone is told that %d points at each side, %d above and %d below are covered on the driver display (area %d)", c.map_dpi, c.map_edge_x, c.map_edge_top, c.map_edge_y, g_set.live_area);
    t_ours = !g_set.map_card && !turn_refused;
    c.map_no_card = g_set.map_card != 1 && !turn_refused;      /* ours, or off: neither the phone's card nor ours */
    if (g_set.map_card == 2) LOG("[session] turn by turn is off: the phone is asked to leave its card out of the live map, and none is drawn");
    int pw = g_set.live_w, ph = g_set.live_h, coded_w = 0, coded_h = 0, card = STRIP_Y + STRIP_H + 6, tight = 120, under = H_PLANE - SONG_Y + 6, high = H_PLANE;      /* card: the lowest that leaves our card out, in rows of the plane. With a song below the map less than that, tight: what is left is high enough to drive by. under: what the song takes */
    if (g_set.live_area == 3 && (g_set.live_w || g_set.live_h)) {      /* "Custom": a picture of another size, for a driver display that shows more than the car's own theme does */
      for (int k = 2; k <= 8 && pw >= 200 && ph >= 200 && !aa_map_coded(pw, ph, 0, 0); k++) {      /* larger than a phone sends, as a display of 2400x700: the same shape, a half, a third... of it */
        if (!aa_map_coded(g_set.live_w / k, g_set.live_h / k, 0, 0)) continue;
        pw = g_set.live_w / k; ph = g_set.live_h / k;
        LOG("[session] the live map in %dx%d is more than a phone sends: 1/%d of it is asked for, the same shape", g_set.live_w, g_set.live_h, k);
      }
      if (old_unit() || pw < 200 || ph < 200 || !aa_map_coded(pw, ph, &coded_w, &coded_h))
        LOG("[session] the live map in %dx%d is not asked for: %s. It stays 640x480", g_set.live_w, g_set.live_h, old_unit() ? "an IHU 3.0 draws it another way" : "from 200x200 on, and a shape that fits 1920x1080 or 1080x1920 when made smaller, is what a phone sends");
      else {
        int dw, dh;
        live_fit(pw, ph, g_set.live_fill, &dw, &dh);
        c.map_pic_w = pw; c.map_pic_h = ph;
        if (g_set.live_edge_x < 0) c.map_edge_x = c.map_edge_x * pw / dw;      /* the three choices are in points of the plane; numbers from the file are in points of this picture */
        if (g_set.live_edge_top < 0) c.map_edge_top = c.map_edge_top * ph / dh;
        if (g_set.live_edge_y < 0) c.map_edge_y = c.map_edge_y * ph / dh;
        if (c.map_edge_x > pw * 2 / 5) c.map_edge_x = pw * 2 / 5;
        if (c.map_edge_top + c.map_edge_y > ph * 4 / 5) c.map_edge_top = c.map_edge_y = 0;
        card = of_picture(card, ph, dh); tight = of_picture(tight, ph, dh); under = of_picture(under, ph, dh); high = ph;
        LOG("[session] the live map is asked for in %dx%d, the middle of a picture of %dx%d, and shown as %dx%d on the plane of 640x480 (%s); covered: %d at each side, %d above, %d below", pw, ph, coded_w, coded_h, dw, dh, g_set.live_fill ? "all of it, whatever its shape" : "in its own shape", c.map_edge_x, c.map_edge_top, c.map_edge_y);
      }
    }
    if (g_set.map_song) {
      int top = t_ours && c.map_edge_top < tight ? tight : c.map_edge_top, below = c.map_edge_y < under ? under : c.map_edge_y;
      song = top + below <= high * 3 / 4;
      if (song) {
        c.map_edge_top = top; c.map_edge_y = below; card = tight;
        if (!g_set.live_area && g_set.live_edge_x < 0) c.map_edge_x = 96;      /* what the phone writes in the lower corners is now where the gauges are widest: with 80 the last letter of "Google Maps" was cut (on photographs of an IHU 3.0) */
      }
      LOG("[session] music on the live map: %s, %d of %d rows covered above and %d below", song ? "below it" : "no room for the song", c.map_edge_top, high, c.map_edge_y);
    }
    if (t_ours) { if (c.map_edge_top < card) c.map_edge_top = card; c.protocol = 43; }      /* the lowest that leaves the card out. From 5.0 on other things change as well */
    else if (c.protocol < 6) c.protocol = 6;           /* 1.1 knows nothing of displays; aasdk, which has their fields, asks for 1.6 */
  }
  /* 4.3 for every phone, from 3.8.23: only a head unit of 4.3 or newer that names no way out of its own gets the phone's button for leaving Android Auto, the arrow
   * down on its bar (the phone's app 18.2, read). 3.2 to 3.4 said 4.3 with our turn card, which was as it came then; since 3.5.0 the card is the navigation app's and
   * 1.6 was said, without the button. protocol_plain = 1 in settings.txt: as from 3.5.0 to 3.8.22 */
  if (!g_set.plain_protocol && !turn_refused && c.protocol < 43) c.protocol = 43;      /* a phone that refuses 4.3 is asked with 1.x the next time, as with our card */
  map_low = song ? 1 : g_set.map_song && wide ? -1 : 0;
  c.map_touch = wide && g_set.live_touch;
  aac_asked = c.aac = wireless && g_set.wifi_aac && !aac_refused;
  c.sound_ahead = wireless ? 16 : 0;
  c.location = g_set.car_position && !old_unit();      /* only if it is wanted, and only seen on a 3.2 */
  plain_why = 0; got_to = 0; far_at = GetTickCount() - 1000;
  sound_way(wireless);
  c.bluetooth[0] = 0; c.bluetooth_waits = 0;
  if (!str_eq(g_set.bluetooth, "off")) {               /* bluetooth_address = off: calls as up to 3.8.17, the phone is told nothing */
    put(c.bluetooth, sizeof c.bluetooth, g_set.bluetooth);
    net_calls(&c);
    if (!wireless) net_hotspot(&c);
  }
  put(c.name, sizeof c.name, "Android Auto+");
  put(c.version, sizeof c.version, APP_VERSION);
  random_bytes(c.seed, 32);
  LOG("[session] a new one, %s: %dx%d at %d, of which %dx%d from %d,%d is shown on %dx%d, %d dpi", wireless ? "over Wi-Fi" : "on the cable", w, h, c.fps, uw, uh, cx, cy, g_set.full_w, g_set.full_h, c.dpi);
  LOG("[session] with: driver display %d, its map %d (%s), protocol %d, small layout %d, microphone %d, wireless %d, take over %d, %d pictures ahead, music %s, IHU 3.0 %d, OpenMAX %s", g_set.display, g_set.map,
      !c.map_dpi ? "not offered" : ours_map ? "in the car's own way" : wide ? "live" : "still", c.protocol, g_set.small_layout, g_set.mic, g_set.wireless, g_set.take_over, c.unacked, c.aac ? "as AAC" : "plain", ihu30(), old_unit() ? "no" : "yes");
  lock_in(&ui_lk); ui.phone[0] = ui.turn[0] = ui.distance[0] = ui.title[0] = ui.artist[0] = 0; ui.projecting = ui.guiding = ui.playing = ui.sign = ui.exit = ui.exit_angle = ui.at = ui.lasts = 0; lock_out(&ui_lk);
  video_start(w, h, cx, cy, uw, uh);
  lock_in(&lk);
  by_air = wireless;
  used_w = uw; used_h = uh; crop_x = cx; crop_y = cy; part_h = uh * part / 10000 & ~1;
  map_ours = ours_map; map_over = 0; map_quiet = 0; turn_ours = t_ours;
  __atomic_store_n(&map_pic, c.map_pic_w << 16 | c.map_pic_h, __ATOMIC_RELEASE);
  __atomic_store_n(&map_wide, wide, __ATOMIC_RELEASE);
  pinch.on = c.map_touch; pinch.step = 0;
  pinch.x = (c.map_pic_w ? c.map_pic_w : c.map_w) / 2; pinch.y = (c.map_edge_top + (c.map_pic_h ? c.map_pic_h : AA_MAP_H) - c.map_edge_y) / 2;
  started_at = stats_at = GetTickCount(); link_asked = 0;
  memset(&before, 0, sizeof before);
  fingers_reset(uw);
  memset(finger, 0, sizeof finger);                    /* one that was down when the last session broke off never came up */
  aa_start(core, &c);
  if (car_small_display()) aa_map(core, 0);            /* it may have become known since the offer was made */
  aa_driving(core, restricted ? AA_DRIVE_RESTRICTED : AA_DRIVE_FREE);
  aa_night(core, at_night);
  if (placed) aa_location(core, place_lat, place_lon);
  aa_video_focus(core, on_screen);
  if (g_set.small_layout) aa_layout(core, used_h - part_h);
  part_at = started_at; look = part_h < used_h ? 2 : 0;
  dark_at = 0; dark_away = dark_tries = dark_given_up = 0; dark_was = band_was = 100;      /* nothing seen yet: not taken for a picture that was lost */
  lock_out(&lk);
}

void session_feed(const u8 *p, u32 n) { lock_in(&lk); aa_feed(core, p, n); lock_out(&lk); }
int session_out(u8 *p, int cap) { lock_in(&lk); int n = aa_next_out(core, p, cap); lock_out(&lk); return n; }
void session_drop(const char *why) { if (!core) return; lock_in(&lk); aa_drop(core, why); lock_out(&lk); }
void session_bye(void) { cluster_stop(); cl_stop(); if (!core) return; lock_in(&lk); aa_bye(core); lock_out(&lk); }
int session_crossed(void) { aa_counts c; if (!core) return 0; lock_in(&lk); aa_get_counts(core, &c); lock_out(&lk); return c.foreign != 0; }
int session_stage(void) { return core ? aa_stage_of(core) : AA_IDLE; }
void session_video_done(int frames) { if (cl_active() || !core) return; lock_in(&lk); aa_video_done(core, frames); lock_out(&lk); }
int session_map_size(int *w, int *h) { int v = __atomic_load_n(&map_pic, __ATOMIC_ACQUIRE); *w = v >> 16; *h = v & 0xFFFF; return v != 0; }
int session_map_wide(void) { return __atomic_load_n(&map_wide, __ATOMIC_ACQUIRE); }
void session_map_done(int frames) { lock_in(&lk); aa_map_done(core, frames); lock_out(&lk); }
void session_map(int on)
{
  if (cl_active() || !core) return;
  if (car_small_display()) on = 0;
  lock_in(&lk);
  if (!map_ours) { aa_map(core, on); map_start(on); }  /* the one on an IHU 3.0: session_tick */
  lock_out(&lk);
}
void session_map_again(void) { if (cl_active() || !core) return; lock_in(&lk); if (!map_over) aa_map_again(core); lock_out(&lk); }
void session_map_over(void) { if (cl_active() || !core) return; lock_in(&lk); map_over = 1; aa_map(core, 0); lock_out(&lk); }
void session_audio_focus(int state, int by_itself)
{
  if (state == AA_FOCUS_GAIN) dim_again();
  if (cl_active()) { cl_focus_in(state, by_itself); return; }      /* CarLife: pause the phone when the car takes its sound, play again when it comes back */
  if (!core) return;
  lock_in(&lk); aa_audio_focus(core, state, by_itself); lock_out(&lk);
}
void session_mic(const short *pcm, int samples) { if (cl_active() || !core) return; lock_in(&lk); aa_mic(core, pcm, samples); lock_out(&lk); }
void session_driving(int r)
{
  lock_in(&lk); restricted = r;
  /* CarLife has no message for "the car drives": the protocol only carries the car's speed on request (0x1800F), see docs/XIAOMI_PROJECTION_RESEARCH.md */
  if (core) aa_driving(core, r ? AA_DRIVE_RESTRICTED : AA_DRIVE_FREE);
  lock_out(&lk);
}
void session_night(int n) { lock_in(&lk); at_night = n; if (core) aa_night(core, n); lock_out(&lk); }
void session_location(int lat, int lon) { if (cl_active()) return; lock_in(&lk); placed = 1; place_lat = lat; place_lon = lon; if (core) aa_location(core, lat, lon); lock_out(&lk); }
void session_key(int code)
{
  if (cl_active()) { sound_user(); cl_key_in(code); return; }
  if (!core) return;      /* no phone: a key is nobody's wish for music, see sound_user */
  sound_user();
  lock_in(&lk); aa_key(core, code, 1); aa_key(core, code, 0); lock_out(&lk);
}
/* The phone's calls go over the car's Bluetooth. Twenty seconds are given: a phone that is told the car's address connects by itself. Its address stays in this function. */
int session_calls_missing(void)
{
  char a[18];
  u32 now = GetTickCount(), age = now - started_at;
  if (!core || by_air || str_eq(g_set.bluetooth, "off")) return 0;
  if (age > 8000 && (!link_asked || now - link_asked > 30000)) { link_asked = now | 1; calls_again(); }
  if (age < 20000) return 0;
  lock_in(&lk); aa_phone_bluetooth(core, a); lock_out(&lk);
  int r = calls_linked(a) == 0;
  memset(a, 0, sizeof a);
  return r;
}
int session_talking(void) { if (cl_active() || !core) return 0; lock_in(&lk); int r = aa_talking(core); lock_out(&lk); return r; }
int session_voice(void) { if (cl_active() || !core) return 0; sound_user(); lock_in(&lk); int r = aa_voice(core); lock_out(&lk); return r; }
void session_place(int x, int y, int w, int h, int part)
{
  if (cl_active()) { cl_place(x, y, w, h); return; }
  screen_place(x, y, w, h, part);
}
void session_screen(int ours)
{
  if (cl_active()) return;
  if (!core) return;
  lock_in(&lk);
  if (ours != on_screen) {
    if (!ours) dark_look();
    on_screen = ours; aa_video_focus(core, ours);
    if (ours) { dark_away = 0; dark_wait(); }
  }
  lock_out(&lk);
}

void session_part(int p)
{
  if (cl_active()) return;
  if (!core) return;
  lock_in(&lk);
  if (p != part) {
    dark_look(); dark_wait();
    part = p; part_h = used_h * p / 10000 & ~1;
    if (g_set.small_layout) aa_layout(core, used_h - part_h);
    part_at = GetTickCount(); look = part_h < used_h ? 2 : 0;
  }
  lock_out(&lk);
}

void session_video_again(void)                         /* a decoder that starts anew needs a whole picture: the phone sends one when it gets the screen */
{
  if (cl_active()) { cl_video_again_in(); return; }
  if (!core) return;
  lock_in(&lk);
  if (on_screen) { aa_video_focus(core, 0); aa_video_focus(core, 1); }
  lock_out(&lk);
}

int session_720(const char *why)
{
  if (g_set.lines_30 == 720 || !ihu30()) return 0;
  LOGE("[session] 1080 lines: %s. 720 from now on, until 1080p is chosen again", why);
  g_set.lines_30 = 720;
  settings_save();
  return 1;
}

void session_smaller(void)
{
  if (g_set.resolution == 480) return;
  if (g_set.portrait) {
    LOGE("[session] no upright picture: a lying one from now on, and the phone is asked once more");
    g_set.portrait = 0;
    settings_save();
    usb_retry();
    return;
  }
  LOGE("[session] no picture at %d lines: 480 from now on, and the phone is asked once more", g_set.resolution);
  g_set.resolution = 480;
  settings_save();
  usb_retry();
}

void session_plain_sound(const char *why) { if (aac_asked) plain_why = why; }     /* called with the core at work: session_tick does it */
static void plain_sound(void)
{
  LOGE("[session] %s: plain samples from now on, and the phone is asked once more", plain_why);
  plain_why = 0; aac_asked = 0;
  g_set.wifi_aac = 0;
  settings_save();
  usb_retry();
}

void session_show(void)                                /* back, after the user has left Android Auto in the phone's menu */
{
  if (cl_active() || !core) return;
  LOG("[session] back to Android Auto");
  if (!core) return;
  lock_in(&lk); aa_video_focus(core, 1); lock_out(&lk);
}

void session_tick(void)
{
  u32 now = GetTickCount();
  lock_in(&lk);
  aa_tick(core);
  if (net_met()) aa_calls(core);
  dark_tick(now);
  if (look && now - part_at >= (look == 2 ? 1500 : 5000) && aa_stage_of(core) == AA_RUNNING) {      /* laid out anew, the phone leaves the hidden part black */
    int l = video_brightest(part_h + 12, used_h);
    if (l >= 0) { look--; LOG("[session] small view, %d of %d lines: the phone %s (brightest point below: %d)", part_h, used_h, l < 24 ? "has laid itself out for it" : "still draws below it", l); }
  }
  if (map_ours && !map_over && (g_set.map != MAP_LIVE || !g_set.display)) { LOG("[session] the driver display's map is switched off"); map_over = 1; cluster_stop(); aa_map(core, 0); }
  if (aac_asked && !aac_proven && !plain_why && aa_stage_of(core) == AA_RUNNING) {
    aa_counts c;
    aa_get_counts(core, &c);
    if (c.music_kind == 4) { aac_proven = 1; LOG("[session] the phone sends its music as AAC"); }
    else if (c.music_kind > 1 || (c.music_kind == 0 && now - runs_at > 10000)) session_plain_sound(c.music_kind ? "the phone has chosen a kind of sound that nobody offered" : "the phone has not set up its music, which was offered as AAC");
  }
  if (map_quiet && (int)(now - map_quiet) >= 1000) { map_quiet = 0; cluster_stop(); }
  if (now - stats_at >= 5000 && aa_stage_of(core) >= AA_TLS) {
    static unsigned decoded, drawn;
    aa_counts c;
    aa_get_counts(core, &c);
    LOGD("[stats] %u s: in %u kB, out %u kB, frames %u; pictures: %u came (%u kB), %u decoded, %u drawn; sound %u/%u/%u kB, mic %u kB; touches %u; ping %u ms; waiting to go out %u",
         (now - started_at) / 1000, (c.in_bytes - before.in_bytes) >> 10, (c.out_bytes - before.out_bytes) >> 10, c.in_frames - before.in_frames, c.video_frames - before.video_frames,
         (c.video_bytes - before.video_bytes) >> 10, video_pictures - decoded, screen_drawn - drawn, (c.audio_bytes[0] - before.audio_bytes[0]) >> 10, (c.audio_bytes[1] - before.audio_bytes[1]) >> 10,
         (c.audio_bytes[2] - before.audio_bytes[2]) >> 10, (c.mic_bytes - before.mic_bytes) >> 10, c.touches, c.ping_ms, c.queued);
    before = c; decoded = video_pictures; drawn = screen_drawn; stats_at = now;
  }
  lock_out(&lk);
  if (plain_why) plain_sound();
}

/* ---- fingers ----
 * The page says what the screen reports; core/fingers.c puts that right (a twist that is mirrored, a finger found again under a new number) and
 * the phone is told what comes out of it. Two fingers at most. */
static void tell_phone(void *unused, int action, int which, const finger_told *all, int n)
{
  aa_point p[FINGERS_MOST];
  (void)unused;
  for (int i = 0; i < n; i++) { p[i].id = all[i].id; p[i].x = all[i].x; p[i].y = all[i].y; }
  aa_touch(core, action, which, p, n);
}
static void gesture_log(void)                          /* after two fingers: what had to be put right, for whoever reads the log of a drive */
{
  static fingers_count at_start;
  static u32 began, lines;
  static int two;
  const fingers_count *c = fingers_counted();
  int down = fingers_down();
  if (down >= 2 && !two) { two = 1; began = GetTickCount(); at_start = *c; }
  if (down || !two) return;
  two = 0;
  if (lines++ < 300) LOG("[touch] two fingers for %u ms: %u reports, %u moves told; put right: numbers crossed %u, an axis exchanged %u, a finger found again %u, jumps held back %u; more fingers left out %u",
                         GetTickCount() - began, c->samples - at_start.samples, c->moves - at_start.moves, c->crossed - at_start.crossed, c->mirrored - at_start.mirrored,
                         c->found_again - at_start.found_again, c->jumps - at_start.jumps, c->left_out - at_start.left_out);
}
void session_touch(int kind, int id, int x, int y)
{
  finger_seen now[FINGERS];
  int n = 0, at = -1;
  if (cl_active()) { cl_touch_in(kind, id, x, y); return; }
  if (session_stage() != AA_RUNNING) return;
  if (kind == 0) { video_touched(); sound_user(); }
  if (video_plane()) graph30_finger();
  lock_in(&lk);
  for (int i = 0; i < FINGERS; i++) if (finger[i].used && finger[i].id == id) at = i;
  if (kind == 0 && at < 0) for (int i = 0; i < FINGERS && at < 0; i++) if (!finger[i].used) { at = i; finger[i].used = 1; finger[i].id = id; }
  if (kind != 3 && at < 0) { lock_out(&lk); return; }
  if (kind == 0 || kind == 2) { finger[at].x = x * used_w / 10000; finger[at].y = y * part_h / 10000; }
  if (kind == 1) finger[at].used = 0;
  if (kind == 2) { lock_out(&lk); return; }            /* told with 3, all of them at once */
  for (int i = 0; i < FINGERS; i++) if (finger[i].used) { now[n].id = (unsigned)finger[i].id; now[n].x = finger[i].x; now[n].y = finger[i].y; n++; }
  fingers_sample(now, n, GetTickCount(), tell_phone, 0);
  gesture_log();
  lock_out(&lk);
}
/* A test: does the phone's map on the driver display answer to fingers? Android Auto brings them there by their place; whether Google Maps listens was not to be seen in its program. One pinch
 * is two fingers level with each other, 120 points apart and then 240, or the other way round: a step in each beat, some 0.3 s in all. They rest before they go, so that nothing is flung. */
enum { PINCH_NEAR = 60, PINCH_FAR = 120, PINCH_MOVES = 10, PINCH_REST = 3 };
void session_map_pinch(int in)
{
  lock_in(&lk);
  int can = core && pinch.on && !map_over && session_stage() == AA_RUNNING;
  if (can && !pinch.step) { pinch.in = in; pinch.step = 1; }
  lock_out(&lk);
  LOG("[map] a pinch to zoom %s: %s", in ? "in" : "out", can ? "it is sent" : "there is no live map that takes fingers");
}
static void pinch_tick(void)
{
  lock_in(&lk);
  int n = pinch.step, moved = n - 2 < 0 ? 0 : n - 2 > PINCH_MOVES ? PINCH_MOVES : n - 2, far = (PINCH_FAR - PINCH_NEAR) * moved / PINCH_MOVES;
  int d = pinch.in ? PINCH_NEAR + far : PINCH_FAR - far;
  aa_point p[2] = { { 0, pinch.x - d, pinch.y }, { 1, pinch.x + d, pinch.y } };
  if (!n) { lock_out(&lk); return; }
  if (session_stage() != AA_RUNNING) { pinch.step = 0; lock_out(&lk); return; }
  pinch.step++;
  if (n == 1) aa_map_touch(core, AA_DOWN, 0, p, 1);
  else if (n == 2) aa_map_touch(core, AA_DOWN_MORE, 1, p, 2);
  else if (n <= 2 + PINCH_MOVES + PINCH_REST) aa_map_touch(core, AA_MOVE, 0, p, 2);
  else if (n == 3 + PINCH_MOVES + PINCH_REST) aa_map_touch(core, AA_UP_ONE, 1, p, 2);
  else { aa_map_touch(core, AA_UP, 0, p, 1); pinch.step = 0; }
  lock_out(&lk);
}
void session_touch_tick(void)                          /* fifty times a second: a finger that went is told after a moment, see fingers.h */
{
  if (cl_active()) return;
  if (core && pinch.step) pinch_tick();
  if (!core || !fingers_down()) return;
  lock_in(&lk);
  if (session_stage() == AA_RUNNING) fingers_tick(GetTickCount(), tell_phone, 0); else fingers_let_go(0, 0);
  gesture_log();
  lock_out(&lk);
}

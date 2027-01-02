/* dim.c - the driver display: what plays, with its cover, and while the phone guides the next turn in its place, with the lanes to take. Only if the user has switched it on,
 * the phone's small map (src/map.c) is there instead of the cover, as a still now and then; if they want it always, instead of the turn's sign too: the turn stays in words.
 * QVICIFBuiltInDIM of QtVictoriaIF.dll takes four lines and the path of a picture; the car shows them while this app has the sound.
 * On an 8-inch driver display the car always leaves the picture out (SoundArea.csc, DimSize 1), so the turn is in the first line in words too.
 * Its DIMManager.exe reads the picture itself (PNG, JPEG or BMP, 8 to 153599 bytes) and scales it. An IHU 3.0 takes the lines only. */
#include "unit.h"
#include "lanes.h"
#include "round.h"
#include "strip.h"

#define PICTURE_MOST 153599u
#define SIDE 200                                       /* of a cover made smaller here, as a BMP: 120 kB */
typedef struct { const char *p; u32 n; } text;

static lock lk;
static u8 *fresh;                                      /* a cover from the phone that has not been written yet */
static u32 fresh_n;
static volatile int news, again;
static u32 art[SONG_ART * SONG_ART], art_number;       /* the cover as points, for the live map; under the lock. 0: none */
static char cover[300];                                /* the file of the present cover, "" without one; written by the thread, under the lock */

/* ---- the navigation app's own picture of the next turn: from the phone's thread a copy, written to a file by ours ---- */
static u8 *turn_fresh;
static u32 turn_fresh_n;
static volatile int turn_news;
static char turn_file[300];                            /* "": this turn has none */
void dim_turn_picture(const u8 *p, u32 n)
{
  static u32 last_n, last_sum;
  u32 sum = 0;
  for (u32 i = 0; i < n; i += 7) sum = sum * 31 + p[i];
  if (n == last_n && sum == last_sum) return;          /* the same again, every few seconds */
  last_n = n; last_sum = sum;
  u8 *b = n && n <= PICTURE_MOST ? ihu_alloc(n) : 0;
  if (b) memcpy(b, p, n);
  lock_in(&lk);
  u8 *old = turn_fresh;
  turn_fresh = b; turn_fresh_n = b ? n : 0; turn_news = 1;
  lock_out(&lk);
  if (old) ihu_free(old);
}
static void take_turn_picture(void)
{
  static int turn, told;
  wchar_t w[320];
  DWORD put = 0;
  lock_in(&lk);
  u8 *b = turn_fresh;
  u32 n = turn_fresh_n;
  turn_fresh = 0; turn_news = 0;
  lock_out(&lk);
  turn_file[0] = 0;
  if (!b) return;
  turn = (turn + 1) % 4;                               /* another name each time: the display may keep a picture by its name */
  wsprintfW(w, L"%sturnpic%d.img", g_data, turn);
  HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (h != INVALID_HANDLE_VALUE) { WriteFile(h, b, n, &put, 0); CloseHandle(h); }
  if (put == n) { for (int i = 0; i < 299 && w[i]; i++) { turn_file[i] = (char)w[i]; turn_file[i + 1] = 0; } }
  if (told++ < 6) {                                    /* the first few in the log, to be looked at: what such a picture is like is not known yet */
    char x[100]; u32 k = n < 24 ? n : 24;              /* how it begins says what kind of picture it is; all of it filled the log */
    for (u32 j = 0; j < k; j++) fmt(x + 2 * j, 3, "%02x", b[j]);
    x[2 * k] = 0;
    LOG("[dim] the navigation app's picture of a turn, %u bytes, written: %d", n, put == n);
    LOG("[dim] png %s", x);
  }
  ihu_free(b);
}

/* ---- from the phone's thread: only a copy ---- */
void dim_cover(const u8 *p, u32 n)
{
  static u32 last_n, last_sum;
  u32 sum = 0;
  for (u32 i = 0; i < n; i += 7) sum = sum * 31 + p[i];
  int other = n != last_n || sum != last_sum;
  last_n = n; last_sum = sum;
  u8 *b = n ? ihu_alloc(n) : 0;
  if (b) memcpy(b, p, n);
  lock_in(&lk);
  u8 *old = fresh;
  fresh = b; fresh_n = b ? n : 0; news = 1;
  if (other) art_number = 0;                           /* the map may be drawn before the new one is ready: rather none than the last song's */
  lock_out(&lk);
  if (old) ihu_free(old);
}
void dim_cover_file(char *to, u32 cap)
{
  lock_in(&lk);
  fmt(to, cap, "%s", cover);
  lock_out(&lk);
}
void dim_again(void) { again = 1; }                    /* the car has given the sound back */

/* ---- the cover ---- */
static void le(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* the unit's Qt reads a picture */
static struct { void *(*make)(void *); void (*drop)(void *); int (*load)(void *, const u8 *, int, const char *), (*width)(const void *), (*height)(const void *); u32 (*pixel)(const void *, int, int); } qt;
typedef struct { u32 image[16]; int w, h; } source;    /* a QImage has 12 bytes */

static int source_open(source *s, const u8 *p, u32 n)  /* 1: it can be read, and source_close is due */
{
  static HANDLE gui;
  if (!gui) {
    HANDLE g = dll_load("Qt5Gui.dll");
    qt.make = dll_function(g, "??0QImage@@QAA@XZ");
    qt.drop = dll_function(g, "??1QImage@@UAA@XZ");
    qt.load = dll_function(g, "?loadFromData@QImage@@QAA_NPBEHPBD@Z");
    qt.width = dll_function(g, "?width@QImage@@QBAHXZ"); qt.height = dll_function(g, "?height@QImage@@QBAHXZ");
    qt.pixel = dll_function(g, "?pixel@QImage@@QBAIHH@Z");
    gui = g;                                           /* last: covers and lanes may come from two threads */
  }
  s->w = s->h = 0;
  if (!qt.make || !qt.drop || !qt.load || !qt.width || !qt.height || !qt.pixel) return 0;
  qt.make(s->image);
  if (qt.load(s->image, p, (int)n, 0) & 0xFF) { s->w = qt.width(s->image); s->h = qt.height(s->image); }
  if (s->w > 0 && s->h > 0 && s->w <= 4096 && s->h <= 4096) return 1;
  qt.drop(s->image);
  return 0;
}
static void source_close(source *s) { qt.drop(s->image); }
static u32 source_mean(const source *s, int x, int y, int side)      /* the point x, y of it as a square of this side: the mean of four */
{
  u32 r = 0, g = 0, b = 0;
  for (int k = 0; k < 4; k++) {
    u32 c = qt.pixel(s->image, (x * 2 + k % 2) * s->w / (side * 2), (y * 2 + k / 2) * s->h / (side * 2));
    r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255;
  }
  return r / 4 << 16 | g / 4 << 8 | b / 4;
}

#define BMP_SIZE (54 + SIDE * SIDE * 3)
static u8 *bmp_new(void)
{
  u8 *b = ihu_alloc(BMP_SIZE);
  if (!b) return 0;
  b[0] = 'B'; b[1] = 'M'; le(b + 2, BMP_SIZE); le(b + 6, 0); le(b + 10, 54);
  le(b + 14, 40); le(b + 18, SIDE); le(b + 22, SIDE); le(b + 26, 1 | 24 << 16); le(b + 30, 0); le(b + 34, SIDE * SIDE * 3); le(b + 38, 2835); le(b + 42, 2835); le(b + 46, 0); le(b + 50, 0);
  return b;
}
static void dot(u8 *b, int x, int y, u32 c) { u8 *q = b + 54 + ((SIDE - 1 - y) * SIDE + x) * 3; q[0] = (u8)c; q[1] = (u8)(c >> 8); q[2] = (u8)(c >> 16); }

static u8 *smaller(const u8 *p, u32 n, u32 *out)       /* a BMP of SIDE x SIDE */
{
  source s;
  u8 *b = 0;
  if (source_open(&s, p, n)) {
    if ((b = bmp_new()) != 0) for (int y = 0; y < SIDE; y++) for (int x = 0; x < SIDE; x++) dot(b, x, y, source_mean(&s, x, y, SIDE));
    source_close(&s);
    *out = BMP_SIZE;
  }
  LOG("[dim] a cover of %u kB, %dx%d, is %s", n >> 10, s.w, s.h, b ? "made smaller" : "left out: it cannot be read");
  return b;
}

static int narrow(char *to, int cap, const wchar_t *path)      /* the call takes bytes; our folders have plain names */
{
  int i = 0;
  for (; path[i] && i < cap - 1; i++) { if (path[i] > 126) { to[0] = 0; return 0; } to[i] = (char)path[i]; }
  to[i] = 0;
  return !path[i];
}

static void take_art(const u8 *p, u32 n)               /* p 0: the song has none */
{
  static u32 made[SONG_ART * SONG_ART], count;
  source s;
  int ok = p && source_open(&s, p, n);
  if (ok) {
    for (int y = 0; y < SONG_ART; y++) for (int x = 0; x < SONG_ART; x++) made[y * SONG_ART + x] = source_mean(&s, x, y, SONG_ART);
    LOG("[dim] a cover of %u kB, %dx%d, for the map", n >> 10, s.w, s.h);
    source_close(&s);
  }
  lock_in(&lk);
  if (ok) { memcpy(art, made, sizeof art); art_number = ++count; } else art_number = 0;
  lock_out(&lk);
}
u32 dim_art(u32 *to, u32 have)
{
  lock_in(&lk);
  u32 now = art_number;
  if (to && now && now != have) memcpy(to, art, sizeof art);
  lock_out(&lk);
  return now;
}

static void take_cover(int none)                       /* none: the car's own line cannot be reached, so no file is needed */
{
  static int turn;
  wchar_t w[320];
  DWORD put = 0;
  lock_in(&lk);
  u8 *b = fresh;
  u32 n = fresh_n;
  fresh = 0; news = 0;
  cover[0] = 0;
  lock_out(&lk);
  take_art(g_set.map_song && g_set.map == MAP_LIVE ? b : 0, n);
  if (!b) return;
  if (none) { ihu_free(b); return; }
  int known = n >= 8 && ((b[0] == 0x89 && b[1] == 'P') || (b[0] == 0xFF && b[1] == 0xD8) || (b[0] == 'B' && b[1] == 'M'));
  if (!known || n > PICTURE_MOST) { u8 *s = smaller(b, n, &n); ihu_free(b); b = s; if (!b) return; }
  turn ^= 1;                                           /* another name each time: the display may keep a picture by its name */
  wsprintfW(w, L"%scover%d.img", g_data, turn);
  HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (h != INVALID_HANDLE_VALUE) { WriteFile(h, b, n, &put, 0); CloseHandle(h); }
  if (put == n) { lock_in(&lk); narrow(cover, sizeof cover, w); lock_out(&lk); } else LOGE("[dim] the cover cannot be written, error %u", GetLastError());
  ihu_free(b);
}

/* ---- the map ---- */
#define MAP_EVERY 2500                                 /* ms: the car sends each picture on by itself, one after the other */
static char map_file[300];
static void take_map(void)
{
  static u8 b[MAP_BYTES];
  static int turn, disk;
  wchar_t w[320];
  DWORD put = 0;
  if (!map_take(b)) return;
  turn ^= 1;
  for (;;) {                                           /* \\Temp is memory: the disk is not to be written every few seconds */
    if (disk) wsprintfW(w, L"%smap%d.img", g_data, turn); else wsprintfW(w, L"\\Temp\\aaplus-map%d.img", turn);
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, b, sizeof b, &put, 0); CloseHandle(h); }
    if (put == sizeof b || disk) break;
    LOG("[dim] the map cannot be written to \\Temp, error %u: it goes to the app's own folder", GetLastError());
    disk = 1; put = 0;
  }
  if (put == sizeof b) narrow(map_file, sizeof map_file, w); else { map_file[0] = 0; LOGE("[dim] the map cannot be written, error %u", GetLastError()); }
}

/* ---- the lanes, below the sign of the turn. The car shows the picture as 100 x 100 points ---- */
#define SIGN 124                                       /* the sign's side then: the middle of it, as if it were WHOLE wide. The signs have wide margins */
#define WHOLE 182
#define ROW 64                                         /* the height of the arrows */
static u32 mix(u32 a, u32 b, u32 part, u32 of)         /* part/of of b */
{
  u32 c = 0;
  for (int i = 0; i < 24; i += 8) c |= ((a >> i & 255) * (of - part) + (b >> i & 255) * part) / of << i;
  return c;
}

static void lanes_draw(u8 *b, const char *t, u32 ground)
{
  u32 faint = mix(ground, 0xFFFFFF, 2, 5);
  int count = 1;
  for (const char *c = t; *c; c++) count += *c == ' ';
  int cell = SIDE / count, wide = cell < ROW ? cell : ROW, high = wide * 2 < ROW ? wide * 2 : ROW, left = (SIDE - count * wide) / 2, top = SIDE - 4 - ROW + (ROW - high) / 2;
  for (; *t; left += wide) {
    for (int y = 0; y < high; y++) for (int x = 0; x < wide; x++) {
      u32 take, other;
      lane_point(t, x, y, wide, high, &take, &other);
      if (take || other) dot(b, left + x, top + y, mix(mix(ground, faint, other, 16 - take ? 16 - take : 1), 0xFFFFFF, take, 16));
    }
    while (*t && *t != ' ') t++;
    if (*t) t++;
  }
}

static const char *lanes_picture(int sign, const wchar_t *file, const char *t, int bearing)     /* the path of sign and lanes together, "" if it does not work. sign 0: the lanes alone, on the ground of this file. A roundabout sign is drawn here with its exit at `bearing` (round_bearing), not taken from the file */
{
  static char path[300], drawn[64];
  static int drawn_sign, drawn_bearing, turn;
  wchar_t w[320];
  DWORD put = 0, n = 0;
  source s;
  if (sign == drawn_sign && bearing == drawn_bearing && str_eq(t, drawn)) return path;
  drawn_sign = sign; drawn_bearing = bearing; fmt(drawn, sizeof drawn, "%s", t); path[0] = 0;
  int roundy = sign == AA_SIGN_ROUND_LEFT || sign == AA_SIGN_ROUND_RIGHT;
  static u8 ring[SIGN * SIGN];
  if (roundy) round_icon(ring, SIGN, sign == AA_SIGN_ROUND_LEFT, bearing);
  u8 *p = (u8 *)ihu_read_file(file, &n), *b = 0;
  if (p && source_open(&s, p, n)) {
    if ((b = bmp_new()) != 0) {
      u32 ground = source_mean(&s, 0, 0, WHOLE);
      for (int y = 0; y < SIDE; y++) for (int x = 0; x < SIDE; x++) {
        int sx = x - (SIDE - SIGN) / 2, in = sx >= 0 && sx < SIGN && y < SIGN;
        u32 c = ground;
        if (sign && in) c = roundy ? mix(ground, 0xFFFFFF, ring[y * SIGN + sx], 255) : source_mean(&s, sx + (WHOLE - SIGN) / 2, y + (WHOLE - SIGN) / 2, WHOLE);
        dot(b, x, y, c);
      }
      lanes_draw(b, t, ground);
    }
    source_close(&s);
  }
  if (p) ihu_free(p);
  if (b) {
    turn = (turn + 1) % 4;                             /* the car reads the file after the call, and another change may be drawn before it is told of this one */
    wsprintfW(w, L"%slanes%d.bmp", g_data, turn);
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, b, BMP_SIZE, &put, 0); CloseHandle(h); }
    if (put == BMP_SIZE) narrow(path, sizeof path, w);
    ihu_free(b);
  }
  LOG("[dim] lanes %s: %s", t, path[0] ? "drawn" : "cannot be drawn");
  return path;
}

/* ---- what is to be seen ---- */
typedef struct { char line[4][170], picture[300]; int far; } view;      /* far: the first line says how far it is */

static const char *const words[AA_SIGNS] = { "", "Straight on", "Left", "Right", "Slight left", "Slight right", "Sharp left", "Sharp right", "U-turn left", "U-turn right",
  "Keep left", "Keep right", "Merge", "Roundabout", "Roundabout", "Ferry", "Arriving" };

static int wanted(view *v, const ui_state *u)          /* 1: the turn, 2: the song, 3: the map, 0: nothing */
{
  wchar_t w[320];
  memset(v, 0, sizeof *v);
  if (!g_set.display || u->stage != AA_RUNNING) return 0;
  int map = g_set.map && map_file[0];
  if (g_set.display == 2 && u->guiding) {
    int sign = u->sign > 0 && u->sign < AA_SIGNS ? u->sign : 0;      /* 0: the phone does not say which, and a wrong arrow is worse than none */
    const char *word = tr(words[sign]);
    char exit[60] = "";
    if (u->exit > 0) { memcpy(exit, ", ", 2); fmt(exit + 2, sizeof exit - 2, tr("exit %d"), u->exit); }
    fmt(v->line[0], sizeof v->line[0], "%s%s%s%s", word, word[0] ? exit : "", word[0] && u->distance[0] ? ", " : "", u->distance);
    v->far = u->distance[0] != 0;
    fmt(v->line[1], sizeof v->line[1], "%s", u->turn);
    fmt(v->line[2], sizeof v->line[2], "%s", u->artist);
    fmt(v->line[3], sizeof v->line[3], "%s", u->title);
    int roundy = sign == AA_SIGN_ROUND_LEFT || sign == AA_SIGN_ROUND_RIGHT;
    int bearing = roundy ? round_bearing(sign == AA_SIGN_ROUND_LEFT, u->exit_angle) : -1;      /* a roundabout is drawn with its exit at the real angle */
    wsprintfW(w, L"%sturn%d.png", g_app, sign ? sign : AA_SIGN_STRAIGHT);
    if (map && g_set.map == 2) memcpy(v->picture, map_file, sizeof map_file);      /* the words tell the turn, the picture is the map's */
    else if (roundy && g_set.turn_pictures && turn_file[0]) memcpy(v->picture, turn_file, sizeof turn_file);      /* the navigation app's own picture of the roundabout: it knows the exit */
    else if (u->lanes[0] || roundy) fmt(v->picture, sizeof v->picture, "%s", lanes_picture(sign, w, u->lanes, bearing));
    if (!v->picture[0] && sign) narrow(v->picture, sizeof v->picture, w);
    return 1;
  }
  if (!map && !u->title[0] && !u->artist[0]) return 0;
  fmt(v->line[0], sizeof v->line[0], "Android Auto+");    /* in the order of the car's own Android Auto */
  fmt(v->line[1], sizeof v->line[1], "%s", u->artist);
  fmt(v->line[2], sizeof v->line[2], "%s", u->album);
  fmt(v->line[3], sizeof v->line[3], "%s", u->title);
  memcpy(v->picture, map ? map_file : cover, sizeof cover);
  return map ? 3 : 2;
}

static int same(const view *a, const view *b)
{
  for (int i = 0; i < 4; i++) if (!str_eq(a->line[i], b->line[i])) return 0;
  return str_eq(a->picture, b->picture);
}

/* The 0 at the end counts: the car copies just so many bytes and then reads on to a 0. Without it "400 ft" was seen as "400 ftp" in a car. */
static text text_of(const char *s) { text t = { s, 0 }; while (s[t.n]) t.n++; if (t.n) t.n++; return t; }

static int (*tell)(const void *, const text *, const text *, const text *, const text *, const text *);
static void *reach(void)                               /* only when there is something to show: with the switch off, nothing here is touched */
{
  void *(*instance)(void) = qvi("?GetInstance@QVICIFBuiltInDIM@@SAPAV1@XZ");
  void (*begin)(void *) = qvi("?Initialize@QVICIFBuiltInDIM@@QAAXXZ");
  tell = qvi("?RequestSetNowPlayingInfo@QVICIFBuiltInDIM@@QBA_NUQVICIF_Common_String@@0000@Z");
  void *dim = instance && begin && tell ? instance() : 0;
  LOG("[dim] %s", dim ? "the first time: the driver display is opened" : "the driver display cannot be reached on this unit");
  log_flush();                                         /* if it ends the app, the log says where */
  if (dim) begin(dim);
  return dim;
}

static DWORD dim_thread(void *unused)
{
  static view now, shown;
  static ui_state u;
  static char told[300];                               /* the picture the log was told about last */
  void *dim = 0;
  int none = 0;                                        /* the car's own line cannot be reached: covers for the live map only */
  int kind = 0, before = -1, good = -1, ours = 0, once_more = 0, was_still = 0;
  u32 at = 0, wait = 0, sent = 0, map_at = 0, map_seen = 0;
  (void)unused;
  for (;; Sleep(200)) {
    if (news) take_cover(none);
    if (none) continue;
    if (turn_news) take_turn_picture();
    session_ui(&u);
    if (map_shown()) map_seen = GetTickCount();
    if (!g_set.map || u.stage != AA_RUNNING || (map_file[0] && GetTickCount() - map_seen > 3000)) { map_file[0] = 0; map_at = 0; }      /* a stream that begins anew has none for a moment */
    else if (map_shown() && (g_set.map == 2 || !(g_set.display == 2 && u.guiding)) && (!map_at || GetTickCount() - map_at >= (sound_ours ? MAP_EVERY : 4 * MAP_EVERY))) { map_at = GetTickCount() | 1; take_map(); }
    kind = wanted(&now, &u);
    int o = sound_ours;
    if (o != ours) { ours = o; if (o) again = 1; LOG("[dim] the sound is %s: the car shows %s", o ? "ours" : "another's", o ? "what we give" : "that one"); }
    if (again) { again = 0; if (kind) memset(&shown, 1, 1); }      /* the car may have shown another's meanwhile */
    u32 since = GetTickCount() - at;
    if (since < wait) continue;
    if (same(&now, &shown)) {                          /* The car drops an update while it is busy with the last one, and says nothing: so the last one goes twice. */
      if (!once_more || since < 3000) continue;
      once_more = 0;
    } else {
      once_more = 1;
      /* only the distance is new: not so often, as the car sends the picture to the display again each time */
      if (kind == 1 && before == 1 && good == 1 && since < 2000 && shown.far && str_eq(now.picture, shown.picture) && str_eq(now.line[1], shown.line[1]) && str_eq(now.line[3], shown.line[3])) continue;
    }
    if (!dim && !(dim = reach())) { lock_in(&lk); cover[0] = 0; lock_out(&lk); none = 1; continue; }
    text t[5];
    for (int i = 0; i < 4; i++) t[i] = text_of(now.line[i]);
    t[4] = text_of(now.picture);
    int ok = tell(dim, &t[0], &t[1], &t[2], &t[3], &t[4]) & 0xFF;
    at = GetTickCount(); wait = ok ? 700 : 5000;
    if (ok) memcpy(&shown, &now, sizeof now);
    sent++;
    int still = map_file[0] && str_eq(now.picture, map_file);        /* a new one every few seconds: not each is told */
    if (kind != before || ok != good || still != was_still || (!still && !str_eq(now.picture, told)) || (still && sent % 100 == 0)) LOG("[dim] %u: %s, sign %d, %s picture: %s", sent, kind == 1 ? "the next turn" : kind == 3 ? "the map" : kind ? "the song" : "nothing", kind == 1 ? u.sign : 0, still ? "the map as its" : now.picture[0] ? "with a" : "no", ok ? "taken" : "refused");
    before = kind; good = ok; was_still = still;
    memcpy(told, now.picture, sizeof told);
  }
  return 0;
}
void dim_start(void) { lock_init(&lk); thread_start("driver display", dim_thread, 0, 0, 252); }

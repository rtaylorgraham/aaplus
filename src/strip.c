/* strip.c - see strip.h. The letters are pictures made beforehand (letters.h), so nothing of the unit is asked for them. The Japanese
 * ones of the street and the song are in a file of their own, letters-ja.bin next to the program (tools/make-letters-ja.py), read at the
 * first letter that letters.h lacks. A line with writing that neither has is drawn by the unit, see words.h. */
#include "strip.h"
#include "cluster.h"
#include "letters.h"
#include "lanes.h"
#include "signs.h"
#include "round.h"
#include "words.h"

enum { BACK = 0x1A2444, INK = 0xFFFFFF, SOFT = 0xB8C0D0, DARK = 0x06080E, PAPER = 0xF1F3F6, PRINT = 0x14181E, FAINT = 0x4A515C, EDGE = 18, ROUND = 16 };
static u32 turn_dot[STRIP_H][STRIP_W], song_dot[SONG_H][STRIP_W];      /* colour, and in the top byte how much of it covers the map */
static u32 (*dot)[STRIP_W] = turn_dot;                 /* the one that is written on */
static int high = STRIP_H, there, plays, turn_waits, song_waits;      /* waits: the unit has yet to draw a line of it */
typedef struct { const letter *l; int n, high; const u8 *shade; int size, stands; } font;      /* the last two as in tools/make-letters.py */
static const font far_font = { large, LARGE_N, LARGE_H, large_shade, 36, 32 }, road_font = { small, SMALL_N, SMALL_H, small_shade, 25, 24 }, tune_font = { tune, TUNE_N, TUNE_H, tune_shade, 22, 21 };
static font ja;                                        /* those of letters-ja.bin, for the street and the song; none until read, or if it is not there */

static u32 mix(u32 a, u32 b, u32 k)                    /* k of 256 of b */
{
  u32 rb = ((a & 0xFF00FF) * (256 - k) + (b & 0xFF00FF) * k) >> 8 & 0xFF00FF, g = ((a & 0xFF00) * (256 - k) + (b & 0xFF00) * k) >> 8 & 0xFF00;
  return rb | g;
}

static u32 next_code(const char **t)                   /* UTF-8. What is broken becomes a question mark */
{
  const u8 *p = (const u8 *)*t;
  u32 c = *p++;
  int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
  if (more < 0) c = '?';
  else if (more) { c &= 0x3Fu >> more; while (more-- > 0) { if ((*p & 0xC0) != 0x80) { c = '?'; break; } c = c << 6 | (*p++ & 0x3F); } }
  *t = (const char *)p;
  return c;
}
static const letter *in(const font *f, u32 c)
{
  int a = 0, b = f->n;                                 /* they are in order */
  while (a < b) { int m = (a + b) / 2; if (f->l[m].code < c) a = m + 1; else b = m; }
  return a < f->n && f->l[a].code == c ? f->l + a : 0;
}
static void read_ja(void)                              /* once. "AAL1", height, count, the letters as in letters.h, the shades */
{
  static int tried;
  wchar_t w[320];
  DWORD n = 0;
  if (tried) return;
  tried = 1;
  wsprintfW(w, L"%sletters-ja.bin", g_app);
  u8 *p = (u8 *)ihu_read_file(w, &n);
  if (!p) { LOG("[strip] no Japanese letters: letters-ja.bin cannot be read"); return; }
  u32 count = n >= 8 ? (u32)(p[6] | p[7] << 8) : 0, high = n >= 8 ? (u32)(p[4] | p[5] << 8) : 0, room = 0;
  int good = n >= 8 && p[0] == 'A' && p[1] == 'A' && p[2] == 'L' && p[3] == '1' && high == SMALL_H && count && n - 8 >= count * 8;
  const letter *l = (const letter *)(p + 8);
  if (good) room = n - 8 - count * 8;
  for (u32 i = 0; good && i < count; i++)              /* in order, and every picture inside the file */
    good = (!i || l[i].code > l[i - 1].code) && l[i].at <= room && (((u32)l[i].step + 2) * high + 1) / 2 <= room - l[i].at;
  if (!good) { LOGE("[strip] letters-ja.bin is not as it should be (%u bytes), the Japanese letters stay question marks", (unsigned)n); ihu_free(p); return; }
  ja.l = l; ja.n = (int)count; ja.high = (int)high; ja.shade = p + 8 + count * 8;
  LOG("[strip] %u Japanese letters", count);
}
static const letter *find(const font *f, u32 c, const u8 **shade)      /* and where its picture is */
{
  const letter *l = in(f, c);
  *shade = f->shade;
  if (l) return l;
  if (f == &road_font && c >= 0x80) {
    read_ja();
    if ((l = in(&ja, c))) { *shade = ja.shade; return l; }
  }
  return c == '?' ? f->l : find(f, '?', shade);
}
static int length(const font *f, const char *t) { const u8 *s; int w = 0; while (*t) w += find(f, next_code(&t), &s)->step; return w; }

static void lay(int x, int y, u32 k, u32 ink)          /* k of 256 of the ink on this point */
{
  if (!k || x < 0 || x >= STRIP_W || y < 0 || y >= high) return;
  u32 old = dot[y][x], a = old >> 24;
  a += (255 - a) * k >> 8;
  dot[y][x] = a << 24 | mix(old & 0xFFFFFF, ink, k);
}
static void blot(const u8 *shade, int w, int h, int x, int y, u32 ink)     /* a picture in shades, laid on */
{
  int row = 0;
  for (int r = 0; r < h; r++, row += w) for (int c = 0; c < w; c++) {
    u32 s = shade[(row + c) >> 1] >> ((row + c) & 1) * 4 & 15;
    lay(x + c, y + r, s * 17 + (s >> 3), ink);
  }
}
static void print(const font *f, const char *t, int x, int y, int end, u32 ink)     /* what does not fit ends in three dots */
{
  const u8 *dots_shade, *shade;
  const letter *dots = find(f, 0x2026, &dots_shade);
  int cut = x + length(f, t) > end;
  if (cut) end -= dots->step;
  while (*t) {
    const letter *l = find(f, next_code(&t), &shade);
    if (cut && x + l->step > end) { l = dots; shade = dots_shade; t = ""; }
    blot(shade + l->at, l->step + 2, f->high, x - 1, y, ink);
    x += l->step;
  }
}

static int ours(const font *f, const char *t) { const u8 *s; while (*t) { u32 c = next_code(&t); if (c >= 0xA0 && find(f, c, &s)->code != c) return 0; } return 1; }      /* with the Japanese ones, if they are there */
static int room_for(const font *f, const char *t)      /* for writing of the unit's that is not drawn yet, rather too much: a sign of Chinese is as wide as it is high */
{
  int w = 0;
  while (*t) { const u8 *s; u32 c = next_code(&t); const letter *l = find(f, c, &s); w += l->code != c && c >= 0x1100 ? f->size : l->step; }
  return w;
}
static int write_line(int line, const font *f, const char *t, int x, int y, int end, u32 ink, int keep)     /* 1: the unit has yet to draw it. Until then the line is empty, but for the same text at another width; keep: or what stood there */
{
  static int by_unit;                                  /* a bit for each line: what stands there was drawn by the unit */
  int state = ours(f, t) ? WORDS_NEVER : words_ask(line, t, f->size, f->stands, end - x);
  const char *of;
  const u8 *from = words_shade(line, &of);
  int stood = by_unit >> line & 1;
  by_unit &= ~(1 << line);
  if (state == WORDS_NEVER) { print(f, t, x, y, end, ink); return 0; }
  if (state == WORDS_SOON && !str_eq(of, t) && !(keep && stood)) return 1;
  by_unit |= 1 << line;
  for (int r = 0; r < WORDS_H; r++, from += WORDS_W) for (int c = 0; c < end - x && c < WORDS_W; c++) lay(x + c, y + r, from[c] + (from[c] >> 7), ink);
  return state == WORDS_SOON;
}

/* the lanes, right-aligned between `from` and `end`; where they begin */
static int lanes_set(const char *t, int from, int end)
{
  enum { HIGH = 36, WIDE = 34, LEAST = 16 };
  int count = *t != 0;
  for (const char *c = t; *c; c++) count += *c == ' ';
  if (!count) return end;
  int wide = (end - from) / count;
  if (wide < LEAST) return end;                        /* no room to know one from the other */
  if (wide > WIDE) wide = WIDE;
  int left = end - count * wide, high = wide * 2 < HIGH ? wide * 2 : HIGH;
  for (int at = left; *t; at += wide) {
    for (int y = 0; y < high; y++) for (int x = 0; x < wide; x++) {
      u32 take, other;
      lane_point(t, x, y, wide, high, &take, &other);
      lay(at + x, 8 + (HIGH - high) / 2 + y, take * 16 + other * 6, INK);
    }
    while (*t && *t != ' ') t++;
    if (*t) t++;
  }
  return left;
}

int strip_set(int sign, const u8 *picture, int angle, const char *distance, const char *road, const char *lanes, int clear)
{
  static int was = -1, was_clear, was_angle;
  static const u8 *was_picture;
  static char d[80], r[170], l[64];
  int roundy = sign == AA_SIGN_ROUND_LEFT || sign == AA_SIGN_ROUND_RIGHT;
  if (sign < 0 || sign >= AA_SIGNS) sign = 0;
  if (clear < 0 || clear > 100) clear = 0;
  if (!roundy) angle = 0;                                /* only a roundabout turns on the angle */
  if (!turn_waits && sign == was && clear == was_clear && picture == was_picture && angle == was_angle && str_eq(d, distance) && str_eq(r, road) && str_eq(l, lanes)) return there;
  int same = there && d[0] && sign == was && picture == was_picture && angle == was_angle && str_eq(r, road);  /* the same turn: how far it is may stay until the new distance is drawn, so that it does not blink */
  was = sign; was_clear = clear; was_picture = picture; was_angle = angle;
  fmt(l, sizeof l, "%s", lanes);
  fmt(d, sizeof d, "%s", distance); fmt(r, sizeof r, "%s", road);
  there = sign || d[0] || r[0] || l[0];
  turn_waits = 0;
  if (!there) return 0;
  dot = turn_dot; high = STRIP_H;
  for (int j = 0; j < STRIP_H; j++) for (int i = 0; i < STRIP_W; i++) {
    int cx = i < ROUND ? ROUND - i : i >= STRIP_W - ROUND ? i - (STRIP_W - ROUND - 1) : 0, cy = j < ROUND ? ROUND - j : j >= STRIP_H - ROUND ? j - (STRIP_H - ROUND - 1) : 0;
    dot[j][i] = (cx && cy && cx * cx + cy * cy > ROUND * ROUND ? 0 : (u32)((100 - clear) * 255 / 100) << 24) | BACK;
  }
  int x = EDGE, end = STRIP_W - EDGE;
  if (roundy) {                                         /* drawn here, with the exit at its real angle, so every exit differs and the ring turns the right way */
    static u8 ring[SIGN_SIDE * SIGN_SIDE];
    static int drawn, of_cw, of_way;                   /* it takes about as long as decoding a picture of the map, and the distance changes all the time */
    int cw = sign == AA_SIGN_ROUND_LEFT, to = round_bearing(cw, angle);
    if (!drawn || cw != of_cw || to != of_way) { round_icon(ring, SIGN_SIDE, cw, to); drawn = 1; of_cw = cw; of_way = to; }
    for (int j = 0; j < SIGN_SIDE; j++) for (int i = 0; i < SIGN_SIDE; i++) lay(x + i, (STRIP_H - SIGN_SIDE) / 2 + j, ring[j * SIGN_SIDE + i] + (ring[j * SIGN_SIDE + i] >> 7), INK);
  }
  else if (sign && picture) for (int j = 0; j < CAR_SIGN; j++) for (int i = 0; i < CAR_SIGN; i++) lay(x + i, (STRIP_H - CAR_SIGN) / 2 + j, picture[j * CAR_SIGN + i] + (picture[j * CAR_SIGN + i] >> 7), INK);
  else if (sign) blot(sign_shade + (sign - 1) * SIGN_SIDE * SIGN_SIDE / 2, SIGN_SIDE, SIGN_SIDE, x, (STRIP_H - SIGN_SIDE) / 2, INK);
  if (sign) x += SIGN_SIDE + 16;
  int upto = lanes_set(l, x + (d[0] ? room_for(&far_font, d) + 14 : 0), end), upper = d[0] || upto < end;      /* beside how far it is; both or one of them make the upper line */
  if (d[0]) turn_waits |= write_line(0, &far_font, d, x, r[0] || upto < end ? 6 : (STRIP_H - LARGE_H) / 2, upto < end ? upto - 6 : end, INK, same);
  if (r[0]) turn_waits |= write_line(1, &road_font, r, x, upper ? 46 : (STRIP_H - SMALL_H) / 2, end, INK, 0);
  return 1;
}

static u32 look;                                       /* counts how often what strip_solid speaks of has changed */
static int light, alone;
void strip_light(int on) { if (light != on) song_waits = 1; light = on; }      /* written anew in the other colours */

/* ---- the ground of the song alone: plain, or its cover over all of it, out of focus and dark enough for white letters ----
 * The cover is made GW x GH points small once for each song, and drawn out again row by row as it is laid down: a second picture of 640x480 is not needed. */
enum { GW = 40, GH = 30, REACH = 3, BRIGHT = 84 };    /* REACH: of the blur, three times over; BRIGHT: no point is lighter than this, of 255 */
static u16 ground[GH][GW][3];                          /* red, green, blue, in 256ths */
static int cover, ground_there;                        /* wanted; made, from the cover that is shown now */
static u32 ground_look;
static int on_cover(void) { return cover && alone && plays && ground_there; }
static int by_day(void) { return light && !on_cover(); }
void strip_ground(int on) { if (cover != on) song_waits = 1; if (!on) ground_there = 0; cover = on; }
static void blur(int down)                             /* the mean of REACH points to each side; past the edge the last one counts again */
{
  int n = down ? GH : GW, lines = down ? GW : GH;
  for (int l = 0; l < lines; l++) for (int c = 0; c < 3; c++) {
    u32 v[GW];
    for (int i = 0; i < n; i++) v[i] = down ? ground[i][l][c] : ground[l][i][c];
    for (int i = 0; i < n; i++) {
      u32 sum = 0;
      for (int d = -REACH; d <= REACH; d++) { int k = i + d; sum += v[k < 0 ? 0 : k >= n ? n - 1 : k]; }
      sum /= 2 * REACH + 1;
      if (down) ground[i][l][c] = (u16)sum; else ground[l][i][c] = (u16)sum;
    }
  }
}
static void make_ground(const u32 *art)                /* the middle of the cover, 100x75 of its points, over 640x480 */
{
  enum { TALL = SONG_ART * 3 / 4, ABOVE = (SONG_ART - TALL) / 2 };
  for (int y = 0; y < GH; y++) for (int x = 0; x < GW; x++) {
    int x0 = x * SONG_ART / GW, x1 = (x + 1) * SONG_ART / GW, y0 = ABOVE + y * TALL / GH, y1 = ABOVE + (y + 1) * TALL / GH;
    u32 r = 0, g = 0, b = 0, n = 0;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++, n++) { u32 p = art[j * SONG_ART + i]; r += p >> 16 & 255; g += p >> 8 & 255; b += p & 255; }
    ground[y][x][0] = (u16)(r * 255 / n); ground[y][x][1] = (u16)(g * 255 / n); ground[y][x][2] = (u16)(b * 255 / n);
  }
  for (int i = 0; i < 3; i++) { blur(0); blur(1); }
  for (int y = 0; y < GH; y++) for (int x = 0; x < GW; x++) {
    u16 *p = ground[y][x];
    u32 is = (p[0] * 77u + p[1] * 150u + p[2] * 29u) >> 16, k = is * 140 / 256 > BRIGHT ? BRIGHT * 256 / is : 140;
    for (int c = 0; c < 3; c++) p[c] = (u16)(p[c] * k >> 8);
  }
}
static void ground_row(int y, u32 *line, int from, int to)      /* row y of the 480, columns from to to-1 of the 640 */
{
  static const u8 grain[4][4] = { { 0, 128, 32, 160 }, { 192, 64, 224, 96 }, { 48, 176, 16, 144 }, { 240, 112, 208, 80 } };      /* so that no steps are seen in the dark colours */
  enum { ACROSS = ((GW - 1) << 16) / 639, DOWN = ((GH - 1) << 16) / 479 };
  u32 row[GW][3], at = (u32)y * DOWN, k = at >> 8 & 255; int j = (int)(at >> 16), below = j + 1 < GH ? j + 1 : j;
  for (int x = 0; x < GW; x++) for (int c = 0; c < 3; c++) row[x][c] = (ground[j][x][c] * (256 - k) + ground[below][x][c] * k) >> 8;
  for (int x = from; x < to; x++) {
    u32 a = (u32)x * ACROSS, m = a >> 8 & 255, d = grain[y & 3][x & 3]; int i = (int)(a >> 16);
    const u32 *p = row[i], *q = row[i + 1 < GW ? i + 1 : i];
    line[x] = 0xFF000000u | ((p[0] * (256 - m) + q[0] * m) / 256 + d) >> 8 << 16 | ((p[1] * (256 - m) + q[1] * m) / 256 + d) >> 8 << 8 | ((p[2] * (256 - m) + q[2] * m) / 256 + d) >> 8;
  }
}
static void lay_ground(u32 (*to)[STRIP_W], int rows, int y)      /* under what is written on it; y: of its first row on the 480 */
{
  if (on_cover()) for (int j = 0; j < rows; j++) ground_row(y + j, to[j] - STRIP_X, STRIP_X, STRIP_X + STRIP_W);
  else for (int j = 0; j < rows; j++) for (int i = 0; i < STRIP_W; i++) to[j][i] = 0xFF000000u | (by_day() ? PAPER : DARK);
}

static u32 low_point(const u32 *art, int x, int y)     /* the cover below the map: the mean of what one of its points covers */
{
  int x0 = x * SONG_ART / LOW_ART, x1 = (x + 1) * SONG_ART / LOW_ART, y0 = y * SONG_ART / LOW_ART, y1 = (y + 1) * SONG_ART / LOW_ART;
  u32 r = 0, g = 0, b = 0, n = 0;
  for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++, n++) { u32 p = art[j * SONG_ART + i]; r += p >> 16 & 255; g += p >> 8 & 255; b += p & 255; }
  return r / n << 16 | g / n << 8 | b / n;
}

int strip_song(const char *title, const char *artist, const u32 *art, u32 number)
{
  static char t[170], a[170];
  static u32 was;
  if (!art) number = 0;
  if (!song_waits && number == was && str_eq(t, title) && str_eq(a, artist)) return plays;
  if (number ? number != was : cover != 2) ground_there = 0;
  if (cover && number && !ground_there) { make_ground(art); ground_there = 1; }
  was = number; look++; ground_look++;
  fmt(t, sizeof t, "%s", title); fmt(a, sizeof a, "%s", artist);
  plays = t[0] || a[0];
  song_waits = 0;
  if (!plays) return 0;
  const font *f = alone ? &road_font : &tune_font;
  int side = alone ? SONG_ART : LOW_ART, next = alone ? 38 : LOW_LINE;
  dot = song_dot; high = alone ? SONG_H : LOW_H;
  lay_ground(dot, high, alone ? ALONE_Y : SONG_Y);
  int x = 0, y = (high - f->high - (t[0] && a[0] ? next : 0) + (alone ? 0 : 2)) / 2;      /* + 2: in the low band the capitals stand in the middle, a letter has more room above it than below */
  if (number) {
    for (int j = 0; j < side; j++) for (int i = 0; i < side; i++) dot[(high - side) / 2 + j][i] = 0xFF000000u | (alone ? art[j * SONG_ART + i] & 0xFFFFFF : low_point(art, i, j));
    x = side + 14;
  }
  if (t[0]) { song_waits |= write_line(2, f, t, x, y, STRIP_W - 2, by_day() ? PRINT : INK, 0); y += next; }
  if (a[0]) song_waits |= write_line(3, f, a, x, y, STRIP_W - 2, by_day() ? FAINT : SOFT, 0);
  return 1;
}

/* ---- how far the song is ---- */
static u32 time_dot[TIME_H][STRIP_W], time_look;
static int timed;
static void time_text(char *t, int cap, int s) { if (s < 3600) fmt(t, cap, "%d:%02d", s / 60, s % 60); else fmt(t, cap, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60); }
void strip_time(int at, int lasts)
{
  static int was_at = -1, was_lasts, was_light;
  static u32 was_ground;
  char t[16];
  if (lasts && at > lasts) at = lasts;
  if (at == was_at && lasts == was_lasts && light == was_light && ground_look == was_ground) return;
  was_at = at; was_lasts = lasts; was_light = light; was_ground = ground_look; time_look++;
  timed = at > 0 || lasts > 0;
  u32 ink = by_day() ? PRINT : INK, soft = by_day() ? FAINT : SOFT;
  int full = lasts ? at * STRIP_W / lasts : 0;
  lay_ground(time_dot, TIME_H, TIME_Y);
  if (lasts) for (int j = 4; j < 10; j++) for (int i = 0; i < STRIP_W; i++) time_dot[j][i] = 0xFF000000u | (i < full ? ink : mix(time_dot[j][i] & 0xFFFFFF, soft, 80));
  dot = time_dot; high = TIME_H;
  time_text(t, sizeof t, at); print(&road_font, t, 2, 15, STRIP_W, soft);
  if (lasts) { time_text(t, sizeof t, lasts); print(&road_font, t, STRIP_W - 2 - length(&road_font, t), 15, STRIP_W, soft); }
}
int strip_song_waits(void) { return song_waits; }
int strip_timed(int y) { return alone && y >= TIME_Y && y < TIME_Y + TIME_H; }
u32 strip_time_look(void) { return time_look; }

void strip_alone(int on) { if (alone != on) { look++; song_waits = 1; } alone = on; }
int strip_solid(int y) { return alone || (plays && y >= SONG_Y); }
u32 strip_look(void) { return look + 1; }                /* never 0 */

void strip_row(int y, u32 *line, int from, int to)
{
  int at = alone ? ALONE_Y : SONG_Y, below = strip_solid(y);      /* there the map ends */
  if (below && on_cover()) ground_row(y, line, from, to);
  else if (below) for (int x = from; x < to; x++) line[x] = 0xFF000000u | (by_day() ? PAPER : DARK);
  if (plays && timed && strip_timed(y)) { for (int i = 0, x = STRIP_X; i < STRIP_W; i++, x++) if (x >= from && x < to) line[x] = time_dot[y - TIME_Y][i]; return; }
  if (below ? !plays || y < at || y >= at + (alone ? SONG_H : LOW_H) : !there || y < STRIP_Y || y >= STRIP_Y + STRIP_H) return;
  const u32 *s = below ? song_dot[y - at] : turn_dot[y - STRIP_Y];
  for (int i = 0, x = STRIP_X; i < STRIP_W; i++, x++) {
    u32 a = s[i] >> 24;
    if (a && x >= from && x < to) line[x] = 0xFF000000u | mix(line[x] & 0xFFFFFF, s[i] & 0xFFFFFF, a + (a >> 7));
  }
}

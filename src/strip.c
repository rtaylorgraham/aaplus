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
    int cw = sign == AA_SIGN_ROUND_LEFT;
    round_icon(ring, SIGN_SIDE, cw, round_bearing(cw, angle));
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
static int light;
void strip_light(int on) { if (light != on) song_waits = 1; light = on; }      /* written anew in the other colours */

int strip_song(const char *title, const char *artist, const u32 *art, u32 number)
{
  static char t[170], a[170];
  static u32 was;
  if (!art) number = 0;
  if (!song_waits && number == was && str_eq(t, title) && str_eq(a, artist)) return plays;
  was = number; look++;
  fmt(t, sizeof t, "%s", title); fmt(a, sizeof a, "%s", artist);
  plays = t[0] || a[0];
  song_waits = 0;
  if (!plays) return 0;
  dot = song_dot; high = SONG_H;
  for (int j = 0; j < SONG_H; j++) for (int i = 0; i < STRIP_W; i++) dot[j][i] = 0xFF000000u | (light ? PAPER : DARK);
  int x = 0, y = (SONG_H - TUNE_H - (t[0] && a[0] ? SONG_LINE : 0) + 2) / 2;      /* + 2: the capitals stand in the middle, a letter has more room above it than below */
  if (number) {
    for (int j = 0; j < SONG_ART; j++) for (int i = 0; i < SONG_ART; i++) dot[(SONG_H - SONG_ART) / 2 + j][i] = 0xFF000000u | (art[j * SONG_ART + i] & 0xFFFFFF);
    x = SONG_ART + 14;
  }
  if (t[0]) { song_waits |= write_line(2, &tune_font, t, x, y, STRIP_W - 2, light ? PRINT : INK, 0); y += SONG_LINE; }
  if (a[0]) song_waits |= write_line(3, &tune_font, a, x, y, STRIP_W - 2, light ? FAINT : SOFT, 0);
  return 1;
}

static int alone;
void strip_alone(int on) { if (alone != on) look++; alone = on; }
int strip_solid(int y) { return alone || (plays && y >= SONG_Y); }
u32 strip_look(void) { return look + 1; }                /* never 0 */

void strip_row(int y, u32 *line, int from, int to)
{
  int at = alone ? ALONE_Y : SONG_Y, below = strip_solid(y);      /* there the map ends */
  if (below) for (int x = from; x < to; x++) line[x] = 0xFF000000u | (light ? PAPER : DARK);
  if (below ? !plays || y < at || y >= at + SONG_H : !there || y < STRIP_Y || y >= STRIP_Y + STRIP_H) return;
  const u32 *s = below ? song_dot[y - at] : turn_dot[y - STRIP_Y];
  for (int i = 0, x = STRIP_X; i < STRIP_W; i++, x++) {
    u32 a = s[i] >> 24;
    if (a && x >= from && x < to) line[x] = 0xFF000000u | mix(line[x] & 0xFFFFFF, s[i] & 0xFFFFFF, a + (a >> 7));
  }
}

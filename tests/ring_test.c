/* src/ring.c with this PC's own threads: pictures come out in order, whole, never one that is being written, and the pacer keeps its steps */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
typedef uint8_t u8; typedef uint32_t u32;
typedef CRITICAL_SECTION lock;
#define lock_init(l) InitializeCriticalSection(l)
#define lock_in(l) EnterCriticalSection(l)
#define lock_out(l) LeaveCriticalSection(l)
#define LOGE(...) printf(__VA_ARGS__)
typedef struct { const u8 *y, *u, *v; int y_row, uv_row, w, h; } cluster_picture;
typedef struct { cluster_picture pic; u32 stream, number, at, ts; int passed; } ring_picture;
static int refuse; static long blocks;
static void *ihu_alloc(size_t n) { if (refuse) return 0; blocks++; return malloc(n); }
static void ihu_free(void *p) { if (p) blocks--; free(p); }
#define copy_fast memcpy
#define LOG(...) (printf(__VA_ARGS__), printf("\n"))
static u32 the_time;                                   /* 0: the PC's own clock */
static u32 ticks(void) { return the_time ? the_time : GetTickCount(); }
#define GetTickCount ticks
typedef struct { u32 at, period; } beat;
static double grid_T, grid_at; static int grid_known;  /* the display's refreshes, in us of the made-up time; known: as src/beat.c would say it */
static double grid_off;                                /* and by how much that is wrong */
static int beat_at(u32 now, beat *b)
{
  if (!grid_known) return 0;
  double k = floor(((double)the_time * 1000 - grid_at) / grid_T + .5), at = grid_at + k * grid_T + grid_off;
  b->at = (u32)(int64_t)at; b->period = (u32)(grid_T * 65536); (void)now;
  return 1;
}
#include "ring_under_test.c"

static int failed;
static void check(const char *what, int ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); failed += !ok; }

enum { PW = 800, PH = 480, ROW = 864, UVROW = 432 };
static u8 plane[ROW * PH * 2];
static cluster_picture made(int n)                     /* the decoder's: rows longer than the picture, and the margin is poison */
{
  memset(plane, 0xEE, sizeof plane);
  for (int r = 0; r < PH; r++) memset(plane + r * ROW, n & 127, PW);
  u8 *u = plane + ROW * PH, *v = u + UVROW * PH / 2;
  for (int r = 0; r < PH / 2; r++) { memset(u + r * UVROW, (n + 1) & 127, PW / 2); memset(v + r * UVROW, (n + 2) & 127, PW / 2); }
  return (cluster_picture){ plane, u, v, ROW, UVROW, PW, PH };
}
static int whole(const ring_picture *r)
{
  const cluster_picture *p = &r->pic; int n = (int)r->number;
  if (p->w != PW || p->h != PH) return 0;
  for (int y = 0; y < PH; y += 7) for (int x = 0; x < PW; x += 13) if (p->y[y * p->y_row + x] != (n & 127) || p->u[y / 2 * p->uv_row + x / 2] != ((n + 1) & 127) || p->v[y / 2 * p->uv_row + x / 2] != ((n + 2) & 127)) return 0;
  return p->y[PH * p->y_row - 1] == (n & 127) && p->v[PH / 2 * p->uv_row - 1] == ((n + 2) & 127);
}
static int put(int n, u32 stream) { cluster_picture p = made(n); return ring_put(&p, stream, (u32)n, GetTickCount(), (u32)n * 33); }

static volatile LONG over, wrong, got, order;
static DWORD WINAPI painter(void *a)
{
  u32 last = 0;
  (void)a;
  while (!over) {
    const ring_picture *r = ring_take(9);
    if (!r) { SwitchToThread(); continue; }
    if (r->number <= last && last) order++;
    last = r->number;
    if (!whole(r)) wrong++;
    if (got % 5 == 0) Sleep(1);
    if (!whole(r)) wrong++;                            /* still: nobody writes into it while it is painted */
    got++;
    ring_done();
  }
  return 0;
}

/* ---- the clock, in a made-up time: 30 pictures a second, each comes `late` ms after its stamp, painting takes 15 ms or more ---- */
static u32 rs = 7;
static u32 rnd(u32 n) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs % n; }
enum { PLAIN, NO_STAMPS, PAUSE, BURST, STALL, AHEAD, BACK, JUMPY };
typedef struct { double err; int shown, longest, wrong, first; int stay[5]; double lead, even; } result;     /* stay: so many refreshes each was seen, 0 to 4 and more; lead: the least from the change to its refresh, in ms; even: the share that stayed two */
static result drive(int kind, u32 start, int jitter)
{
  static u32 stamp[1300], comes[1300], shows[1300], which[1300]; enum { ALL = 1200 };
  result o = { 0, 0, 0, 0, 0, { 0 }, 99, 0 }; u32 stream = 100 + rnd(1000000), free_at = 0, stamps0 = 777000; int n = 0, given = 0, last = -1;
  rs = 7;
  for (int i = 0; i < ALL; i++) {
    u32 t = (u32)i * 100 / 3; if (kind == PAUSE && i >= 600) t += 5000;
    stamp[i] = t;
  }
  for (int i = 0; i < ALL; i++) {
    comes[i] = stamp[i] + 20 + rnd((u32)jitter) + (jitter > 1 && rnd(25) == 0 ? 120 : 0);      /* now and then a long decoding */
    if (kind == BURST && i >= 600 && i < 615) comes[i] = stamp[615] + 20;
    if (i && (int)(comes[i] - comes[i - 1]) < 0) comes[i] = comes[i - 1];
  }
  ring_drop(); pace_reset();
  for (u32 t = 1; t < 48000 && n < ALL; t++) {
    the_time = start + t;
    while (given < ALL && comes[given] <= t) {
      static u8 b[64 * 64 * 2]; cluster_picture p = { b, b, b, 64, 64, 64, 64 };
      u32 ts = stamps0 + stamp[given]; if (kind == NO_STAMPS) ts = 0; if (given >= 600) { if (kind == AHEAD) ts += 7000; if (kind == BACK) ts -= 7000; } if (kind == JUMPY && given / 40 % 2) ts += 1500;
      ring_put(&p, stream, (u32)given + 1, the_time, ts); given++;
    }
    if (t < free_at || (kind == STALL && t >= 20000 && t < 20400)) continue;
    const ring_picture *r = ring_take(stream); if (!r) continue;
    int i = (int)r->number - 1; if (i <= last) o.wrong++; last = i;
    u32 took = 12 + rnd(12); the_time = start + t + took;
    u32 w = pace_wait(the_time); if ((int)w > o.longest) o.longest = (int)w;
    the_time += w; pace_shown(the_time); ring_done();
    shows[n] = the_time - start; which[n] = stamp[i]; if (!n) o.first = (int)w; n++;
    free_at = the_time - start + 1;
  }
  double sum = 0; int k = 0;
  for (int i = 1; i < n; i++) { double e = (double)(int)(shows[i] - shows[i - 1]) - (double)(int)(which[i] - which[i - 1]); if (e < 1000 && e > -1000) { sum += e * e; k++; } }
  o.err = sqrt(sum / k); o.shown = n; the_time = 0;
  if (grid_T) {
    int all = 0; double was = 0;
    for (int i = 60; i < n; i++) {                     /* the first refresh after each change */
      double t = ((double)start + shows[i]) * 1000 + 500, seen = ceil((t - grid_at) / grid_T), lead = (grid_at + seen * grid_T - t) / 1000;
      if (lead < o.lead) o.lead = lead;
      if (i > 60) { int d = (int)(seen - was); o.stay[d > 4 ? 4 : d]++; all++; }
      was = seen;
    }
    o.even = (double)o.stay[2] / all;
  }
  return o;
}
static void clock_tests(void)
{
  result a = drive(PLAIN, 100000, 60), b = drive(NO_STAMPS, 100000, 60);
  printf("      steps off the phone's by %.1f ms with the clock, %.1f without; %d and %d shown\n", a.err, b.err, a.shown, b.shown);
  check("with time stamps the steps are nearer to the phone's own, by a third at least", a.err * 3 < b.err * 2 && a.shown > 1100 && !a.wrong);
  check("the first is shown at once", a.first == 0);
  check("stamps that stand still: paced as before, no more is lost than before", b.shown > 1000 && !b.wrong && b.longest <= 40);
  a = drive(PLAIN, 100000, 1); check("all comes evenly: nothing is held for long, and all are shown", a.longest < 40 && a.shown == 1200); printf("      %.1f ms, longest wait %d\n", a.err, a.longest);
  result w = drive(PLAIN, (u32)-15000, 60), v = drive(PLAIN, 100000, 60); check("the unit's clock begins anew at 49 days: no difference", w.err == v.err && w.shown == v.shown);
  static const char *const name[] = { "the phone pauses 5 s", "none for 500 ms, then all at once", "no processor for 400 ms", "the phone's clock jumps 7 s ahead", "and 7 s back", "a clock that jumps to and fro: without it from then on" };
  for (int k = PAUSE; k <= JUMPY; k++) { a = drive(k, 100000, 60); printf("      %.1f ms, %d shown, longest wait %d\n", a.err, a.shown, a.longest); check(name[k - PAUSE], !a.wrong && a.longest <= 170 && a.shown > 1050); }
}

/* no picture is seen for one refresh only to make up for a late one, and painting that is done in time is not taken for slow */
static void closer_tests(void)
{
  result on; int one = 0, shown = 0, wrong = 0, longest = 0; u32 n[3]; double err = 0;
  static const int kinds[] = { PLAIN, PLAIN, PLAIN, STALL, BURST };
  grid_T = 16687; grid_known = 1; pace_rules(n);
  for (int j = 0; j < 10; j++) {
    grid_at = 100000e3 + j * 1700; on = drive(kinds[j % 5], 100000, j < 5 ? 60 : 90);
    one += on.stay[1] + on.stay[0]; shown += on.shown; wrong += on.wrong; err += on.err; if (on.longest > longest) longest = on.longest;
  }
  pace_rules(n);
  printf("      seen for one refresh: %d; shown %d of 12000; %.1f ms off the phone's steps; the rules %u %u %u\n", one, shown, err / 10, n[0], n[1], n[2]);
  check("three pictures of a hundred at most are seen for one refresh", one * 100 <= shown * 3);
  check("nearly all are shown, in order, and none is held for long", shown * 100 >= 12000 * 95 && !wrong && longest <= 170);
  check("each rule is counted", n[0] && n[1]);
  grid_known = 0;
  for (int k = PLAIN; k <= JUMPY; k++) { on = drive(k, 100000, 60); check("and whatever the phone's clock does", !on.wrong && on.longest <= 170 && on.shown > (k == NO_STAMPS ? 1000 : 1030)); }
  ring_drop(); pace_reset(); clock_reset(5); the_time = 300000; T.on = 1; T.begun = the_time - 60; pace_painted(the_time - 45); clock_due(the_time, the_time);
  check("what a painting took ends when it was painted, not when the one before it was shown", T.est == 20 * 8 + 15 - 20); the_time = 0;
  grid_T = 0;
}

static void hold_tests(void)                           /* the display takes a picture each 16.687 ms, and it is known when */
{
  result was[3], is; int more = 1, bound = 1; double least = 1, before = 0;
  grid_T = 16687; grid_at = 100000e3 + 3000;
  double with = 0, worst = 1, lead = 99;
  for (int j = 0; j < 8; j++) {
    grid_at = 100000e3 + j * 2100; grid_known = 0; was[0] = drive(PLAIN, 100000, 20); was[1] = drive(PLAIN, 100000, 1); grid_known = 1; is = drive(PLAIN, 100000, 20); was[2] = drive(PLAIN, 100000, 1);
    if (was[2].even < least) least = was[2].even;
    if (was[1].even < worst) worst = was[1].even;
    before += was[0].even / 8; with += is.even / 8; more &= is.shown >= was[0].shown - 5; if (was[2].lead < lead) lead = was[2].lead; bound &= is.longest <= was[0].longest + 18 && !is.wrong;
  }
  printf("      seen for two refreshes: %.1f %% without, %.1f %% with, when some come late; when none does, at the worst phase %.1f %% and %.1f %%\n", before * 100, with * 100, worst * 100, least * 100);
  check("known refreshes: nearly every picture is seen for two of them, whatever the phase", least > .98 && least > worst);
  printf("      %.1f ms before it at the least\n", lead);   check("and is there before its refresh, the late ones too", lead > 1.4); check("with late ones among them it is better, too", with > before); check("as many are shown", more); check("none waits longer than a refresh more", bound);
  grid_off = 3000; is = drive(PLAIN, 100000, 20); grid_off = -3000; was[1] = drive(PLAIN, 100000, 20); grid_off = 0;
  printf("      3 ms wrong either way: %.0f %% and %.0f %%\n", is.even * 100, was[1].even * 100); check("three milliseconds wrong do no harm", is.even > .95 && was[1].even > .95);
  { u32 c[10]; ring_grid(c); grid_known = 1; drive(PLAIN, 100000, 60); ring_grid(c); printf("      steps not as long as the phone's: %u of %u, unheld %u\n", c[8], c[7], c[9]);
    check("the log can tell what holding is worth", c[7] > 1000 && c[8] * 5 < c[9] * 2 && c[9] < c[7]); }
  grid_known = 1; is = drive(PLAIN, (u32)-15000, 60); grid_at = 100000e3; check("the clock begins anew at 49 days", is.shown > 1100 && !is.wrong);

  /* pictures that are late: as if it were not known */
  ring_drop(); pace_reset(); clock_reset(5);
  T.on = 1; T.has_lo = 1; T.lo = 1000; T.off = 1040; T.begun = 0; the_time = 200000; grid_at = 0;
  T.late = 7; T.last = the_time - 40; u32 late = clock_due(the_time - 1030, the_time);
  check("three late ones of twelve: shown when it would have been", late == the_time + 10);
  T.off = 1040; T.late = 3 << 12; T.last = the_time - 40; late = clock_due(the_time - 1030, the_time);
  check("longer ago: held to the refresh again", late != the_time + 10 && late <= the_time + 27);
  u32 s[10]; ring_grid(s); pace_shown(the_time); the_time += 33; pace_shown(the_time); the_time += 51; pace_shown(the_time); ring_grid(s);
  check("how long each was seen is counted", s[0] == 3 && s[2 + 2] + s[2 + 1] == 1 && s[2 + 3] + s[2 + 4] == 1);
  grid_known = 0; grid_T = 0;
}

/* the delay: no more than CAP, and time to spare does not take it below LEAST, so that it need not grow just as the car turns */
static void delay_tests(void)
{
  ring_drop(); pace_reset(); clock_reset(5); T.on = 1; T.has_lo = 1; T.lo = 1000; T.off = 1000 + 200; the_time = 200000; T.last = the_time - 33;
  clock_due(the_time - 1010, the_time); check("never more than 160 ms above the quickest", ring_delay() == 160);
  for (int i = 0; i < 4000; i++) { the_time += 33; clock_due(the_time - 1010, the_time); }
  check("with time to spare it shrinks, but not below 140", ring_delay() == 140); if (ring_delay() != 140) printf("      %d ms\n", ring_delay());
  T.off = 1000 + 40; clock_due(the_time - 1010, the_time); check("a shorter one is not made longer for that, without a late picture", ring_delay() == 40);
  the_time = 0;
}

int main(void)
{
  setvbuf(stdout, 0, _IONBF, 0);
  refuse = 1; check("no memory: it is said, and nothing is kept", !ring_open(PW, PH) && !blocks); refuse = 0;
  check("memory for six", ring_open(PW, PH) && blocks == 6);
  check("nothing there yet", !ring_take(1));
  put(1, 1); put(2, 1);
  const ring_picture *r = ring_take(1); check("the next one, not the newest", r && r->number == 1 && !r->passed && whole(r));
  put(3, 1); put(4, 1); check("the one that is painted stays as it is", whole(r) && r->number == 1); ring_done();
  r = ring_take(1); check("three wait: it is behind, so the newest", r && r->number == 4 && r->passed == 2 && whole(r)); ring_done(); check("and nothing older after it", !ring_take(1));
  for (int i = 5; i < 12; i++) put(i, 1);
  r = ring_take(1); check("seven at once: the newest, and all the others are counted", r && r->number == 11 && r->passed == 6); ring_done();
  r = ring_again(1); check("nothing comes: the last one once more, whole, and it does not wait", r && r->number == 11 && whole(r) && pace_wait(GetTickCount()) == 0 && !ring_again(2)); ring_done();
  put(12, 1); check("not while another waits", !ring_again(1)); r = ring_take(1); ring_done(); r = ring_again(1); for (int i = 13; i < 25; i++) put(i, 1); check("it is not written on while it is painted", r && r->number == 12 && whole(r)); ring_done(); ring_drop();
  for (int i = 0; i < 12; i++) { put(1, 1); ring_drop(); } check("something else lies in its place: no", !ring_again(1));
  put(12, 1); put(1, 2); r = ring_take(2); check("another stream: what is left of the old one is not shown", r && r->stream == 2 && r->number == 1 && !r->passed); ring_done();
  put(2, 2); ring_drop(); check("dropped: nothing waits", !ring_take(2));
  { cluster_picture p = made(3); p.w = 1280; p.h = 720; p.y_row = 1280; p.uv_row = 640; check("larger than there is room for: refused, not written", !ring_put(&p, 2, 3, 0, 0)); }
  { cluster_picture p = made(3); p.y_row = 700; check("rows that cannot be: refused", !ring_put(&p, 2, 3, 0, 0)); }
  HANDLE t = CreateThread(0, 0, painter, 0, 0, 0);
  for (int i = 1; i <= 6000; i++) { put(i, 9); if (i % 3 == 0) SwitchToThread(); if (i % 50 == 0) Sleep(1); }
  Sleep(50); over = 1; WaitForSingleObject(t, 5000);
  printf("      %ld of 6000 were painted\n", got);
  check("6000 from one thread to the other: each whole, in order", !wrong && !order && got > 100);
  ring_close(); check("all memory is given back", !blocks);

  check("room again", ring_open(PW, PH)); clock_tests(); hold_tests(); closer_tests(); delay_tests(); ring_close();

  /* the pacer: 33, 33, 34 */
  u32 at = 1000, due = 0, late = 0;
  pace_reset();
  check("the first picture does not wait", pace_wait(at) == 0); pace_shown(at);
  for (int i = 0; i < 3000; i++) { u32 w = pace_wait(at + 5); if (w > 34) late++; at += 5 + w + (i % 4 == 0); pace_shown(at); }      /* a sleep that is a millisecond too long now and then */
  due = 1000 + 100000; check("3000 pictures take 100 s, a late sleep does not add up", at >= due - 40 && at <= due + 40 && !late); printf("      %u ms\n", at - 1000);
  u32 was = at; at += 90; check("a late picture is shown at once", pace_wait(at) == 0); pace_shown(at); u32 w = pace_wait(at + 1); check("and the next one keeps its distance from it: nothing is made up for in a rush", w >= 31 && w <= 33); (void)was;
  at = 0xFFFFFFF0u; pace_reset(); pace_shown(at); w = pace_wait(at + 20); check("the clock begins anew at 49 days", (w == 13 || w == 14));
  return failed != 0;
}

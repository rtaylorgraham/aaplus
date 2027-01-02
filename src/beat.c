/* beat.c - when does the driver display of an IHU 3.0 take its next picture? Nobody says so. But the navigation goes on flipping its own two buffers under our
 * map, and the driver says which one is shown: plane.c looks closely now and then and brings each change here, as a stretch of time in which it happened. The
 * changes lie on the display's refreshes, 59.93 a second in a car.
 *
 * Here they become a grid: how long a refresh takes, and when one was. Looks 5 s apart fit 59.93 a second as well as 60.13: so all periods are tried, and one
 * is only believed when no other explains the changes nearly as well (the pauses between looks must differ), and when it has said in advance where the next
 * ones lie. The display wanders by a millisecond or two in a minute and sometimes jumps: a grid that is wrong once is no longer used until it has proven
 * itself again, and one without new changes grows old. A wrong grid is worse than none.
 *
 * Times are microseconds of GetTickCount's clock, in 32 bits: they begin anew after 71 minutes, and only differences are used. Only whole numbers. One thread
 * brings the changes; what is known is read by any other without a lock, and without waiting. */
#include "cluster.h"

enum { MOST = 64, WIDE = 4000, OLD = 60000000, OLD_FIRST = 90000000, STALE = 20000000, COAST = 90000000, ENOUGH = 45000000,       /* a change between looks further apart than WIDE says too little */
       SHORTEST = 16200, LONGEST = 17200, SLACK = 700, BINS = 32,
       NEED = 12, SPAN = 8000000, NEED_ON = 5, NEED_AGAIN = 6, RIGHT = 2000, PROVEN = 4, DOUBT = 20, NEAR = 13000, STEPS = 6000 };      /* RIGHT: so far beside its stretch a refresh may lie; PROVEN: so many foretold in a row */
static struct { u32 mid, half; } seen[MOST];           /* the oldest first */
static int n;
static u32 period, at;                                 /* a refresh in 1/65536 us; 0: no idea. at: one of them */
static u32 proven;                                     /* the period that has proven itself, in this run or an earlier one: a crystal's, so only the phase must be found again */
static int doubt, pending, turn;                        /* doubt: judged so often in a row without being known, near a period that had proven itself */
static int on, streak, right, wrong;                   /* streak: foretold rightly in a row; right, wrong: since the last judgement */
static u32 last_change, holds = STALE;                  /* holds: so long the grid may be used without a new change. In a car 74 changes in five minutes lay within 1.5 ms of one grid: found from ENOUGH or more, it is good for longer */
static struct { int ok; u32 at, period, last, of, holds; } told[2];       /* what the others read: the one that told_n points at */
static volatile u32 told_n, display;                   /* display: counts how often it was set up anew */
static u32 mine, spread;                               /* the one that all this was seen of */

static int beside(u32 t)                                 /* from the nearest refresh to t */
{
  u32 T = period >> 16; int d = (int)(t - at), back = d < 0;
  u32 a = (u32)(back ? -d : d), k = a / T;
  int x = (int)(a - (u32)((u64)k * period >> 16));     /* k is rounded with a period a little too short: at most one too many */
  if (x < 0) x += (int)T;
  if (x > (int)T / 2) x -= (int)T;
  if (x > (int)T / 2) x -= (int)T;
  return back ? -x : x;
}
static void tell(void)
{
  int i = (told_n + 1) & 1;
  told[i].ok = on; told[i].at = at; told[i].period = period; told[i].last = last_change; told[i].of = mine; told[i].holds = holds;
  __sync_synchronize();
  told_n++;
  __sync_synchronize();
}
int beat_at(u32 now, beat *b)                          /* any thread. 1: b->at is the refresh nearest to now */
{
  u32 k = told_n; int i = k & 1;
  __sync_synchronize();
  int ok = told[i].ok; u32 a = told[i].at, T = told[i].period, last = told[i].last, of = told[i].of, holds = told[i].holds;
  __sync_synchronize();
  if (told_n != k || !ok || of != display || now - last > holds) return 0;      /* said anew at this very moment: not this time */
  int d = (int)(now - a); if (d < 0 || !T) return 0;
  k = (u32)d / (T >> 16);
  a += (u32)((u64)k * T >> 16);
  if ((int)(now - a) < 0) a -= T >> 16;
  if (now - a > T >> 17) a += T >> 16;
  if (b) { b->at = a; b->period = T; }
  return 1;
}
void beat_forget(void) { __sync_fetch_and_add(&display, 1); }
void beat_reset(void) { mine = display; n = on = streak = right = wrong = 0; period = last_change = 0; holds = STALE; doubt = pending = turn = 0; tell(); }
void beat_change(u32 from, u32 to)                     /* the driver's answer changed between the two */
{
  u32 half = (to - from) / 2, mid = from + half;
  if (mine != display) beat_reset();
  if (to - from > WIDE || (n && (int)(mid - seen[n - 1].mid) < 0)) return;
  if (n == MOST) { n--; memmove(seen, seen + 1, sizeof *seen * (size_t)n); }
  seen[n].mid = mid; seen[n++].half = half;
  if (!period) return;
  int d = beside(mid); if (d < 0) d = -d;
  if (d <= (int)half + RIGHT) { right++; streak++; } else { wrong++; streak = 0; }
}

/* How many of the changes lie on a grid with this many refreshes in a microsecond (in 2^-40), at its best phase: that is in refreshes, 2^32 of them */
static int score(u32 speed, u32 *phase)
{
  signed char step[BINS + 1]; int most = 0, sum = 0, first = 0, len = 0, run = 0;
  memset(step, 0, sizeof step);
  for (int i = 0; i < n; i++) {
    u32 x = (u32)((u64)(seen[n - 1].mid - seen[i].mid) * speed >> 8), w = (u32)((u64)(seen[i].half + SLACK) * speed >> 8);
    u32 a = (x - w) >> 27, b = (x + w) >> 27;
    step[a]++; step[b + 1]--; if (b < a) sum++;
  }
  for (int i = 0; i < BINS; i++) {                     /* the middle of the longest stretch that has the most */
    sum += step[i];
    if (sum > most) { most = sum; run = len = 1; first = i; }
    else if (sum == most) { if (++run > len) { len = run; first = i - run + 1; } }
    else run = 0;
  }
  if (phase) *phase = (u32)((first * 2 + len) << 26);
  return most;
}
static u32 speed_of(u32 us16)                          /* 2^40 / us, of a time in 1/65536 us, without a division of 64 bits: 2^56 / us16 */
{
  u32 q = 0xFFFFFFFFu / (us16 >> 12);                  /* 2^32 / (us * 16) is 2^28 / us, to a part in 16000 */
  long long x = (long long)q << 12;                                /* then two steps after Newton */
  for (int i = 0; i < 2; i++) { long long e = ((long long)1 << 56) - x * us16; x += (e >> 28) * x >> 28; }
  return (u32)x;
}
static u32 fastest, slowest;
const char *beat_judge(u32 now)                        /* after each look: 0: it is known, else why not */
{
  const char *why = 0;
  int gone = 0;
  if (mine != display) beat_reset();
  u32 newest = on && n ? seen[n - 1].mid : now;        /* a grid in use does not forget what it was found from while nothing changes */
  while (gone < n - (on ? NEED : 0) && newest - seen[gone].mid > (proven ? OLD : OLD_FIRST)) gone++;
  if (wrong > right && gone < n - right - wrong) gone = n - right - wrong;      /* it lies elsewhere now: what was before only confuses */
  if (gone) { n -= gone; memmove(seen, seen + gone, sizeof *seen * (size_t)n); }
  int false_now = wrong && wrong >= right; right = wrong = 0;
  int new_ones = n && last_change != seen[n - 1].mid;
  if (n) last_change = seen[n - 1].mid;
  if (!slowest) { slowest = speed_of(LONGEST << 16); fastest = speed_of(SHORTEST << 16); }
  if (false_now) { on = 0; streak = 0; why = "the last changes lay elsewhere"; }
  if (on && (n < NEED_ON || now - last_change > holds)) { on = 0; streak = 0; why = "no changes of late"; }
  u32 span = n ? seen[n - 1].mid - seen[0].mid : 0;
  if (!on && (n < (proven ? NEED_AGAIN : NEED) || (!proven && span < SPAN))) { if (!why) why = "too few changes"; period = 0; tell(); return why; }

  pending |= new_ones;
  if (!pending || (!proven && n > 32 && turn++ & 1)) { tell(); return on ? 0 : why ? why : "not proven yet"; }      /* nothing to add; with many changes and all periods to try, which takes long, only every second time */
  pending = 0;
  if (on) doubt = 0; else if (proven && ++doubt > DOUBT) { proven = doubt = 0; }      /* it was the wrong one after all: all are tried again */
  static u8 of[STEPS + 1];                             /* how many changes each period explains */
  u32 fine = span >> 5 ? (1u << 31) / (span >> 5) : 1u << 20, from = slowest, to = fastest;      /* a sixteenth of a refresh over all of it: 2^36 / span */
  if (proven) {                                        /* near the one that is known: half a refresh over all of it */
    u32 s = speed_of(proven), side = span >> 7 ? 0xFFFFFFFFu / (span >> 7) : NEAR;
    if (side > NEAR) side = NEAR;                      /* two parts in ten thousand: a crystal does not differ by more, and a few changes alone would leave room for much more */
    from = s - side; to = s + side; fine /= 4;
  }
  if (fine > 1u << 20) fine = 1u << 20;
  if ((to - from) / fine >= STEPS) fine = (to - from) / STEPS + 1;
  int best = 0, other = 0, a = 0, b = 0, steps = 0, apart = (int)(0xFFFFFFFFu / (span >> 8 ? span >> 8 : 1) / fine);
  for (u32 s = from; s <= to; s += fine, steps++) {
    int k = of[steps] = (u8)score(s, 0);
    if (k > best) { best = k; a = b = steps; } else if (k == best && steps - b == 1) b = steps;
  }
  u32 is = from + (u32)(a + b) * fine / 2;
  if (!proven) for (int i = 0; i < steps; i++) if ((i > a ? i - a : a - i) > apart && of[i] > other) other = of[i];      /* one that is a whole refresh off over all of the time is another one */
  if (best * 100 < n * (on ? 75 : 85)) why = "the changes lie on no grid";
  else if (!proven && (best - other < 3 || best - other < n / 8)) why = "more than one period fits";
  if (why) { on = 0; period = 0; streak = 0; tell(); return why; }
  u32 phase; score(is, &phase);
  period = speed_of(is);                               /* the same sum both ways: 2^56 / (2^40 / us) is us in 1/65536 */
  at = seen[n - 1].mid - (u32)(((u64)phase * period >> 32) >> 16);
  int off[7], m = 0;                                   /* the last ones say where it is now */
  for (int i = n - 1; i >= 0 && m < 7 && seen[n - 1].mid - seen[i].mid < STALE; i--) {
    int d = beside(seen[i].mid), e = d < 0 ? -d : d, j = m;
    if (e > (int)seen[i].half + RIGHT) continue;
    for (; j && off[j - 1] > d; j--) off[j] = off[j - 1];
    off[j] = d; m++;
  }
  if (m) at += (u32)(m & 1 ? off[m / 2] : (off[m / 2 - 1] + off[m / 2]) / 2);
  spread = 0; m = 0;
  for (int i = 0; i < n; i++) { int d = beside(seen[i].mid); if (d < 0) d = -d; if (d <= (int)seen[i].half + RIGHT) { spread += (u32)d; m++; } }
  if (m) spread /= (u32)m;
  if (!on && streak >= PROVEN) on = 1;
  if (on) proven = period;
  holds = on && span >= ENOUGH ? COAST : STALE;
  tell();
  return on ? 0 : "not proven yet";
}
void beat_says(u32 *p, u32 *changes, u32 *off) { *p = period; *changes = (u32)n; *off = period ? spread : 0; }
void beat_know(u32 p) { if (p >= (u32)SHORTEST << 16 && p <= (u32)LONGEST << 16) proven = p; }      /* from an earlier run, before the first change. Were it wrong, it is given up as any other */
u32 beat_known(void) { return on && holds == COAST ? proven : 0; }      /* worth keeping for the next run */

/* ring.c - the map of an IHU 3.0 between two threads: cluster.c's decodes, and another one paints. The decoder's picture is only valid until the next
 * one is decoded, so each is copied: 0.6 MB of memory that is quick to read and write.
 *
 * Six places: one is painted, five wait at most. The painter takes the next one, not the newest: a map that skips now one picture and now none moves
 * in jerks, however many are shown. The decoder never waits for the painter: with no place free, the oldest that waits is written over.
 *
 * Which one, and when it is shown, is said by the clock below: each at the phone's own time stamp and a delay on top. Without time stamps that make sense
 * it is the pacer: the next one, or the newest when three wait, and never sooner than a thirtieth of a second after the last. See cluster.h. */
#include "cluster.h"

enum { PLACES = 6, BEHIND = 3 };
static struct { ring_picture is; u8 *p; } place[PLACES];
static int waits[PLACES], waiting, painted = -1;       /* places in the order in which they came; the one that is painted */
static int last = -1, again;                           /* the one that was painted last, as long as nothing else is in its place; it is painted once more */
static u32 room, dropped;                              /* dropped: written over since the last one was taken */
static lock lk;
static int locked;

/* ---- the clock ----
 * The phone stamps each picture with the time at which the map looked so. What comes in fits and starts through the cable, the decoder and the painter is
 * shown evenly when each picture is shown at its stamp and the same delay. The delay grows at once by what a picture was late, 8 ms at most, and shrinks by
 * 1 ms after eight that all had time to spare; it is never more than 160 ms above that of the quickest picture of late, and shrinking ends at 140: a delay that
 * grows makes the map run slower than the car, and it would grow just as a turn begins. A shorter one (120) gave more uneven steps with a car's own figures. What would come too late is passed
 * over before it is painted. All of it under lk.
 *
 * The display takes a picture every 16.7 ms, whenever that is, so one shown on time is seen for one refresh, two or three. When beat.c knows the refreshes,
 * each is held until 11 ms before one, for as many of them as the map has moved on: only its own waiting time changes, by a refresh at most. Which of two is
 * the right one would go to and fro when the time lies between them, so the last answer stays until it is wrong by 6 ms. While pictures are late there is
 * no time to give away, and without beat.c's word nothing is held at all: a wrong grid is worse than none. */
enum { CAP = 160, LEAST = 140, UP = 8, EVERY = 8, GUARD = 6, EARLY = 25, WINDOW = 150, CLOSE = 17, ANEW = 1000, SENSELESS = 8, BEGUN_MOST = 5, BEGUN_SPAN = 10000,
       LEAD = 11000, STAYS = 6000, TOO_CLOSE = 2000, HOLD_MOST = 20, LATE_OF = 0xFFF, LATE_MOST = 2 };      /* the first three in us; of the last twelve pictures so many may have been late */
static struct {
  u32 of, stamp; int any, bad, off_for_good;           /* the stream; its last stamp; how many in a row made no sense */
  int on, has_lo, has_was, n; u32 lo, was;   /* lo: the least from stamp to memory in this window, was: in the one before */
  u32 off, last, begun; int est, slack, k;             /* off: from stamp to display; est: what painting takes, in 1/8 ms */
  u32 anew_at; int anew;
  u32 late; int held; u32 goal, goal_ts, shown_ts, done; int has_done;               /* a bit for each picture, 1: late; held: the last one was held to the refresh at goal, in us */
} T;
/* No picture is seen for one refresh only to make up for a late one: that was one in sixteen in a car, and each is a jerk. Three rules, which need
 * each other. The next one keeps its two refreshes after a late one, as long as the phone made them that far apart: WHOLE. On the grid it does so too. And
 * what this delay would add up to is given back by passing one over, before it is painted: when it would come more than BESIDE ms after its time. */
enum { WHOLE = 25, APART = 32, BESIDE = 12 };
static u32 ruled[3];                /* the painter's */
static struct { int any; u32 seen, n, held, stay[5], steps, wrong, wrong_free, free_seen, ts, was_ts, later; } G;      /* ts: the stamp of the one that is painted; later: how much later than its own time it was to be shown, in ms */      /* for the log: the refresh at which the last was seen first, and how many each stayed */
static void clock_reset(u32 stream) { memset(&T, 0, sizeof T); T.of = stream; T.est = 20 * 8; T.slack = 9999; }
static u32 low(void) { return T.has_was && (int)(T.was - T.lo) < 0 ? T.was : T.lo; }
static void clock_came(u32 stream, u32 ts, u32 now)    /* a picture lies in memory */
{
  if (stream != T.of) clock_reset(stream);
  int step = (int)(ts - T.stamp), had = T.any;
  T.stamp = ts; T.any = 1;
  if (had) { if (step < 5 || step > 2000) T.bad++; else T.bad = 0; }      /* more than that: it had nothing to send, once */
  if (T.bad >= SENSELESS && !T.off_for_good) { T.off_for_good = 1; LOG("[ring] the phone's time stamps make no sense: the map is paced without them"); }
  u32 d = now - ts;
  if (!T.has_lo || (int)(d - T.lo) < 0) { T.lo = d; T.has_lo = 1; }
  if (++T.n >= WINDOW) { T.was = T.lo; T.has_was = 1; T.lo = d; T.n = 0; }
}
static int clocked(void) { return T.on && !T.off_for_good; }
static int rounded(int a, int b) { return a >= 0 ? (a + b / 2) / b : -((b / 2 - a) / b); }
static u32 hold(u32 ts, u32 due, u32 now)              /* the same, moved to a refresh if these are known */
{
  beat b; int late = 0;
  for (u32 l = T.late & LATE_OF; l; l &= l - 1) late++;
  if (late > LATE_MOST || due - now > 200 || !beat_at(now * 1000, &b)) { T.held = 0; return due; }
  int P = (int)(b.period >> 16), x = (int)(due * 1000 - b.at), at = (int)(now * 1000 - b.at), k = (x >= 0 ? x / P : -((P - 1 - x) / P)) + 1;      /* k: the first refresh after it, counted from the one near now */
  int moved = (int)(ts - T.goal_ts);
  if (T.held && moved > 0 && moved < 1000) {
    int last = rounded((int)(T.goal - b.at), P), steps = rounded(moved * 1000, P), off;
    if (steps < 1) steps = 1;
    off = x + P / 2 - (last + steps) * P;
    if ((off < 0 ? -off : off) <= P / 2 + STAYS) k = last + steps;
    if (k <= last) k = last + 1;
    if (steps >= 2 && k < last + 2) { k = last + 2; ruled[1]++; }
  }
  while (k * P < at + TOO_CLOSE) k++;
  int wait = k * P - LEAD - at;
  u32 then = wait > 0 ? now + (u32)(wait + 500) / 1000 : now;
  if ((int)(then - due) > HOLD_MOST) { T.held = 0; return due; }
  T.held = 1; T.goal = b.at + (u32)(k * P); T.goal_ts = ts;
  return then;
}
static u32 clock_due(u32 ts, u32 now)                  /* it is painted: when it is to be shown */
{
  u32 took = (T.has_done ? T.done : now) - T.begun;
  T.est += (int)(took < 60 ? took : 60) - T.est / 8;
  int early = (int)(ts + T.off - now);
  if (!T.on || early > ANEW || early < -ANEW) {
    if (T.on) {
      if (now - T.anew_at > BEGUN_SPAN) { T.anew = 0; T.anew_at = now; }
      if (++T.anew >= BEGUN_MOST && !T.off_for_good) { T.off_for_good = 1; LOG("[ring] the phone's clock jumps: the map is paced without it"); }
    }
    T.on = 1; T.off = T.lo = now - ts; T.has_lo = 1; T.has_was = 0; T.n = 0; T.slack = 9999; T.k = 0; T.last = now; T.late = 0; T.held = 0; T.shown_ts = ts; G.any = 0; G.ts = ts; G.later = 0;
    return now;
  }
  T.late = T.late << 1 | (early < 0);
  if (early < 0) { T.off += -early < UP ? (u32)-early : UP; T.slack = 9999; T.k = 0; }
  else {
    if (early < T.slack) T.slack = early;
    if (++T.k >= EVERY) { if (T.slack > GUARD && (int)(T.off - low()) > LEAST) T.off--; T.slack = 9999; T.k = 0; }
  }
  if ((int)(T.off - low()) > CAP) T.off = low() + CAP;
  u32 due = ts + T.off;
  if ((int)(due - now) < 0) due = now;
  int least = CLOSE;
  if ((int)(ts - T.shown_ts) >= WHOLE && (int)(ts - T.shown_ts) < 1000) { least = APART; ruled[0] += (int)(due - T.last) >= CLOSE && (int)(due - T.last) < APART; }
  T.shown_ts = ts;
  if ((int)(due - T.last) < least) { due = T.last + (u32)least; if ((int)(due - now) < 0) due = now; }
  T.last = due;
  u32 then = hold(ts, due, now);
  G.ts = ts; G.later = then - due;
  return then;
}
void pace_rules(u32 to[3]) { memcpy(to, ruled, sizeof ruled); memset(ruled, 0, sizeof ruled); }
void pace_painted(u32 now) { if (!locked) return; lock_in(&lk); T.done = now; T.has_done = 1; lock_out(&lk); }
int ring_delay(void)                                   /* for the log: ms above the quickest picture of late; -1: the clock is not used */
{
  if (!locked) return -1;
  lock_in(&lk); int r = clocked() ? (int)(T.off - low()) : -1; lock_out(&lk);
  return r;
}
void ring_grid(u32 to[10])                             /* for the log, and from then on anew: pictures shown while the refreshes were known, how many were held to one, how many were seen for 0, 1, 2, 3, or more of them; then steps, those not as long as the phone's, and how many these would have been unheld */
{
  memset(to, 0, 10 * 4);
  if (!locked) return;
  lock_in(&lk);
  to[0] = G.n; to[1] = G.held; memcpy(to + 2, G.stay, sizeof G.stay); to[7] = G.steps; to[8] = G.wrong; to[9] = G.wrong_free;
  G.n = G.held = G.steps = G.wrong = G.wrong_free = 0; memset(G.stay, 0, sizeof G.stay);
  lock_out(&lk);
}
static void grid_count(u32 now)                        /* one is on its way to the display */
{
  beat b;
  if (!beat_at(now * 1000, &b)) { G.any = 0; return; }
  int P = (int)(b.period >> 16);
  u32 seen = (int)(now * 1000 - b.at) > 0 ? b.at + (u32)P : b.at;      /* the first refresh after it */
  int free = (int)((now - G.later) * 1000 - b.at); u32 free_seen = b.at + (u32)((free > 0 ? (free + P - 1) / P : -(-free / P)) * P);      /* and after the moment at which it had come without being held, a sleep that was too long included */
  int stay = G.any ? rounded((int)(seen - G.seen), P) : -1, moved = (int)(G.ts - G.was_ts);
  if (stay >= 0 && stay < 60) {
    G.stay[stay < 4 ? stay : 4]++;
    if (moved > 0 && moved < 1000) {                   /* against the phone's own step */
      int want = rounded(moved * 1000, P); if (want < 1) want = 1;
      G.steps++; G.wrong += stay != want; G.wrong_free += rounded((int)(free_seen - G.free_seen), P) != want;
    }
  }
  G.any = 1; G.seen = seen; G.free_seen = free_seen; G.was_ts = G.ts; G.n++; G.held += (u32)T.held;
}

void ring_close(void)                                  /* nobody may be at it any more */
{
  for (int i = 0; i < PLACES; i++) { if (place[i].p) ihu_free(place[i].p); place[i].p = 0; }
  room = dropped = 0; waiting = 0; painted = last = -1;
}

int ring_open(int w, int h)                            /* 1: there is room for pictures of this size */
{
  u32 n = (u32)(w * h + (w + 1) / 2 * ((h + 1) / 2) * 2);
  if (!locked) { lock_init(&lk); locked = 1; }
  if (w < 16 || h < 16 || w > 4096 || h > 4096) return 0;
  if (room >= n) return 1;
  ring_close();
  for (int i = 0; i < PLACES; i++) if (!(place[i].p = ihu_alloc(n))) { ring_close(); return 0; }
  room = n;
  return 1;
}

static void rows(u8 *to, const u8 *from, int row, int w, int h) { for (; h--; to += w, from += row) copy_fast(to, from, (size_t)w); }

int ring_put(const cluster_picture *p, u32 stream, u32 number, u32 at, u32 ts)     /* the decoder's thread. 0: it cannot be kept */
{
  int cw = (p->w + 1) / 2, ch = (p->h + 1) / 2, i = 0;
  if (p->w < 16 || p->h < 16 || p->w > 4096 || p->h > 4096 || p->y_row < p->w || p->uv_row < cw || (u32)(p->w * p->h + cw * ch * 2) > room) return 0;
  lock_in(&lk);
  for (; i < PLACES; i++) {                            /* one that is neither painted nor waits: with five waiting and one painted there is none */
    int taken = i == painted;
    for (int k = 0; k < waiting; k++) taken |= waits[k] == i;
    if (!taken) break;
  }
  if (i == last) last = -1;
  if (i == PLACES) { i = waits[0]; waiting--; dropped++; for (int k = 0; k < waiting; k++) waits[k] = waits[k + 1]; }
  lock_out(&lk);
  u8 *y = place[i].p, *u = y + p->w * p->h, *v = u + cw * ch;      /* nobody else knows of this place now */
  rows(y, p->y, p->y_row, p->w, p->h); rows(u, p->u, p->uv_row, cw, ch); rows(v, p->v, p->uv_row, cw, ch);
  place[i].is = (ring_picture){ { y, u, v, p->w, cw, p->w, p->h }, stream, number, at, ts, 0 };
  lock_in(&lk);
  clock_came(stream, ts, GetTickCount());
  waits[waiting++] = i;
  lock_out(&lk);
  return 1;
}

const ring_picture *ring_take(u32 stream)              /* the painter's thread: the picture to show next, its own until ring_done. 0: there is none */
{
  ring_picture *r = 0;
  if (!locked) return 0;
  lock_in(&lk);
  int k = 0;
  while (k < waiting && place[waits[k]].is.stream != stream) k++;      /* of a stream that is over */
  if (k) { waiting -= k; for (int j = 0; j < waiting; j++) waits[j] = waits[j + k]; dropped = 0; }
  if (waiting) {
    int skip = waiting >= BEHIND ? waiting - 1 : 0;
    u32 now = GetTickCount();
    T.begun = now; T.has_done = 0;
    if (clocked() && T.of == stream) {                 /* the first that can still be there in time, else the newest */
      for (skip = 0; skip < waiting - 1 && (int)(place[waits[skip]].is.ts + T.off - (now + (u32)T.est / 8 - EARLY)) < 0; ) skip++;
      if (T.on) for (; skip < waiting - 1 && (int)(T.last + 33 - (place[waits[skip]].is.ts + T.off)) > BESIDE && (int)(now - T.last) < 200; skip++) ruled[2]++;
    }
    painted = waits[skip];
    r = &place[painted].is; r->passed = skip + (int)dropped; dropped = 0;
    waiting -= skip + 1;
    for (int j = 0; j < waiting; j++) waits[j] = waits[j + skip + 1];
  }
  lock_out(&lk);
  return r;
}
const ring_picture *ring_again(u32 stream)
{
  ring_picture *r = 0;
  if (!locked) return 0;
  lock_in(&lk);
  if (!waiting && last >= 0 && place[last].is.stream == stream) { painted = last; again = 1; r = &place[last].is; }
  lock_out(&lk);
  return r;
}
void ring_done(void) { lock_in(&lk); if (painted >= 0) last = painted; painted = -1; again = 0; lock_out(&lk); }
void ring_drop(void) { if (!locked) return; lock_in(&lk); waiting = 0; dropped = 0; lock_out(&lk); }

/* ---- the pacer: by the painter's thread. The phone makes 30 pictures a second, the display 60 ---- */
static u32 due, thirds;
static int paced;
void pace_reset(void) { paced = 0; if (locked) { lock_in(&lk); T.on = 0; lock_out(&lk); } }
u32 pace_wait(u32 now)                                 /* once for each picture, when it is painted: so many ms are left until it may be shown */
{
  if (locked) {
    lock_in(&lk);
    if (again) { lock_out(&lk); return 0; }            /* at once, and the clock hears nothing of it: its stamp is of long ago */
    int use = painted >= 0 && !T.off_for_good && T.of == place[painted].is.stream;
    u32 wait = use ? clock_due(place[painted].is.ts, now) - now : 0;
    lock_out(&lk);
    if (use) return wait < 200 ? wait : 200;
  }
  int left = paced ? (int)(due - now) : 0; return left > 0 ? left < 40 ? (u32)left : 40 : 0;
}
void pace_shown(u32 now)                               /* a sleep that was a little too long is taken off the next one; after a real delay the steps begin anew */
{
  u32 step = 33 + (++thirds % 3 == 0);
  due = paced && now - due < 8 ? due + step : now + step;
  paced = 1;
  if (locked) { lock_in(&lk); grid_count(now); lock_out(&lk); }
}

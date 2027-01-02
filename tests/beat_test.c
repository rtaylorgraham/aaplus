/* src/beat.c in a made-up car: a display with a period and a phase, a navigation that flips now and then, and looks that are sometimes held up */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int64_t s64;
typedef struct { u32 at, period; } beat;
#include "beat_under_test.c"

static int failed;
static void check(const char *what, int ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); failed += !ok; }
static u32 rs = 1;
static double rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs / 4294967296.0; }

typedef struct { double period, flips, pause_least, pause_most, wander, jump_at, jump, noise, quiet_from; int random; double start; } world;
typedef struct { double first, share, worst, over3; int lost_after_jump, back_after_jump, asked; } result;
static double ph;                                      /* of the display, in us: changes with the wander */
static double nearest(double t, double T) { double x = fmod(t - ph, T); if (x < 0) x += T; return x < T / 2 ? x : x - T; }
static int quick;                                        /* looks as plane.c times them: often until it is known */
static double quiet_to;                                  /* s: no changes from quiet_from to here */
static u32 believed;                                     /* a period taken for proven from the start */
static result drive(world w, double seconds, u32 seed)
{
  result r = { -1, 0, 0, 0, -1, -1, 0 };
  double t = 0, end = seconds * 1e6, T = w.period; int ok_n = 0, jumped = 0; double known_at = -1;
  rs = seed * 2654435761u | 1; ph = rnd() * T;
  beat_reset(); proven = believed;
  while (t < end) {
    double burst = t, stop = t + 200e3, before = -1;   /* 200 ms of looks, 2 ms apart, one in fifty held up */
    double flip = t + rnd() * 1e6 / w.flips; int due = 0, saw = 0; double seen = 0;
    if (!jumped && w.jump_at && t >= w.jump_at * 1e6) { ph += w.jump; jumped = 1; }
    double blank = t - nearest(t, T); if (blank < t) blank += T;
    while (t < stop) {
      double look = t, answered = t + (rnd() < .02 ? 300 + rnd() * 20e3 : 300); int change = 0;
      while (flip < answered && (!w.quiet_from || t < w.quiet_from * 1e6 || (quiet_to && t > quiet_to * 1e6))) {      /* the bit changes at the first refresh after the flip, or whenever it likes */
        double at = w.random ? flip : blank + ceil((flip - blank) / T) * T + rnd() * w.noise;
        if (at > answered) break;
        due = 1; seen = at; flip = (flip > at ? flip : at) + 20e3 - log(rnd() + 1e-9) * 1e6 / w.flips;
      }
      if (due && seen <= answered) { change = 1; due = 0; }
      if (change && before >= 0) saw = 1, beat_change((u32)(s64)(w.start + before), (u32)(s64)(w.start + answered));
      before = look; t = answered + 1700 + rnd() * 100;
    }
    const char *why = beat_judge((u32)(s64)(w.start + t));
    double next = burst + (w.pause_least + rnd() * (w.pause_most - w.pause_least)) * 1e6;
    if (why) known_at = -1; else if (known_at < 0) known_at = t;
    if (quick) next = burst + 1e6 * (why ? saw ? .3 + rnd() * .3 : .9 + rnd() * .3 : t - known_at < 40e6 ? 1.5 + rnd() : 4 + rnd() * 3);
    if (jumped && r.lost_after_jump < 0 && !beat_at((u32)(s64)(w.start + t), 0)) r.lost_after_jump = (int)((t - w.jump_at * 1e6) / 1e6);
    if (r.lost_after_jump >= 0 && r.back_after_jump < 0 && beat_at((u32)(s64)(w.start + t), 0)) r.back_after_jump = (int)((t - w.jump_at * 1e6) / 1e6);
    for (; t < next; t += quick ? 20e3 : 100e3) {                     /* the painter asks */
      beat b; r.asked++;
      ph += (rnd() - .5) * w.wander * sqrt(quick ? .02 : .1) * 3.46;
      if (!beat_at((u32)(s64)(w.start + t), &b)) continue;
      ok_n++; if (r.first < 0) r.first = t / 1e6;
      double e = fabs(nearest((double)(s64)(t + (int)(b.at - (u32)(s64)(w.start + t))) - w.noise / 2, T));
      if (jumped && t < w.jump_at * 1e6 + 12e6) continue;
      if (e > r.worst) r.worst = e;
      r.over3 += e > 3000;
    }
  }
  r.share = (double)ok_n / r.asked;
  return r;
}

int main(void)
{
  setvbuf(stdout, 0, _IONBF, 0);
  static const world car = { 16687, 10, 2.8, 4.8, 400, 0, 0, 500, 0, 0, 5e6 };      /* wander: us in the square root of a second */
  world w = car; result r; int bad = 0, n = 0; double worst = 0, first = 0, share = 0, over = 0;
  for (u32 s = 1; s <= 40; s++) { r = drive(w, 300, s); if (r.first < 0) bad++; else { n++; if (r.first > first) first = r.first; if (r.worst > worst) worst = r.worst; share += r.share; over += r.over3 / r.asked; } }
  printf("      as in the car, 40 drives: found in all but %d, after %.0f s at most; there for %.0f %% of the time; off by %.1f ms at most, by over 3 ms for %.2f %%\n", bad, first, share / n * 100, worst / 1000, over / n * 100);
  check("a display as the car's is found within two minutes, each time", !bad && first < 120);
  check("then it is known for most of the time", share / n > .7);
  check("and where it is said to be: hardly ever more than 3 ms off", over / n < .01 && worst < 6000);
  { beat x; int knew = beat_at(5000000u + 299000000u, &x); beat_forget(); check("the display is set up anew: not known from that moment on", knew && !beat_at(5000000u + 299000000u, &x)); }
  beat b; beat_reset(); check("begun anew: not known", !beat_at(0, &b));
  beat_judge(1000); check("nothing seen: not known", !beat_at(1000, &b));

  int found = 0; w = car; w.random = 1; for (u32 s = 1; s <= 200; s++) found += drive(w, 300, s).share > 0;
  printf("      changes at any time: believed in %d of 200 drives of 5 minutes\n", found); check("changes that lie on no grid are never taken for one", !found);
  found = 0; w = car; w.flips = .5; for (u32 s = 1; s <= 40; s++) found += drive(w, 300, s).share > 0;
  check("one change in ten looks: too few, not known", !found);
  found = 0; w = car; w.period = 18200; for (u32 s = 1; s <= 40; s++) found += drive(w, 300, s).share > 0;
  check("55 Hz is none of ours: not known", !found);
  n = bad = 0; w = car; w.pause_least = 5.018; w.pause_most = 5.022;
  for (u32 s = 1; s <= 40; s++) { r = drive(w, 300, s); n += r.share > 0; bad += r.over3 > 0; }
  printf("      looks exactly as far apart each time: believed in %d of 40, wrong in %d\n", n, bad); check("a pause that is always the same lets several periods fit: that is noticed", !bad);
  int late = 0, never = 0; w = car; w.jump_at = 150; w.jump = 7000;
  for (u32 s = 1; s <= 40; s++) { r = drive(w, 400, s); if (r.lost_after_jump < 0 || r.lost_after_jump > 12) late++; if (r.back_after_jump < 0) never++; if (r.worst > 6000) bad++; }
  printf("      the display begins anew elsewhere: noticed late in %d of 40, not found again in %d, wrong later on in %d\n", late, never, bad); check("a jump of the phase is noticed with the next looks, and the new one is found", late <= 2 && !never && !bad);
  w = car; w.quiet_from = 200; r = drive(w, 199, 3); u32 end = (u32)(car.start + 199e6); int had = beat_at(end, 0);
  check("no change for a while: good for a minute, then not", had && beat_at(end + 60000000, 0) && !beat_at(end + 98000000, 0));
  w = car; r = drive(w, 300, 5); w.start = 4294967296.0 - 150e6; result v = drive(w, 300, 5); check("the clock begins anew after 71 minutes: no difference", fabs(r.share - v.share) < .02 && fabs(r.worst - v.worst) < 200 && r.share > 0);
  w = car; w.period = 16667; r = drive(w, 300, 6); check("60.00 Hz as well", r.share > .6 && r.worst < 6000);
  never = bad = 0; believed = (u32)(1e6 / 60.125 * 65536);
  for (u32 s = 1; s <= 20; s++) { r = drive(car, 900, s); if (r.share < .3) never++; }
  believed = 0; printf("      a wrong period taken for proven: the right one not found in %d of 20\n", never); check("a wrong period does not stay for ever", !never);
  quick = 1;
  static const struct { const char *what; double period; int most, seeded; } how[] = { { "nothing known", 0, 20, 0 }, { "the right period known", 16687, 6, 1 }, { "a wrong one known", 1e6 / 60.125, 60, 1 } };
  for (int h = 0; h < 3; h++) {
    w = car; w.wander = 50; believed = (u32)(how[h].period * 65536); double most = 0, sum = 0, all = 0, far = 0, off = 0; bad = 0;
    for (u32 s = 1; s <= 200; s++) { r = drive(w, 90, s); if (r.first < 0) { bad++; continue; } sum += r.first; if (r.first > most) most = r.first; all += r.share; if (r.worst > far) far = r.worst; off += r.over3 / r.asked / 200; }
    printf("      quick looks, %s: %d of 200 not found, after %.1f s on average, %.1f at most; there for %.0f %%, off by %.1f ms at most, by over 3 ms for %.2f %%\n", how[h].what, bad, sum / 200, most, all / 2, far / 1000, off * 100);
    check("found soon, and right", !bad && most <= how[h].most && (h == 2 ? off < .01 : far < 3000));
  }
  believed = (u32)(16687. * 65536); w = car; w.random = 1; n = 0;
  for (u32 s = 1; s <= 200; s++) n += drive(w, 120, s).first >= 0;
  printf("      quick looks, a period known, changes at any time: believed in %d of 200\n", n); check("nor then is a grid seen where there is none", !n);
  w = car; w.wander = 50; w.quiet_from = 100; quiet_to = 175; double far = 0; n = 0;
  for (u32 s = 1; s <= 60; s++) { r = drive(w, 200, s); if (r.worst > far) far = r.worst; n += r.share > .94; }
  printf("      75 s without a change: kept in %d of 60, off by %.1f ms at most\n", n, far / 1000); check("the grid is kept while the navigation is silent, and still right after it", n == 60 && far < 5000);
  w.jump_at = 140; w.jump = 7000; late = never = 0;
  for (u32 s = 1; s <= 60; s++) { r = drive(w, 200, s); if (r.lost_after_jump < 0 || r.lost_after_jump > 45) late++; if (r.back_after_jump < 0) never++; }
  printf("      a jump during it: noticed late in %d of 60, not found again in %d\n", late, never); check("a jump meanwhile is noticed with the first changes, and the new one is found", !late && !never);
  quiet_to = 0;
  return failed != 0;
}

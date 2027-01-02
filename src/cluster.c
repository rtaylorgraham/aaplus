/* cluster.c - the way of the driver display's map from the phone's thread to the decoder: a short queue, and one thread that decodes
 * and draws, less urgent than all that the main picture needs. See cluster.h.
 *
 * A part of the stream only makes sense after the one before it. So when one is lost, all are, up to the next whole picture, which
 * the phone is asked for. Every part is confirmed to the phone, the lost ones too, but only by the thread, as soon as it is decoded:
 * the next one comes while this one is drawn. When the decoder does not keep up, the phone sends less; when the drawing does not,
 * all are decoded, but what is late is not drawn. With a slow decoder that would win nothing: there every picture is drawn.
 * With two threads (below) a part or two may be confirmed as they come, see cluster_push, and the others once they are in ring.c.
 *
 * On an IHU 3.0 a second thread paints. In a car the one thread was busy for 97 of 100 ms while the map moved, half of it with each
 * of the two, and 17 of 30 pictures were shown. The decoder then only copies its picture into ring.c and goes on. Everything of the display (put, shut_display)
 * belongs to one of the two threads from a map's first picture until all is closed, never to both; which one is only chosen while all is closed. */
#include "cluster.h"
#include "strip.h"
#include "signs.h"

#define SLOTS 8                                        /* more than the phone sends ahead, see session.c */
#define PART_MOST (1024u * 1024)
#define LATE_MOST 2                                    /* so many may be passed over before one is drawn all the same */
#define LATE_MS 50                                     /* from its arrival until it is decoded */
static struct { u8 *p; u32 n, cap, stream, at, number, ts; int whole, paid; } slot[SLOTS];   /* paid: the phone has its answer for it already */
static u32 slot_in, slot_out, parts;                   /* parts: counts what the phone has sent, the lost ones too */

static lock lk;
static HANDLE work;
static int on, blind, asking;                          /* blind: up to the next whole picture; asking: which the phone is to send */
static int credit;                                     /* so many parts may still be answered as soon as they come, see cluster_push. Under lk */
enum { CREDIT = 2 };
static volatile int split;                             /* a second thread paints and has the display. Under lk */
static u32 stream, owed, lost;                         /* stream: counts cluster_start; owed: parts to be confirmed */
static struct { u32 last, gap, gaps, n, usual; } arrive;       /* between two parts of a stream, as they come from the phone: the longest, how many over 50 ms, how many came, and what is usual, in 1/16 ms. Under lk */
static struct { int x, y, w, h; } crop;
static u32 credits;                                    /* for the log: answered at once */
static u8 config[1024];                                /* the stream's settings: they go in front of every whole picture */
static u32 config_n;

int picture_whole(const u8 *p, u32 n)
{
  for (u32 i = 0; i + 3 < n; i++) if (!p[i] && !p[i + 1] && p[i + 2] == 1) {
    int kind = p[i + 3] & 31;
    if (kind == 5 || kind == 1) return kind == 5;
    i += 3;
  }
  return 0;
}

/* ---- from the phone's thread: only a copy ---- */
static int store(const u8 *p, u32 n, u32 ts, int whole)
{
  u32 i = slot_in % SLOTS, front = whole ? config_n : 0, all = front + n;
  if (slot_in - slot_out >= SLOTS || n > PART_MOST) return 0;
  if (slot[i].cap < all) {
    u32 cap = (all + 32768) & ~32767u;
    if (slot[i].p) ihu_free(slot[i].p);
    slot[i].p = ihu_alloc(cap);
    slot[i].cap = slot[i].p ? cap : 0;
    if (!slot[i].p) return 0;
  }
  memcpy(slot[i].p, config, front);
  copy_fast(slot[i].p + front, p, n);
  slot[i].n = all; slot[i].whole = whole; slot[i].stream = stream; slot[i].at = GetTickCount(); slot[i].number = parts; slot[i].ts = ts; slot[i].paid = 0;
  slot_in++;
  return 1;
}

/* The phone stops while two parts are unanswered. The decoder's thread answers, so when that gets no processor for a tenth of a second, the phone skips
 * pictures that there would have been room and time for. Up to CREDIT parts that come while another waits or is decoded are answered at once.
 * The credit is given back only when nothing waits any more: a decoder that is too slow for good gets no more than before. */
int cluster_push(const u8 *p, u32 n, u32 ts, int is_config)      /* 1: the caller is to confirm this part to the phone now */
{
  int pay = 0;
  if (!work) return 0;
  lock_in(&lk);
  if (!on) ;
  else if (is_config) {
    if (n <= sizeof config) { memcpy(config, p, n); config_n = n; } else LOGE("[cluster] settings too large: %u bytes", n);
    owed++;
  } else {
    int whole = picture_whole(p, n);
    u32 at = GetTickCount(), gap = arrive.last ? at - arrive.last : 0;
    if ((int)gap < 0) gap = 0;                         /* last is made odd, so it can lie a millisecond ahead */
    parts++;
    arrive.last = at | 1; if (gap > arrive.gap) arrive.gap = gap;
    arrive.gaps += gap > 50; arrive.n++;
    if (!arrive.usual) arrive.usual = 533;
    if (gap <= 100) arrive.usual += ((int)(gap * 16) - (int)arrive.usual) / 16;      /* it sends 30 a second, or fewer: 20, say, evenly, is no fault of ours */
    int behind = slot_in != slot_out;
    if ((!blind || whole) && store(p, n, ts, whole)) {
      if (whole) blind = asking = 0;
      if (behind && credit > 0 && split) { credit--; credits++; pay = slot[(slot_in - 1) % SLOTS].paid = 1; }
    }
    else {
      if (!blind) LOGE("[cluster] a part of %u bytes is lost: the map is not drawn fast enough", n);
      blind = asking = 1;
      lost++; owed++;
    }
  }
  lock_out(&lk);
  SetEvent(work);
  return pay;
}

/* ---- the thread ---- */
static ui_state u;                                     /* what was laid over the map last, */
static u32 number;                                     /* the cover, */
static int looks;                                      /* and how: song_looks. The thread's that draws */
static int on_cover(void) { return g_set.song_cover && ihu30(); }      /* map.c has nobody who draws while the phone sends nothing, so not there */
static int song_looks(void) { return !g_set.map_song ? 0 : g_set.song_alone ? 2 + session_map_light() + (on_cover() ? 4 : 0) : session_song_fits() ? 4 + session_map_light() : 0; }      /* 0: no song */
enum { COVER_COMES = 5000 };
static u32 bare_at; static int kept;                   /* the song has no cover yet, since then; the ground of the last one is kept for it */
int cluster_turn(void)                                 /* our own sign, when the phone has been told to leave its card out */
{
  static int told, played;
  static u32 art[SONG_ART * SONG_ART];
  looks = song_looks();
  session_ui(&u);
  char far[80] = "";
  int alone = g_set.song_alone && g_set.map_song, on = u.guiding && session_turn_ours() && !alone;
  strip_alone(alone);
  if (on) ui_far(far, sizeof far, &u);
  int w = strip_set(on ? u.sign : 0, on ? car_sign(u.sign) : 0, on ? u.exit_angle : 0, far, on ? u.turn : "", on ? u.lanes : "", g_set.card_transparency);
  if (w && !told) { told = 1; LOG("[cluster] the next turn is shown by us, over the map"); }
  int song = g_set.map_song && (alone || session_song_fits());
  strip_light(session_map_light());
  if (song) number = dim_art(art, number);
  /* the phone sends the cover a third of a second to five seconds after the title (an owner's car): no black in between */
  static char bare[sizeof u.title];
  if (number || !u.title[0]) bare[0] = 0;
  else if (!str_eq(bare, u.title)) { fmt(bare, sizeof bare, "%s", u.title); bare_at = GetTickCount(); }
  kept = alone && on_cover() && bare[0] && GetTickCount() - bare_at < COVER_COMES;
  strip_ground(!on_cover() ? 0 : kept ? 2 : 1);
  int plays = strip_song(song ? u.title : "", song ? u.artist : "", number ? art : 0, number);
  static int timed = -1;
  if (timed < 0) timed = ihu30();
  strip_time(alone && timed ? u.at : 0, alone && timed ? u.lasts : 0);      /* map.c has nobody who draws while the phone sends nothing: a time that stands would be wrong */
  if (plays != played) { played = plays; LOG("[cluster] the song is %s", !plays ? "taken away" : alone ? "there without the map" : "below the map"); }
  return w || plays || alone;
}
/* A phone sends no picture while its map stands, for more than a minute at times, and the song goes on. 1: it is another one now, or further on, so the last
 * picture has to be painted once more */
enum { SILENT = 300 };
static int song_late(void)
{
  static ui_state is;
  int now = song_looks(), alone = now & 2;
  if (now != looks) return 1;                          /* switched on or off, or the evening comes */
  if (!now) return 0;
  session_ui(&is);
  if (kept && GetTickCount() - bare_at >= COVER_COMES) return 1;
  return strip_song_waits() || !str_eq(is.title, u.title) || !str_eq(is.artist, u.artist) || dim_art(0, 0) != number || (alone && (is.at != u.at || is.lasts != u.lasts));
}
static volatile int decoding, showing, tried;          /* what is open, set by the thread only. tried: the display was asked for */
static volatile int at_it;                             /* the decoder's thread has a part in hand: it may be opening something. Under lk */
static volatile int painting;                          /* the painter is at the display. Under lk */
static int chosen, way;                                /* the decoder's thread: it has been chosen how this map is painted; WAY_ONE and so on */
static HANDLE paint_now;                               /* for the painter. 0: there is none */
static const char *volatile trouble;                   /* from the painter: why it cannot go on, */
static volatile u32 trouble_of;                        /* with which stream */
static int shared;                                     /* memory of its own does not work here: the map goes into the car's two buffers */

/* In memory of its own first (plane.c), where the car's navigation does not draw. 0: not at all */
static const char *put(const cluster_picture *p, int x, int y, int w, int h)
{
  int turn = cluster_turn();
  if (!shared && ihu30() && w == CLUSTER_W && h == CLUSTER_H && x == (p->w - w) / 2 && y == (p->h - h) / 2 && plane_draw(p, turn)) { showing = 1; return 0; }
  if (plane_stopped()) return "the app closes";
  if (!shared) { shared = 1; plane_close(); pace_reset(); LOG("[cluster] the map shares the car's own two buffers: its navigation may come in between"); }
  if (!tried) {
    tried = 1;
    if (!clusterout_open()) { clusterout_close(); tried = 0; return "the display cannot be had"; }      /* the next session, which may have begun already, asks anew */
    showing = 1;
  }
  return clusterout_draw(p, x, y, w, h) ? 0 : "it cannot be drawn";
}
static int givens;
static void shut_display(void)                         /* by the thread that has it */
{
  givens = 0;
  plane_close(); plane_forget(); shared = 0;
  if (tried) clusterout_close();                       /* also after a refusal, or it would stay refused */
  tried = 0; showing = 0;
}
static void shut(void)                                 /* by the decoder's thread */
{
  int was = decoding || showing, all = 0;
  if (!split) shut_display(); else SetEvent(paint_now);
  if (decoding) clusterdec_close();
  decoding = 0;
  if (was) LOG("[cluster] closed");
  lock_in(&lk);
  if (split && !painting && !showing && !tried) { split = 0; all = 1; }      /* from here on the painter touches nothing */
  lock_out(&lk);
  if (all) ring_close();
  if (!split) chosen = 0;
}

/* ---- how even it is, for every way in the same words, so that they can be compared ---- */
static const char *const name[] = { "plain", "one thread", "smooth" };
static void count(u32 number, u32 at, u32 ts, u32 stream_of, int passed)
{
  static struct { u32 since, shown, passed, steps, off, stay[4], delay, most, err, err_most; } s;
  static u32 last, last_number, last_at, last_ts, of;
  u32 now = GetTickCount(), stay = now - last, d = now - at;
  if (stream_of != of || !last || stay > 1000) { of = stream_of; memset(&s, 0, sizeof s); s.since = now; plane_wrote(); lock_in(&lk); arrive.gap = arrive.gaps = arrive.n = 0; lock_out(&lk); }      /* also after a red light: the phone sends nothing then */
  else {
    lock_in(&lk); u32 moved = (number - last_number) * arrive.usual / 16; lock_out(&lk);
    u32 came = at - last_at;                           /* moved: how far the map has moved on, in ms */
    if (came > moved + 25) moved = came;               /* the phone itself paused */
    u32 step = ts - last_ts, e = step > stay ? step - stay : stay - step;      /* how much the map jumps ahead or stands still, against the phone's own clock */
    if (e > 1000) e = 1000;
    s.err += e; if (e > s.err_most) s.err_most = e;
    s.steps++; s.off += (stay > moved ? stay - moved : moved - stay) > 8;
    s.stay[stay < 26 ? 0 : stay < 42 ? 1 : stay < 59 ? 2 : 3]++;
  }
  last = now | 1; last_number = number; last_at = at; last_ts = ts;
  s.shown++; s.passed += (u32)passed; s.delay += d; if (d > s.most) s.most = d;
  d = now - s.since;
  if (d < 5000 || !s.steps) return;
  lock_in(&lk); u32 gap = arrive.gap, gaps = arrive.gaps, sent = arrive.n; arrive.gap = arrive.gaps = arrive.n = 0; u32 early = credits; credits = 0; lock_out(&lk);
  u32 wrote = plane_wrote(), rule[3]; pace_rules(rule);
  LOGD("[map way] %s: %u.%u a second, %u passed over; %u of 100 steps uneven; stayed under 26 ms %u, to 41 %u, to 58 %u, longer %u; %u ms from the phone to the display, %u at most; %u of 100 points written; the phone itself: %u.%u a second, %u ms at most between two, %u over 50; steps %u ms off the phone's clock, %u at most; held %d ms; evened out %u %u %u, %u answered at once",
      name[way], s.steps * 1000 / d, s.steps * 10000 / d % 10, s.passed, s.off * 100 / s.steps, s.stay[0], s.stay[1], s.stay[2], s.stay[3], s.delay / s.shown, s.most, wrote, sent * 1000 / d, sent * 10000 / d % 10, gap, gaps, s.err / s.steps, s.err_most, ring_delay(), rule[0], rule[1], rule[2], early);
  memset(&s, 0, sizeof s); s.since = now;
}

/* ---- the painter ---- */
static struct { u32 number, at, ts, of; int passed; } given[2];      /* what plane_draw was given and has not shown yet; one more than it paints. The painter's own */
void cluster_shown(void)
{
  if (!givens) return;
  count(given[0].number, given[0].at, given[0].ts, given[0].of, given[0].passed);
  given[0] = given[1]; givens--;
}
static DWORD paint_thread(void *unused)
{
  u32 dead = 0, took = 0;                              /* the stream that it could not go on with; when it took a picture last */
  (void)unused;
  touch_stack(32);
  for (;;) {
    WaitForSingleObject(paint_now, 250);
    for (;;) {
      const ring_picture *r = 0;
      int again = 0;
      lock_in(&lk);
      int mine = split, run = on, x = crop.x, y = crop.y, w = crop.w, h = crop.h;
      u32 now = stream;
      painting = mine;
      lock_out(&lk);
      if (!mine) break;
      if (!run) shut_display();
      else if (now != dead && ((r = ring_take(now)) || (again = showing && GetTickCount() - took > SILENT && plane_due() < 0 && song_late() && (r = ring_again(now))))) {
        took = GetTickCount();                         /* also when painted once more: not again at once */
        if (again) givens = 0;                         /* nothing waits, and this one is not counted */
        else {
          if (givens > 1) { given[0] = given[1]; givens = 1; }      /* cannot be */
          given[givens].number = r->number; given[givens].at = r->at; given[givens].ts = r->ts; given[givens].of = now; given[givens].passed = r->passed; givens++;
        }
        const char *why = put(&r->pic, x, y, w, h);
        if (why) givens = 0;
        else if (shared && !again) { given[0] = given[givens - 1]; givens = 1; cluster_shown(); }      /* in the car's own buffers: there already */
        ring_done();
        if (why) { dead = now; shut_display(); trouble_of = now; __sync_synchronize(); trouble = why; SetEvent(work); }
      }
      int due = run && !r ? plane_due() : -1;
      if (!due) plane_flush();                         /* a failure: the next picture finds it out, and what comes then is put()'s */
      lock_in(&lk); painting = 0; lock_out(&lk);
      if (due > 0) WaitForSingleObject(paint_now, (DWORD)due);      /* nothing to paint, but one is painted and has its time: until then, or until another comes */
      else if (due < 0 && !r) break;
    }
  }
  return 0;
}
static void choose(const cluster_picture *p)           /* at the first picture, with nothing of the display open */
{
  chosen = 1; way = ihu30() && old_unit() && g_set.map_smooth ? WAY_SMOOTH : WAY_PLAIN; trouble = 0;
  if (way == WAY_SMOOTH) {
    if (!paint_now && (paint_now = CreateEventW(0, 0, 0, 0)) && !thread_start("driver display's painter", paint_thread, 0, 256 * 1024, 252)) { CloseHandle(paint_now); paint_now = 0; }
    if (!paint_now || !ring_open(p->w, p->h)) { LOGE("[cluster] no %s for a smoother map: one thread decodes and paints", paint_now ? "memory" : "thread"); way = WAY_ONE; }
  }
  plane_way(way);
  strip_ground(0);                                     /* the ground of the last session's song is not kept for this one's */
  if (way) LOG("[cluster] smoother map: %s", name[way]);
  if (way == WAY_SMOOTH) { lock_in(&lk); split = 1; lock_out(&lk); }
}

static void give_up(u32 of, const char *why)           /* for this session; the next one tries again */
{
  lock_in(&lk);
  int still = on && stream == of, left = (int)(owed + slot_in - slot_out);
  for (u32 i = slot_out; i != slot_in; i++) left -= slot[i % SLOTS].paid;
  if (still) on = 0;
  lock_out(&lk);
  if (!still) return;
  LOGE("[cluster] no map on the driver display in this session: %s", why);
  shut();
  if (left > 0) session_map_done(left);
  session_map_over();
}

static void broken_off(void)                           /* on from the next whole picture, which may be waiting already */
{
  lock_in(&lk);
  int comes = 0;
  for (u32 i = slot_out + 1; i != slot_in; i++) comes |= slot[i % SLOTS].whole;
  if (!comes) blind = asking = 1;
  lock_out(&lk);
}

static DWORD cluster_thread(void *unused)
{
  static struct { u32 since, came, shown, late, decode, decode_most, worked, kept, draw, draw_most, gap, gaps; } sum;
  u32 last = 0, asked_at = 0, fed = 0, bad = 0, passed = 0, skipped = 0, drew = 0, shown_at = 0;
  int skip = 1, asked = 0, keeps = 0;                  /* keeps: `pic` is the picture on the display, and the decoder's memory holds it still */
  cluster_picture pic;
  (void)unused;
  touch_stack(32);
  for (;;) {
    WaitForSingleObject(work, 250);
    for (;;) {
      lock_in(&lk);
      u32 i = slot_out % SLOTS, now = stream, pay = owed, gone = lost;
      int have = slot_in != slot_out, run = on, ask = asking, x = crop.x, y = crop.y, w = crop.w, h = crop.h;
      owed = 0; at_it = have && run;
      if (!have) credit = CREDIT;
      int paid = have && slot[i].paid;
      lock_out(&lk);
      if (!run || have || now != last) keeps = 0;
      if (now != last) { last = now; skip = 1; asked = 0; fed = bad = passed = skipped = drew = shown_at = 0; memset(&sum, 0, sizeof sum); sum.since = GetTickCount(); }
      if (!run) shut();
      else {
        if (pay) session_map_done((int)pay);
        const char *why = trouble;
        if (why) { trouble = 0; if (trouble_of == now) { give_up(now, why); continue; } }
        if (ask && (!asked || GetTickCount() - asked_at >= 2000)) { asked = 1; asked_at = GetTickCount(); LOG("[cluster] the phone is asked for a whole picture, %u parts were lost so far", gone); session_map_again(); }
      }
      if (!have) {
        if (keeps && !split && showing && GetTickCount() - shown_at > SILENT && song_late()) {
          lock_in(&lk); at_it = on && stream == now; lock_out(&lk);
          if (at_it) { const char *why = put(&pic, x, y, w, h); shown_at = GetTickCount(); if (why) { keeps = 0; give_up(now, why); } }
          lock_in(&lk); at_it = 0; lock_out(&lk);
        }
        break;
      }
      /* the slot is ours until slot_out moves on */
      int done = 0;                                    /* the slot has been given back, and the phone's answer is seen to there */
      if (slot[i].whole) skip = 0;
      if (run && slot[i].stream == now) {
        const char *why = 0;
        if (!skip) {
          u32 t = GetTickCount(), worked = worked_ms();
          int r = decoding || (decoding = clusterdec_open()) ? clusterdec_push(slot[i].p, slot[i].n, &pic) : 0;
          if (!decoding) why = "its decoder cannot be opened";
          else if (r < 0) { skip = 1; broken_off(); if (++bad > 5) why = "its decoder does not get on with the stream"; else LOGE("[cluster] the decoder needs a whole picture"); }
          else if (r) {
            bad = fed = 0;
            u32 drawn = GetTickCount();
            worked = worked_ms() - worked; if (worked < 10000) sum.worked += worked;
            if (!chosen) choose(&pic);
            int late = drawn - slot[i].at > LATE_MS && drew > drawn - t;     /* and it is the drawing that takes the time */
            sum.came++; sum.decode += drawn - t; if (drawn - t > sum.decode_most) sum.decode_most = drawn - t;
            u32 number = slot[i].number, at_ = slot[i].at, ts_ = slot[i].ts;
            lock_in(&lk); int newer = ++slot_out != slot_in && slot[slot_out % SLOTS].stream == now; lock_out(&lk);
            done = 1;
            if (split) {                               /* the picture is ours until the next one is decoded */
              u32 copied = GetTickCount();
              if (!ring_put(&pic, now, number, at_, ts_)) why = "a picture that cannot be kept";
              sum.kept += GetTickCount() - copied;
              SetEvent(paint_now);
              if (!paid) session_map_done(1);            /* after the picture is there: this may wait for the thread that reads the cable */
              if (GetTickCount() - sum.since >= 5000) {
                LOGD("[cluster] last %u ms: %u pictures came; decoding %u ms on average, %u of them at work, %u at most; copying %u.%u; %u parts were lost so far", GetTickCount() - sum.since, sum.came, sum.decode / sum.came, sum.worked / sum.came, sum.decode_most, sum.kept / sum.came, sum.kept * 10 / sum.came % 10, gone);
                memset(&sum, 0, sizeof sum); sum.since = GetTickCount();
              }
              if (why) give_up(now, why);
              continue;
            }
            if (!paid) session_map_done(1);
            if (newer && late && showing && passed < LATE_MOST) { passed++; skipped++; sum.late++; continue; }
            passed = 0;
            why = put(&pic, x, y, w, h);
            if (!why) count(number, at_, ts_, now, (int)skipped);
            skipped = 0;
            drawn = GetTickCount() - drawn;
            drew = drawn;
            u32 at = GetTickCount(), gap = shown_at ? at - shown_at : 0;      /* how even it is: 33 ms at 30 a second */
            shown_at = at; keeps = !why; if (gap > sum.gap) sum.gap = gap;
            sum.gaps += gap > 50;
            sum.shown++; sum.draw += drawn; if (drawn > sum.draw_most) sum.draw_most = drawn;
          } else if (++fed > 90) why = "nothing comes out of its decoder";
          if (sum.shown && GetTickCount() - sum.since >= 5000) {
            LOGD("[cluster] last %u ms: %u pictures came, %u shown, %u passed over; decoding %u ms on average, %u of them at work, %u at most; drawing %u, %u; between two shown %u ms at most, %u times over 50; %u parts were lost so far",
                 GetTickCount() - sum.since, sum.came, sum.shown, sum.late, sum.decode / sum.came, sum.worked / sum.came, sum.decode_most, sum.draw / sum.shown, sum.draw_most, sum.gap, sum.gaps, gone);
            memset(&sum, 0, sizeof sum); sum.since = GetTickCount();
          }
        }
        if (why) give_up(now, why); else if (!done && !paid) session_map_done(1);
      }
      if (!done) { lock_in(&lk); slot_out++; lock_out(&lk); }
    }
  }
  return 0;
}

/* ---- */
void cluster_start(int width, int height, int x, int y, int w, int h)
{
  if (!work) {
    lock_init(&lk);
    work = CreateEventW(0, 0, 0, 0);
    if (!work || !thread_start("driver display's map", cluster_thread, 0, 256 * 1024, 252)) { LOGE("[cluster] no thread for the driver display's map"); if (work) CloseHandle(work); work = 0; return; }     /* the main picture's have 246, the window 251 */
  }
  lock_in(&lk);
  crop.x = x; crop.y = y; crop.w = w; crop.h = h;
  memset(&arrive, 0, sizeof arrive);
  stream++; credit = CREDIT; on = blind = 1; asking = 0; owed = lost = config_n = 0;
  lock_out(&lk);
  LOG("[cluster] a map of %dx%d comes, of which %dx%d from %d,%d is shown", width, height, w, h, x, y);
}

void cluster_stop(void)
{
  if (!work) return;
  lock_in(&lk); on = 0; lock_out(&lk);
  SetEvent(work);
  if (paint_now) SetEvent(paint_now);
}

void cluster_end(int ms)                               /* the app leaves: waits until the thread has closed, but never longer */
{
  cluster_stop();
  while (work && (at_it || decoding || showing || tried || painting) && ms > 0) { Sleep(20); ms -= 20; }
  if (work && (at_it || decoding || showing || tried || painting)) LOGE("[cluster] the driver display does not answer: left as it is");
}

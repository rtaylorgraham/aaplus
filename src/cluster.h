/* cluster.h - the phone's own map on the display in front of the driver: a second video beside the main one.
 *
 *   core (a second video service, display type cluster) -> cluster.c: queue and thread -> clusterdec.c: H.264 in software
 *   -> clusterout.c: the driver display
 *
 * The main picture must never wait for any of this. Whatever fails here is logged and leaves the main picture, the sound and
 * the car's own driver display as they were. */
#pragma once
#include "unit.h"

enum { CLUSTER_W = 640, CLUSTER_H = 480 };              /* the driver display's surface on an IHU 3.0 */

/* cluster.c: called by session.c. None of them waits */
void cluster_start(int width, int height, int crop_x, int crop_y, int crop_w, int crop_h);
int  cluster_push(const u8 *p, u32 n, u32 ts, int config);      /* 1: aa_map_done(1) for this part is the caller's, now */
void cluster_stop(void);
void cluster_end(int ms);                              /* stop, and wait at most that long until the driver display has been given back */

int  cluster_turn(void);                               /* puts the next turn into strip.c, for the thread that draws the map: map.c's on a 3.2. 1: there is one */

void cluster_shown(void);                              /* plane.c, by the thread that paints: the oldest picture given to plane_draw has just gone on the display */

/* bands.c: a picture painted by two threads, for plane.c on an IHU 3.0 */
int  bands_open(void);                                  /* 1 = there is a second painter */
void bands_meanwhile(u32 (*fn)(void));                  /* asked before each wait for the helper, by the caller's thread: ms until it is to be asked again. 0: nobody */
u32  bands_paint(void (*fn)(int who, int from, int to), int rows);     /* who: 0 the caller, 1 the helper. Back when all is painted; how many stripes of 16 rows the helper did */

/* ring.c: the pictures between the thread that decodes and the one that paints, and the pacer */
typedef struct { cluster_picture pic; u32 stream, number, at, ts; int passed; } ring_picture;     /* number: of the part it came in; at: when that came; ts: the phone's own time for it, in ms; passed: how many before it are not shown */
int  ring_open(int w, int h);                           /* 1 = there is memory. Not while anybody is at a picture, as ring_close */
void ring_close(void);
int  ring_put(const cluster_picture *p, u32 stream, u32 number, u32 at, u32 ts);     /* a copy; never waits */
const ring_picture *ring_take(u32 stream);              /* the next to be shown, until ring_done; 0 = none */
const ring_picture *ring_again(u32 stream);             /* the last one that was taken once more, until ring_done, with no part in the pace; 0 = its place is used anew, or another waits */
void ring_done(void);
void ring_drop(void);
void pace_reset(void);
u32  pace_wait(u32 now);                                /* once for each picture, painted: ms until it may be shown */
void pace_rules(u32 to[3]);                             /* for the log, and from then on anew: how often each of its three rules did something */
void pace_painted(u32 now);                             /* before pace_wait, if something else came between the painting and it */
int  ring_delay(void);                                  /* ms that the clock holds pictures back above the quickest; -1: it is not used */
void pace_shown(u32 now);
void ring_grid(u32 to[10]);                              /* for the log: how the pictures lay on the display's refreshes, since the last time it was asked */

/* beat.c: when the driver display takes a picture. Times are GetTickCount's in us, in 32 bits. One thread, plane.c's own for it, brings and judges; any other may ask */
typedef struct { u32 at, period; } beat;                /* a refresh; from one to the next in 1/65536 us */
void beat_reset(void);
void beat_know(u32 period);                             /* found in an earlier run, in 1/65536 us */
u32 beat_known(void);                                  /* one that is worth keeping, or 0 */
void beat_forget(void);                                 /* any thread: the display is set up anew, so what was known is not used from this moment on */
void beat_change(u32 from, u32 to);                     /* it took one between the two */
const char *beat_judge(u32 now);                        /* after each look. 0: it is known, else why not */
int  beat_at(u32 now, beat *b);                         /* 1: it is known, and b->at is the refresh nearest to now. Never waits; b may be 0 */
void beat_says(u32 *period, u32 *changes, u32 *spread);         /* for the log, by the thread that judges: 1/65536 us; how many changes it rests on; how far these lie from it on average, in us */

/* clusterdec.c: one thread uses it: cluster.c's on an IHU 3.0, map.c's on the others */
int  clusterdec_open(void);                             /* 1 = ready */
int  clusterdec_push(const u8 *p, u32 n, cluster_picture *out);     /* start codes in front. 1 = a picture, valid until the next call; 0 = none yet; -1 = broken: needs a key frame */
void clusterdec_close(void);

/* clusterout.c: one thread uses it, the same one from open to close */
int  clusterout_open(void);                             /* 1 = the surface is ours; nothing is shown yet */
int  clusterout_draw(const cluster_picture *p, int crop_x, int crop_y, int crop_w, int crop_h);     /* scales the part to the display. 1 = shown, 0 = this unit cannot */
void clusterout_close(void);                            /* the driver display is the car's again */
/* care, as video_check and video_dare: after a run that ended while the display was new to it, open says 0 until the user asks */
void clusterout_check(void);                            /* at the start; open does it too */
int  clusterout_held(void);                             /* 1 = left alone for that reason */
void clusterout_dare(void);                             /* the user wants it all the same; from any thread */

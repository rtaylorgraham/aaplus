/* strip.h - the next turn over the map on the driver display: a sign, how far, and the street, on a veil along the upper
 * edge between the gauges. In place of the phone's own card, which covers the middle of the map.
 * And the song with its cover, below the map.
 * One thread uses it, the one that draws the map. */
#pragma once
#include "unit.h"

enum { STRIP_X = 100, STRIP_Y = 50, STRIP_W = 440, STRIP_H = 84,
       SONG_Y = 362, LOW_H = 55, LOW_ART = 44, LOW_LINE = 24,      /* where the map ends if a song is below it, and the song there: small, as the map matters more. The car's own frame covers the rows from 417 on (on photographs of a 2019 XC60) */
       SONG_H = 134, SONG_ART = 100, ALONE_Y = 160,                /* the song alone; the cover's side */
       TIME_Y = 300, TIME_H = 48 };

/* picture: CAR_SIGN x CAR_SIGN bytes to show in place of our own sign, or 0. It must stay as it is. angle: a roundabout's exit angle, 1..360 (0: not said), used only for a roundabout sign. lanes: as in AA_EV_LANES. clear: how transparent its ground is, in percent. 1: it is there now; 0: nothing to say, so it is not */
int  strip_set(int sign, const u8 *picture, int angle, const char *distance, const char *road, const char *lanes, int clear);
int  strip_song(const char *title, const char *artist, const u32 *art, u32 number);     /* art: SONG_ART x SONG_ART points, or 0; another number for another picture. 1: it is there now */
int  strip_song_waits(void);                             /* 1: the unit has yet to draw a line of the song: strip_song once more, soon */
void strip_ground(int cover);                             /* 1: the song alone is on its own cover, blurred and darkened; without a cover on plain ground. 2: without one the ground of the last one stays. Before strip_song */
void strip_alone(int on);                                /* 1: no map and no turn, the song alone in the middle of what the gauges leave free */
void strip_time(int at, int lasts);                      /* under the song when it is alone: how far it is and how long, in s, and a bar. lasts 0: not known, and no bar; both 0: nothing. After strip_light */
int  strip_timed(int y);                                 /* 1: the row is one of those, */
u32  strip_time_look(void);                              /* which look different when this does; strip_look does not count them, as they change each second */
void strip_light(int on);                                /* 1: the song on light, as the map is by day; the card with the turn stays dark. Before strip_song */
int  strip_solid(int y);                                 /* 1: the row is ours from edge to edge, nothing of the map is seen in it */
u32  strip_look(void);                                   /* another number whenever such rows look different */
void strip_row(int y, u32 *line, int from, int to);     /* lays it over row y of the 640 x 480 points, columns from to to-1 only */

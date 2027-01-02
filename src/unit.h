/* unit.h - what the files that talk to the unit share. Everything here is C; the window is C++ (shell.cpp). */
#pragma once
#include <ihu/ihu.h>
#include "util.h"
#include "aa.h"
#ifdef __cplusplus
extern "C" {
#endif

#define APP_FOLDER L"AAProdigy"                        /* in the log folder all apps share, and on a USB stick with settings */

/* ---- log.c ---- */
void log_start(const wchar_t *program);                /* L"view": data\logs\view-NNNN.log, and view.log in the shared folder */
void log_flush(void);                                  /* what has been logged so far is on the disk when this comes back; waits half a second at most */
void log_run(void);                                    /* the thread that writes it, and looks for settings on a USB stick */
void log_line(int level, const char *f, ...);          /* AA_ERROR, AA_INFO, AA_DETAIL; from any thread, never waits for the disk */
#define LOGE(...) log_line(AA_ERROR, __VA_ARGS__)
#define LOG(...) log_line(AA_INFO, __VA_ARGS__)
#define LOGD(...) log_line(AA_DETAIL, __VA_ARGS__)
int log_tail(char *out, int cap, int lines);           /* the last lines that matter, for the screen */
extern volatile unsigned log_count;                    /* grows with each of them */
void log_sample(const u8 *p, u32 n);                   /* the first megabytes of the pictures' stream, as a file beside the log */
extern const wchar_t *g_data;                          /* "...\0x000000DA\data\" */
extern const wchar_t *g_app;                           /* "...\0x000000DA\app\": where the app and its built-in certificate sit */

typedef struct { int cs[8]; } lock;                    /* CRITICAL_SECTION */
#define lock_init(l) InitializeCriticalSection(l)
#define lock_in(l) EnterCriticalSection(l)
#define lock_out(l) LeaveCriticalSection(l)
HANDLE thread_start(const char *name, DWORD (*fn)(void *), void *arg, DWORD stack, int priority);     /* 251: normal; smaller is more urgent */
void *dll_function(HANDLE dll, const char *name);      /* with a line in the log if it is not there */
HANDLE dll_load(const char *name);
extern void *(*copy_fast)(void *, const void *, size_t);    /* the unit's own memcpy */

/* ---- settings.c ---- */
typedef struct {
  int resolution;                                      /* 480, 720 or 1080 */
  int fps, size;                                       /* size of what is shown, in percent */
  int mic, night;                                      /* night 0: as the car, 1: day, 2: night */
  int hide_clock, unacked, right_hand_drive;
  int take_over;                                       /* 1: put a phone into accessory mode ourselves, 0: leave that to the car's own app, 2: as 1, and forget that a take-over went wrong */
  int radio_guidance;                                  /* 1: try to speak over the radio */
  int sample;                                          /* 1: the start of the pictures is kept beside the log, for looking at it on a PC */
  int full_w, full_h;                                  /* the full-screen place, as last seen */
  int wireless;                                        /* 1: look for the phone on Wi-Fi as well */
  int display;                                         /* the driver display. 0: left alone, 1: the song, 2: the next turn in its place while the phone guides */
#define MAP_LIVE 3
  int map, map_dpi;                                    /* a small map there, drawn by the phone, 1: when no route runs, 2: always, MAP_LIVE: a live one instead, see plane.c; how large things are on it */
  int protocol;                                        /* version 1.x is asked for; with the live map on an IHU 3.0 it is 4.3, see session_open */
  char bluetooth[20], phone_address[20];
  int portrait;                                        /* 1: an upright picture is asked for, 720x1280, of which more fits this screen. Not tried in a car */
  int small_layout;                                    /* 1: the phone is asked to lay itself out for the small view */
  int full;                                            /* 1: full screen by itself when it is opened and when the car starts */
  int dpi;                                             /* what the phone is told, whatever the picture is; 0: as size says */
  int from_car_start;                                  /* the service that keeps the car's own Android Auto from the phone while the app is closed. 0: on an IHU 3.0 only, 1: on, 2: off */
  int decoder_30;                                      /* an IHU 3.0. 0: the unit's own filters and video plane (graph30.c), 1: vdp.c, a test */
  int map_card;                                        /* 2: no next turn on the live map at all. 1: the phone draws the next turn into its live map itself, as a large card: the navigation app's own, which knows
                                                          a roundabout's exit where the message for our card does not (Waze). On the Advanced screen as "Turn by turn" */
  int wifi_aac;                                        /* 1: over Wi-Fi the music is asked for as AAC, which is much smaller; switched off by itself with a phone that sends none that can be used */
  int card_transparency;                               /* of the card with the next turn on the live map (strip.c), in percent: 0 hides the map behind it, 100 leaves only what is written */
  int live_dpi;                                        /* how large things are on the live map, and so how much road is on it: "Map zoom" on the settings page, where 140, seen in a car, is 100% */
  int live_area;                                       /* how much of the live map the driver display's theme leaves free. 0: as the car's own theme, with the gauges over both sides;
                                                          1: a theme with a larger opening; 2: all of the plane; 3: a picture of live_w x live_h. The phone lays its map and signs out for it */
  int live_w, live_h;                                  /* 0: the live map is asked for as 640x480, the size of the plane. Else, with live_area 3, a picture of this size, for a driver display that
                                                          shows more; it is fitted into the plane, see plane.c. Not on an IHU 3.0 */
  int live_fill;                                       /* 1, as it comes: a picture of a size of its own fills the whole plane, whatever its shape, for a driver display that stretches the
                                                          plane over an opening of that shape. 0: it keeps its shape on the plane, with black beside it */
  int live_edge_x, live_edge_top, live_edge_y;         /* -1: by live_area. Else what the theme covers at each side, above and below, in points of the plane of 640x480 */
  int turn_pictures;                                   /* 1: a roundabout is shown with the navigation app's own picture, see aa_config */
  int touch_micros;                                    /* 1: touches timed in microseconds as up to 3.3.0, should a phone want that; 0: nanoseconds */
  int voice_volume;                                    /* directions and the assistant, in percent of how the phone sends them: they come softer than music does, so 175 as it comes */
  int guidance_source;                                 /* 1: directions and the assistant are played on the car's own source for them, which has its own volume (guide.c). Not on an IHU 3.0 */
  int map_theme;                                       /* an override of how the driver display's map is drawn. 0: follow the app's Theme (day and night as the car, like the big picture); 1 light; 2 dark. Was settings.txt onlyas the car, 1: light, 2: dark. A Pixel 10 does it; not seen in a car */
  int ui_theme;                                        /* the Theme for the phone's own bars and menus too, not for its map alone. 0: not told; 1: as it connects; 2: also when it
                                                          changes, which goes back to 1 by itself with a phone that ends over it - as the one phone it was tried with did, each time, so 1 as it comes. 3: the phone is told "automatic" and left to follow
                                                          the night sensor. settings.txt only, as phone_bars */
  int defaults;                                        /* which round of new values "as they come" this unit has had, see settings_load */
  int map_song;                                        /* 1: what plays is told on the live map too, below it, and the phone keeps to what is above. */
  int song_alone;                                      /* 1: with map_song, the song is there without the map. The phone goes on drawing its map, and strip.c paints it over: so the way to the display is the same */
  int hud_guidance;                                    /* 1: the next turn on the head-up display and in the driver display's own place for it (hud.c), in a car that has a head-up display. Off as it comes */
  int car_position;                                    /* 1: the phone is offered the position from the car's own GPS (an IHU 3.2). 0, as it comes: the phone uses its own */
  char hotspot[20];                                    /* the address of the car's hotspot (its BSSID), typed in once; "": not known, see docs/WIRELESS.md */
  int map_smooth;                                      /* an IHU 3.0. "Map motion" on the Advanced screen. 1, as it comes: the smoother live map, see cluster.c. 0: drawn as before */
  int lines_30;                                        /* an IHU 3.0: the main picture has 1080 lines, as it comes, or 720. Back to 720 by itself if the unit's filters do not do it, see session_720 */
  int live_touch;                                      /* 1: a test. The phone is told that the driver display takes fingers, and Map zoom on the settings page sends a pinch. settings.txt only */
  int song_cover;                                      /* what the song alone stands on. 0, as it comes: plain; 1: its own cover, blurred and darkened */
  int keep_radio;                                      /* 2: as the car's own Android Auto: the radio goes on until the phone asks for the sound, then the car changes to this app; the phone is told to play when the car chooses it again. 1: a phone that wants to play as it connects, without anybody having asked for it in the car, does not get the car's sound: a radio that plays goes on. 0, as it comes: it gets it. Not on an IHU 3.0 */
  int radio_button;                                    /* 1: one more button on the small view, for whose sound plays, when `keep_radio` is on. 0, as it comes: in full screen only */
  int source_ours;                                     /* 1: this app was the car's source when it was last looked at, kept by radio.c: a car that starts with it goes on with it */
  int last_source;                                     /* the number of the car's source that played last and was not a phone's, kept by radio.c */
  int mic_claim;                                       /* 1: the car is asked for its microphone and for its noise canceler, as the unit's own Qt does it, and may then refuse a call its sound; 0, as it comes: it is only opened. Not on an IHU 3.0 */
  int exact;                                           /* 1: with 1080 lines the phone lays itself out on as many points as the full-screen place has, and the picture is shown point for
                                                          point instead of being made smaller. Off as it comes: tried in one car, a V60 of 2020 with an IHU 3.2 */
  int plain_protocol;                                  /* 1: version 1.x is said to the phone unless our turn card needs 4.3, as from 3.5.0 to 3.8.22: the phone then has no button for leaving Android Auto on its bar. settings.txt only */
  int calls_quiet;                                     /* 1: no warning that the phone is not in the car's Bluetooth: "do not show again" was chosen, or the setting */
  char language[16];                                   /* "pl": of the app's texts, see lang.c. "": by itself. settings.txt only */
  int carlife;                                         /* 1: connect to a phone's CarLife+ / CarWith / Car+ (Wi-Fi) instead of Android Auto */
  int carlife_nonce;                                   /* 0: "2.0;" + 32 hex digits (Car+, CarWith); 1: "2.0;yyyy-MM-dd-HH-mm-ss" (CarLife) */
} settings;
extern settings g_set;
void settings_load(void);
void settings_save(void);
extern volatile u32 settings_taken;                    /* how often settings came from a stick */
int settings_text(const char *text, u32 n);            /* takes over what is in it; how many lines were understood */

/* ---- lang.c ---- */
void lang_load(void);                                  /* once, after the settings and before there are other threads */
const char *lang_words(void);                          /* all of them, for the pages; asked for once */
const char *tr(const char *english);                   /* in the user's language; the English itself where there is no translation */

/* ---- usb.c ---- */
void usb_start(void);                                  /* looks for the phone, and does no more until usb_go(): the page and all that a session needs are there */
void usb_go(void);
void usb_end(void);                                    /* the app leaves */
void usb_retry(void);                                  /* the user wants another try */
void usb_resumed(void);                                /* the unit has slept: look again if waiting for a phone */
void usb_wake(void);                                   /* there is something to send */
enum { PHONE_NONE, PHONE_OURS, PHONE_CARS, PHONE_COMING };
int usb_phone(void);                                   /* the phone on the cable: none as an accessory, ours, the car's own Android Auto has it, or it is on its way from that one to us */
int usb_again_take(void);                              /* 1 once: the user has asked for another try */

/* ---- net.c: the same without a cable; firewall.c, permit.cpp: the leave for it ---- */
int firewall_permit(int port);
int firewall_rule(int incoming, int protocol, int port);
void firewall_service(void);                           /* the service: its rules are beside the app's */
int permit_ask(const char *host);
int net_find(char *text, int cap);
int net_open(void);
int net_read(u8 *p, int cap, u32 ms);
int net_write(const u8 *p, int len);
void net_close(void);
/* a phone that comes by itself: the service that starts with the car (service/wireless.c) has met it over Bluetooth, and it connects to us */
int net_guest(void);                                   /* 1: one has connected, and is what net_read and the others speak to. Listens from the first call on */
void net_force(void);                                  /* the service is to try now, see by_hand in service/wireless.c */
enum { AIR_NONE, AIR_RUNS, AIR_STARTS, AIR_FAILED };
int net_air(void);                                     /* that service: not in this package, runs, is being started, does not start */
int net_waits(void);                                   /* 1: that service runs: a phone needs nothing but the car's Bluetooth */
void net_hotspot(aa_config *c);                        /* a phone on the cable is given the car's hotspot to keep, if all of it is known */
void net_calls(aa_config *c);                          /* the phone is told the car's address in Bluetooth, if calls.c or the service knows it: see aa_config */
int net_met(void);                                     /* 1: a phone has been in the car's Bluetooth */
void net_session(int with);                            /* the service is told: WITH_... of together.h */
int net_comes(char *head, int head_cap, char *text, int cap);     /* 1: the service is at it, and this is what the screen says; 2: it is not, and this is why; 3: the same, as the answer to the button */

/* ---- net.c / carlife_session.c: CarLife+ (Xiaomi CarWith, OPPO Car+, vivo Jovi InCar, Baidu CarLife+), Wi-Fi ---- */
int  cl_net_find(u32 *ip, char *text, int cap);
u32  cl_net_dial(u32 ip, int port, u32 ms, int *why);
int  cl_net_recv(u32 s, void *p, int cap);
int  cl_net_send(u32 s, const void *p, int len, u32 ms);
void cl_net_close(u32 s);
int  cl_net_wait(const u32 *s, int n, u32 *ready, int most, u32 ms);

int  cl_run(void);                                    /* one attempt at a CarLife phone: find, connect, run until it ends */
int  cl_active(void);                                 /* a CarLife session is up or being set up */
int  cl_touch_in(int kind, int id, int x, int y);     /* x, y in 1/10000 of the picture area on the screen; 1: taken */
int  cl_key_in(int code);                             /* AA_KEY_*; 1: taken */
void cl_focus_in(int state, int by_itself);           /* session_audio_focus: AA_FOCUS_*, what the car answered */
void cl_video_again_in(void);
void cl_place(int x, int y, int w, int h);            /* where the page shows the picture */
void cl_stop(void);                                   /* the app leaves */
void ui_carlife(int stage, int connected, const char *head, const char *detail);
void ui_carlife_video(int on);
void ui_carlife_song(const char *title, const char *artist);
void ui_carlife_playing(int on);
void session_place(int x, int y, int w, int h, int part);

/* ---- session.c: the protocol core and everything it is connected to ---- */
void random_bytes(u8 *out, u32 n);
void session_start(void);                              /* once */
void session_identity(void);                           /* reads the certificate and key: at the start, and when a stick has brought them */
int session_ready(void);                               /* 1: they are there and fit together */
int session_crossed(void);                             /* 1: before the session was up, bytes came that were not meant for it, or some were missing */
int session_silent(void);                              /* 1: over Wi-Fi it took the connection and never answered */
int session_refused(void);                             /* 1: it answered the handshake with a status, as adapters do. Not an alert of TLS, which is about our certificate */
int session_built_in(void);                            /* 1: the built-in certificate is in use, 0: your own from a stick */
int  session_720(const char *why);                      /* an IHU 3.0 that was at 1080 lines: 720 from now on. 0: it was not */
void session_smaller(void);                            /* the decoder cannot do it at this size: 480p from now on, and once more */
int session_dpi_normal(void);                         /* what size 100 % is in dpi, with the picture that is set */
void session_open(int wireless);                             /* a phone is at the other end */
void session_feed(const u8 *p, u32 n);
int session_out(u8 *p, int cap);
void session_tick(void);
void session_drop(const char *why);
int session_stage(void);
void session_bye(void);
void session_video_done(int frames);
void session_audio_focus(int state, int by_itself);
void session_mic(const short *pcm, int samples);
void session_driving(int restricted);
void session_night(int night);
void session_location(int lat_e7, int lon_e7);         /* where the car is, in degrees x 10^7 */
void session_key(int code);                            /* down and up */
int session_calls_missing(void);                       /* 1: a phone is on the cable for a while, and the car's Bluetooth does not have it for calls */
int session_talking(void);                             /* 1: the phone's assistant is in a conversation */
int session_voice(void);                               /* see aa_voice */
void session_touch_tick(void);                          /* now and then: fingers that went are told */
void session_touch(int kind, int id, int x, int y);    /* kind 0 down, 1 up, 2 moved, 3: that was all of a move; x, y within the picture on the screen, in 1/10000 */
void session_map_pinch(int in);                        /* with live_touch: two fingers go apart (1) or together (0) on the driver display's map */
void session_show(void);
void session_video_again(void);
int  car_small_display(void);                           /* 1: the car says it has the 8-inch one, which shows no picture of an app. Never on an IHU 3.0 */
int  car_display_view(void);                            /* what the car's menu has the driver display show, 0 to 2, -1 not known. 2 is taken for the map: by the order of the menu, not proven */
void session_map(int on);
void session_map_again(void);
void session_map_done(int frames);
void session_map_over(void);                           /* it cannot be shown: the phone need not send it any more in this session */
int ihu30(void);                                       /* 1: an IHU 3.0, whose driver display maps are off until they are asked for */
int old_unit(void);                                    /* 1: an IHU 3.0 */
int session_map_size(int *w, int *h);                  /* 1: this session's live map was asked for in a size of its own, and which */
static inline void live_fit(int w, int h, int fill, int *dw, int *dh)      /* a picture of w x h on the plane of 640x480: as large as it goes in its own shape, or over all of it */
{
  if (fill) { *dw = 640; *dh = 480; return; }
  if (w * 480 >= h * 640) { *dw = 640; *dh = (h * 640 / w) & ~1; } else { *dh = 480; *dw = (w * 480 / h) & ~1; }
  if (*dw < 2) *dw = 2;
  if (*dh < 2) *dh = 2;
}
int session_map_wide(void);                            /* 1: the phone was offered the live map's size */
void touch_stack(int pages);                           /* before a function with large frames runs on a thread */
void session_screen(int ours);                         /* the picture can be seen */
int session_bar(int high);                             /* how high the phone's own bar is at the lower edge of a small view of this height, in points of the screen; 0: it is elsewhere */
int session_corner(void);                              /* video_corner, of the small view */
void session_part(int part);                           /* how much of its height, from the top, in 1/10000: the small view is wide, and the phone is asked to fit into it */

enum { ID_GOOD = 1, ID_UNUSABLE, ID_MISSING };         /* 0: not looked yet */
typedef struct { int stage, video_bad, connected, projecting, stock_app, identity, sign, guiding, playing, exit, exit_angle, at, lasts;      /* at, lasts: of the song, in s; 0: not said. exit: of the roundabout, 0: none. exit_angle: the angle its exit is drawn at, 1..360, the phone's; 0: it gave none, and then no exit is named or drawn */
                 char head[80], detail[400], turn[170], distance[60], title[170], artist[170], album[170], phone[120], lanes[64]; } ui_state;
void session_ui(ui_state *u);
void ui_far(char *to, int cap, const ui_state *u);     /* how far, and the exit of a roundabout: "350 m, exit 2" */
void session_plain_sound(const char *why);             /* the AAC cannot be used: plain samples from now on, and the phone is asked once more */
int session_turn_ours(void);                            /* 1: the phone leaves the next turn out of its map on the driver display, and we show it */
int session_map_low(void); int session_song_fits(void);                             /* -1: there is no room for a song; 1: the phone keeps to the upper part of the live map, as a song may be below it */
int session_map_light(void);                           /* 1: the live map is to be light now, 0: dark */
void ui_video_bad(int bad);                            /* 1: the decoder does not work, 2: it is left alone, see video_check */
void ui_link(int connected, const char *head, const char *detail);     /* what the cable is doing, while there is no session */

#define LEFT_OPEN L"\\Temp\\AAProdigy-decoder.open"     /* there while a program has the 3.0's decoder open: vdp.c, graph30.c */

/* ---- vdp.c: the decoder of an IHU 3.0. All on one thread. ---- */
int vdp_open(int w, int h, int fps);                     /* 1: it runs, 0: it does not, -1: the car itself has it */
int vdp_give(const u8 *a, u32 an, const u8 *b, u32 bn);
int vdp_next(const u8 **y, const u8 **uv, u32 *row);     /* 1: a picture, valid until the next call, 0: none now, -1: it has given up */
void *vdp_copy(void *to, const void *from, size_t n);    /* from the video memory, a row or less */
void vdp_close(void);

/* ---- video.c ---- */
void video_mark(void);                                 /* the mark on the disk, before the filters of a 3.0 are made anew */
void video_start(int width, int height, int crop_x, int crop_y, int crop_w, int crop_h);     /* a new stream; once per session */
void video_push(const u8 *p, u32 n, u32 ts, int config);
void video_stop(void);
void video_end(u32 ms);                                /* the app is leaving: stops, and waits this long at most until the decoder is closed */
void video_check(void);                                /* at the start: did the last run end while the decoder was being opened? Then it is left alone */
void video_dare(void);                                 /* until the user wants it all the same */
extern volatile unsigned video_pictures;               /* how many have been decoded */
/* the newest picture: planes of w x h bytes and w/2 x h/2 pairs; 0: none. Drawing thread only; it stays valid until the next call. */
const u8 *video_take(const u8 **uv, int *w, int *h, int *fresh);
void video_touched(void); void video_drawn(u32 from, u32 to); void video_swapped(void);      /* how long a picture is on its way, for the log: see video.c */
int video_rows(u32 have, u32 *is, int *top, int *bottom);     /* which rows of that picture are other than in picture `have`, see video.c */
int picture_whole(const u8 *p, u32 n);                 /* cluster.c. 1: its first slice belongs to a picture that needs no other */

/* ---- screen.c ---- */
int screen_start(void);
void screen_place(int x, int y, int w, int h, int part);     /* part: as session_part */
void screen_holes(int x1, int y1, int x2, int y2, int r, int third, int sx, int sy);      /* two round holes in it, or three in a row, through which the buttons of the page are seen; r 0: none. sx, sy: drawn out by so much to each side, a box */
int video_corner(int lines);                           /* the picture's colour in the right corner at the lower end of so many lines, red << 16 | green << 8 | blue; -1: there is none */
int video_dark(int to, int *band);                     /* how much of the newest picture, down to this line, is black, in percent; -1: there is none. band: how high the highest black strip across it is, in percent */
int video_brightest(int from, int to);                 /* in these lines of the newest picture, 0 to 255; -1: there is none */
void screen_draw(void);
extern volatile unsigned screen_drawn;

/* ---- sound.c, mic.c ---- */
void sound_start(void);
void sound_data(int stream, const u8 *p, u32 n);
void sound_aac(const u8 *p, u32 n);                    /* the music as AAC */
void sound_way(int wireless);                          /* a new session. How much is kept in hand: through the air it comes in gusts */
void sound_stream(int stream, int on);
void sound_focus(int wish);                            /* the phone's: AA_EV_AUDIO_FOCUS */
void sound_quiet(void);                                /* the session is over */
extern volatile int sound_ours;
int sound_mic_claim(void);                             /* with mic_claim: the car is asked for its microphone. 1: it is ours */
int sound_mic_ours(void);
int sound_losses(void);                                /* counts how often the car has taken its sound from us */
void sound_mic_give(const char *why);
void sound_mic(int on);                                /* the phone listens, or no longer */
void sound_runs(void);                                 /* the session is up */
void sound_playing(int on);                            /* the phone says that its music plays, or stands still */
int sound_claimed(void);                               /* the phone plays by right, or somebody has just asked for it */
void sound_forget(void);                               /* what the user did before does not count any more */
void sound_user(void);                                 /* the user has just done something in the car that may start music: see keep_radio */
void mic_start(void);
void mic_open(int on);

/* ---- car.c ---- */
void car_start(void);
int  car_known(void);                                  /* 1: day or night and the kind of the driver display have been asked for: a session can begin */
int  car_driving(void);                                /* 1: the car has said that it drives, and that the driver's use of the screen is restricted */
void car_processes(int all);                           /* writes to the log what runs, and looks for the car's own Android Auto */
extern volatile int car_stock_app;
u32 car_process_id(const char *name);                  /* 0: it does not run, or more than once */
void *qvi(const char *name);                           /* a function of QtVictoriaIF.dll */

/* ---- dim.c: the driver display ---- */
void dim_start(void);
void dim_turn_picture(const u8 *p, u32 n);             /* the navigation app's own picture of the next turn, a file; n 0: none */
void dim_cover(const u8 *p, u32 n);                    /* the song's picture, a file; n 0: none */
u32  dim_art(u32 *to, u32 have);                       /* the song's cover for the live map, SONG_ART x SONG_ART points (strip.h): its number, 0 without one. Copied only if it is not the one there, and `to` is not 0 */
void dim_cover_file(char *to, u32 cap);                /* where it is now, "": there is none */
void dim_again(void);                                  /* tell the car once more */

/* ---- map.c: the small map for it ---- */
#define MAP_VIEW AA_MAP_H                              /* the square in the middle of what the phone draws */
#define MAP_SIDE 120                                   /* of the still, a BMP; the car makes 100 of it */
#define MAP_BYTES (54 + MAP_SIDE * MAP_SIDE * 3)
void map_start(int start);
void map_push(const u8 *p, u32 n, int config);
int map_shown(void);
int map_take(u8 *to);                                  /* 1: a new one, MAP_BYTES */
void map_end(void);                                    /* the app closes */

/* ---- plane.c: the live map, on the driver display itself. All on map.c's thread, on an IHU 3.0 cluster.c's, but for the first two. ---- */
typedef struct { const u8 *y, *u, *v; int y_row, uv_row, w, h; } cluster_picture;     /* 4:2:0 in three planes, limited range */
void row_to_bgra(u32 *to, const u8 *y, const u8 *u, const u8 *v, int n);     /* convert.c */
u64 row_differs(const u32 *a, const u32 *b, int n);
u64 row_moved(const u32 *a, const u32 *b, int n, u32 *any);
u32 row_put(u8 *to, u32 *was, const u32 *line, int n, u32 *any, int all);
void plane_check(void);                                /* at the start, as video_check */
void plane_dare(void);
int plane_held(void);                                  /* 1: left alone, as the last run ended while it was starting */
void plane_repair(void);                               /* once Qt is up: what a run that died has left on the driver display */
void plane_crash(void);                                /* from the crash handler */
void plane_stop(void);                                 /* the app closes: nothing goes on the display from now on */
int plane_stopped(void);
int plane_busy(void);                                  /* 1: it has not been given back yet */
int plane_draw(const cluster_picture *p, int turn);   /* turn: with strip.c's card over it. 0: it does not work */
int plane_due(void);                                   /* ms until the picture that is painted already is to be shown; -1: there is none */
int plane_flush(void);                                 /* waits for that and shows it. 0: it does not work, as plane_draw */
void plane_close(void);
void plane_forget(void);
enum { WAY_PLAIN, WAY_ONE, WAY_SMOOTH };                /* how the live map is painted. WAY_PLAIN: not on an IHU 3.0, or map_smooth = 0. WAY_SMOOTH: an IHU 3.0. WAY_ONE: one too, without the memory or the thread for that */
void plane_way(int way);                               /* for the next time it opens; cluster.c's */
u32 plane_wrote(void);                                 /* how much of the picture was written since the last question, in percent */
u32 worked_ms(void);                                   /* how long this thread has had a processor */
/* ---- guide.c: the car's own source for spoken directions, with a volume of its own ---- */
void guide_check(void);                                /* at the start: a run that ended while it was starting is not followed by another try */
void guide_dare(void);                                 /* the setting is chosen anew */
int guide_held(void);
void guide_start(void);                                /* if the setting asks for it; once */
void guide_end(void);
int guide_ready(void);                                 /* 1: it can be asked for */
int guide_begins(void);                                /* 1: it is starting, and may get the program's end in the car's library */
int guide_later(void);                                 /* 1: chosen, but calls.c has that end: with the next start of the app */
int guide_ask(void);                                   /* 1: asked; guide_reply says 1 when it is ours, 2 when refused */
int guide_reply(void);
void guide_refused(void);                              /* not asked again for half a minute */
void guide_silent(void);                              /* it took the samples and played none: not asked again until the setting is chosen anew */
void guide_give_back(void);

/* ---- hud.c: the head-up display ---- */
/* ---- calls.c ---- */
void calls_start(void);                                /* the car is asked for its address in Bluetooth; after guide_start */
void calls_end(void);
const char *calls_car(void);                           /* that address, 0: not known */
void calls_again(void);                                /* look now whether a phone is connected to the car for calls */
int calls_linked(const char *phone);                   /* 1: this phone ("": any) is in the car's Bluetooth for calls, 0: it is not, -1: not known */
int calls_met(void);                                   /* 1: a phone has been in the car's Bluetooth since the app began */
void calls_look(void);                                 /* a session would like to know that: it is looked at more often */
int calls_line(void);                                  /* 1: the program's end in the car's library is its own */
void calls_hear(const u8 *message, u32 n);             /* handed on by guide.c, if that has it */

void hud_check(void);                                  /* at the start, as guide_check */
void hud_dare(void);
void hud_start(void);                                  /* if the setting asks for it; once */
void hud_end(void);

/* ---- radio.c: the car's source of sound, with keep_radio ---- */
void radio_start(void);
void radio_dare(void);
void radio_opened(int on);                             /* the app is on the screen, or not */
int radio_unasked(void);                               /* 1: the sound came to us because the unit opened the app, and is being given back */
int radio_went_on(void);                               /* 1: the car started with this app as its source, as it was shut off, and no other was chosen since */
int radio_state(void);                                 /* whose sound plays: 0 not known or not to be changed, 1 the phone's, 2 the car's */
void radio_pick(int car);                              /* the button for it: 1 the car's, as it played last; 0 this app's */
int radio_take(void);                                  /* 1: the car is asked to make this app its source */
/* ---- wheel.c: the voice button on the steering wheel ---- */
void wheel_start(void);
#ifdef __cplusplus
}
#endif

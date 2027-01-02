/* carlife.h - the head unit's side of Baidu CarLife+ (what Xiaomi CarWith, OPPO Car+, vivo Jovi InCar use for their
 * CarLife connection), without anything of the car or of Windows.
 *
 * The phone is the server: it listens on TCP 7240 (commands), 8240 (H.264), 9240 (media PCM), 9241 (directions PCM),
 * 9242 (voice), 9340 (touch) and 9440 (data). The head unit connects to the phone's address. The handshake runs on the
 * command channel (8-byte header), the media channels use a 12-byte header. See tests/carlife_probe.py for the same
 * sequence in Python, and the credits in THIRD-PARTY.md (protocol knowledge: taksssss/carone, GPL-3.0).
 *
 * Nothing here blocks: the caller reads the sockets and calls cl_frame() with each complete frame. The calls of cl_host
 * are made from the caller's thread(s); the caller keeps its own lock around cl_* calls. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { CL_CMD, CL_VIDEO, CL_MEDIA, CL_TTS, CL_VR, CL_TOUCH, CL_DATA, CL_CHANNELS };

enum cl_stage { CL_IDLE, CL_HELLO, CL_AUTH, CL_ENCRYPT, CL_HANDSHAKE, CL_RUNNING, CL_ENDED, CL_FAILED };
enum cl_ev { CL_EV_STAGE,      /* a: cl_stage, text: why for ENDED/FAILED */
             CL_EV_VIDEO_FMT,  /* a: width, b: height, text: the phone's negotiated format, "%dx%d@%d" */
             CL_EV_AUTH,       /* a: 1 passed, 0 refused */
             CL_EV_AUDIO_FMT,  /* a: which (0 media, 1 directions, 2 voice), b: rate, text "rate/ch/bits" */
             CL_EV_SONG,       /* text: "title\tartist" from 0x10035, if it could be read */
             CL_EV_PLAYING };  /* a: 1 music playing, 0 paused: 0x10026 module 3, 0x30004, and what the car's keys 0x1f / 0x20 set */

typedef struct {
  void *ctx;
  void (*log)(void *ctx, int level, const char *line);          /* level: 0 error, 1 info, 2 detail */
  void (*send)(void *ctx, int ch, const u8 *p, u32 n);          /* one complete frame, header included */
  u32  (*ms)(void *ctx);
  void (*random)(void *ctx, u8 *out, u32 n);
  void (*time_text)(void *ctx, char *out, int cap);             /* "yyyy-MM-dd-HH-mm-ss", local time */
  void (*video_config)(void *ctx, const u8 *annexb, u32 n);     /* SPS/PPS, to be given to the decoder before the next picture */
  void (*video_frame)(void *ctx, const u8 *annexb, u32 n, u32 ts_ms);  /* one complete picture, Annex-B */
  void (*audio)(void *ctx, int stream, const u8 *pcm, u32 n);   /* stream 0: 48 kHz stereo, 1/2: 16 kHz mono, S16LE */
  void (*event)(void *ctx, int ev, int a, int b, const char *text);
} cl_host;

typedef struct {
  int width, height, fps;                                        /* video size asked for in 0x18007 */
  int encryption;                                                /* 1: ask CONTENT_ENCRYPTION=1 (RSA + AES), 0: plaintext */
  int nonce_time;                                                /* 0: "2.0;" + 32 hex (Car+), 1: "2.0;yyyy-MM-dd-HH-mm-ss" (CarLife) */
} cl_config;

typedef struct carlife carlife;

carlife *cl_new(const cl_host *host, const cl_config *cfg, void *(*alloc)(size_t), void (*free_mem)(void *));
void cl_free(carlife *c);
void cl_open(carlife *c);                                        /* the sockets are connected: send 0x18001 and let the phone talk */
void cl_frame(carlife *c, int ch, u32 msgid, const u8 *body, u32 n, u32 ts);  /* one complete frame's body */
void cl_tick(carlife *c);
void cl_touch(carlife *c, int kind, int x, int y);               /* kind 0 down, 1 up, 2 move; x, y in video pixels */
void cl_key(carlife *c, int aa_key);                             /* AA_KEY_*: PLAY_PAUSE, NEXT, PREVIOUS, HOME, BACK */
int  cl_pause(carlife *c);                                       /* the car took its sound: pause the phone if it plays; 1: it was told */
int  cl_play(carlife *c);                                        /* the car's sound is ours again: play on if the car had paused it; 1: it was told */
int  cl_playing(const carlife *c);                               /* 1: music plays (0x10026 module 3), as far as it is known */
void cl_video_again(carlife *c);                                 /* the decoder starts anew: ask for a key picture if it could be pushed */
void cl_drop(carlife *c, const char *why);                       /* the caller's side of the link has ended */
int  cl_stage(const carlife *c);
int  cl_running(const carlife *c);                               /* 1: the handshake is over */
int  cl_needs_key(const carlife *c);                             /* 1: a decoder restarted, waiting for an IDR */
void cl_clear_key(carlife *c);
u32  cl_video_w(const carlife *c);
u32  cl_video_h(const carlife *c);

#ifdef __cplusplus
}
#endif

/* join.h - what a phone and a head unit say to each other over Bluetooth before Android Auto runs over Wi-Fi.
 * Neither Windows nor a C library is needed, so that a PC can test it. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
/* [length u16][type u16][protobuf], both numbers with the high byte first; the length is that of the protobuf */
enum { JOIN_START = 1, JOIN_ASKS = 2, JOIN_NETWORK = 3, JOIN_VERSION = 5, JOIN_STATUS = 6, JOIN_STARTED = 7, JOIN_PING = 8, JOIN_PONG = 9 };
enum { JOIN_MOST = 1024 };                             /* the longest protobuf a phone takes */

typedef struct { u8 b[2 * (JOIN_MOST + 4)]; u32 n; } join_stream;
int join_put(join_stream *s, const u8 *p, u32 n);      /* 0: this is no such conversation; nothing more can be read from it */
int join_next(join_stream *s, int *type, u8 *body, u32 *n);     /* 1: a message; body has room for JOIN_MOST */

/* each returns the length of the message, 0: it does not fit */
int join_start(u8 *out, int cap, const char *ip, int port);
int join_network(u8 *out, int cap, const char *name, const char *key, const u8 *mac);     /* mac: 6 bytes, or 0 for none */
int join_pong(u8 *out, int cap, const u8 *body, u32 n);
int join_status(const u8 *body, u32 n, int field);     /* 0 is good */
const char *join_meaning(int status);

void mac_text(char out[18], const u8 mac[6]);
int mac_read(u8 mac[6], const char *t, u32 n);         /* twelve digits, with or without : or - between them. 1: it is the address of one radio */
#ifdef __cplusplus
}
#endif

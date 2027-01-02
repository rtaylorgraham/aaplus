/* join.c - see join.h. The messages are those of the phone's own side as several open projects have read them (docs/WIRELESS.md). */
#include "join.h"

int join_put(join_stream *s, const u8 *p, u32 n)
{
  if (n > sizeof s->b - s->n) return 0;
  memcpy(s->b + s->n, p, n);
  s->n += n;
  return s->n < 2 || (u32)(s->b[0] << 8 | s->b[1]) <= JOIN_MOST;
}

int join_next(join_stream *s, int *type, u8 *body, u32 *n)
{
  if (s->n < 4) return 0;
  u32 len = (u32)(s->b[0] << 8 | s->b[1]);
  if (len > JOIN_MOST || s->n < 4 + len) return 0;
  *type = s->b[2] << 8 | s->b[3];
  *n = len;
  memcpy(body, s->b + 4, len);
  s->n -= 4 + len;
  memmove(s->b, s->b + 4 + len, s->n);
  return 1;
}

static int closed(u8 *out, const pbw *w, int type)
{
  if (w->n < 0 || w->n > JOIN_MOST) return 0;
  out[0] = (u8)(w->n >> 8); out[1] = (u8)w->n; out[2] = (u8)(type >> 8); out[3] = (u8)type;
  return w->n + 4;
}

int join_start(u8 *out, int cap, const char *ip, int port)
{
  pbw w;
  if (cap < 5) return 0;
  pb_init(&w, out + 4, cap - 4);
  pb_str(&w, 1, ip); pb_int(&w, 2, port);
  return closed(out, &w, JOIN_START);
}

int join_network(u8 *out, int cap, const char *name, const char *key, const u8 *mac)
{
  char text[18];
  pbw w;
  if (cap < 5) return 0;
  pb_init(&w, out + 4, cap - 4);
  pb_str(&w, 1, name); pb_str(&w, 2, key);
  if (mac) { mac_text(text, mac); pb_str(&w, 3, text); }     /* without one the phone has only the name to go by */
  pb_int(&w, 4, 8);                                    /* WPA2, personal */
  pb_int(&w, 5, 1);                                    /* a network that is on only while a phone needs it: as it was seen to work in a car */
  return closed(out, &w, JOIN_NETWORK);
}

int join_pong(u8 *out, int cap, const u8 *body, u32 n)
{
  if (n > JOIN_MOST || cap < (int)n + 4) return 0;
  out[0] = (u8)(n >> 8); out[1] = (u8)n; out[2] = 0; out[3] = JOIN_PONG;
  memcpy(out + 4, body, n);
  return (int)n + 4;
}

int join_status(const u8 *body, u32 n, int field) { return (int)(u32)pb_get(body, n, field, 0); }

const char *join_meaning(int s)
{
  switch (s) {
  case 0: return "good";
  case 1: return "it was not asked for";
  case -1: return "no version in common";
  case -2: case -8: return "it cannot use the hotspot's channel";
  case -3: return "name, password or address of the hotspot are not accepted";
  case -4: return "it runs already";
  case -5: case -10: return "the phone's Wi-Fi is off";
  case -6: return "not yet";
  case -7: return "the unit's address is not accepted";
  case -9: return "look at the phone";
  case -11: return "it does not see a hotspot with this name and address";
  }
  return "not known";
}

void mac_text(char out[18], const u8 mac[6])
{
  static const char digit[] = "0123456789ABCDEF";
  for (int i = 0; i < 6; i++) { out[3 * i] = digit[mac[i] >> 4]; out[3 * i + 1] = digit[mac[i] & 15]; out[3 * i + 2] = i < 5 ? ':' : 0; }
}

int mac_read(u8 mac[6], const char *t, u32 n)
{
  u32 k = 0;
  memset(mac, 0, 6);
  for (u32 i = 0; i < n; i++) {
    char c = t[i];
    int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (v < 0) { if ((c == ':' || c == '-') && k && !(k & 1)) continue; return 0; }
    if (k == 12) return 0;
    mac[k / 2] = (u8)(mac[k / 2] << 4 | v);
    k++;
  }
  return k == 12 && !(mac[0] & 1) && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]);     /* odd: an address of many */
}

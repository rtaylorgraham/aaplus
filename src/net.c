/* net.c - the way to the phone without a cable: TCP over a Wi-Fi network that both are in.
 *
 * Android Auto on the phone can wait for a head unit: "Start head unit server" in its developer menu, port 5277. The protocol is the
 * same as on the cable, and the head unit speaks first there too. The car joins the phone's hotspot, so the phone is the network's
 * gateway; a connectivity module between the two hides the phone, and then the unit finds it two hops out. For any other network the
 * phone's address can be given in settings.txt (phone_address).
 *
 * The start that a phone does by itself needs a service of its own in the car's Bluetooth: service/wireless.c has it. A phone it has met
 * joins the car's hotspot and connects to us, see net_guest at the end. */
#include "unit.h"
#include "together.h"

#define PORT 5277
#define FIONBIO 0x8004667Eu
#define NONE 0xFFFFFFFFu
#define MODULE 0x012012C6u                             /* 198.18.32.1, in the network's order */
typedef struct { u32 count, s[64]; } set;
typedef struct { WORD family, port; u32 ip; u32 zero[2]; } address;
typedef struct { u8 ttl, tos, flags, len; u8 *opts; } ip_opt;    /* IP_OPTION_INFORMATION for IcmpSendEcho; only the ttl is set */
static struct {
  int tried, ok;
  int (*startup)(WORD, void *), (*error)(void);
  u32 (*socket)(int, int, int);
  int (*connect)(u32, const void *, int), (*send)(u32, const void *, int, int), (*recv)(u32, void *, int, int), (*close)(u32);
  int (*select)(int, set *, set *, set *, const long *), (*ioctl)(u32, long, u32 *), (*option)(u32, int, int, const void *, int), (*get_option)(u32, int, int, void *, int *);
  DWORD (*adapters)(void *, DWORD *);
  HANDLE (*icmp_open)(void);
  DWORD (*icmp_echo)(HANDLE, u32, void *, WORD, void *, void *, DWORD, DWORD);
  int (*icmp_close)(HANDLE);
  int (*bind)(u32, const void *, int), (*listen)(u32, int);
  u32 (*accept)(u32, void *, int *);
} n;
static volatile u32 sock = NONE;
static volatile int sock_users;
static u32 disc_ip;                                    /* the phone found two hops out */

static u32 sock_acquire(void)
{
  __atomic_add_fetch(&sock_users, 1, __ATOMIC_SEQ_CST);
  u32 s = __atomic_load_n(&sock, __ATOMIC_SEQ_CST);
  if (s == NONE) { __atomic_sub_fetch(&sock_users, 1, __ATOMIC_SEQ_CST); return NONE; }
  return s;
}
static void sock_release(void) { __atomic_sub_fetch(&sock_users, 1, __ATOMIC_SEQ_CST); }

static void load(void)
{
  static u8 data[1024];
  if (n.tried) return;
  n.tried = 1;
  HANDLE w = dll_load("ws2.dll"), i = dll_load("iphlpapi.dll");
  n.startup = dll_function(w, "WSAStartup"); n.error = dll_function(w, "WSAGetLastError"); n.socket = dll_function(w, "socket"); n.connect = dll_function(w, "connect");
  n.send = dll_function(w, "send"); n.recv = dll_function(w, "recv"); n.close = dll_function(w, "closesocket"); n.select = dll_function(w, "select");
  n.ioctl = dll_function(w, "ioctlsocket"); n.option = dll_function(w, "setsockopt"); n.get_option = dll_function(w, "getsockopt");
  n.adapters = dll_function(i, "GetAdaptersInfo");
  n.icmp_open = dll_function(i, "IcmpCreateFile"); n.icmp_echo = dll_function(i, "IcmpSendEcho"); n.icmp_close = dll_function(i, "IcmpCloseHandle");
  n.bind = dll_function(w, "bind"); n.listen = dll_function(w, "listen"); n.accept = dll_function(w, "accept");
  if (!n.startup || !n.error || !n.socket || !n.connect || !n.send || !n.recv || !n.close || !n.select || !n.ioctl || !n.option || !n.get_option) return;
  int e = n.startup(0x0202, data);
  LOG("[net] the network is ready: %d (0 is good)", e);
  n.ok = !e;
}

static int parse(const char *t, u32 *ip)               /* "1.2.3.4", in the order of the network */
{
  u32 out = 0;
  for (int i = 0; i < 4; i++) {
    u32 v = 0; int d = 0;
    for (; *t >= '0' && *t <= '9'; t++, d++) v = v * 10 + (u32)(*t - '0');
    if (!d || d > 3 || v > 255 || *t != (i < 3 ? '.' : 0)) return 0;
    if (i < 3) t++;
    out |= v << 8 * i;
  }
  *ip = out;
  return out != 0;
}

/* the gateways of the networks the unit is in; what they are goes to the log whenever it changes */
static int gateways(u32 *ip, int most)
{
  static u8 b[16384];
  static u32 seen;
  DWORD size = sizeof b;
  int count = 0;
  u32 sum = 1;
  if (!n.adapters || n.adapters(b, &size)) return 0;
  for (int pass = 0; pass < 2; pass++) {
    int left = 24;
    for (const u8 *a = b; a && left--; a = *(u8 *const *)(const void *)a) {     /* IP_ADAPTER_INFO */
      const char *own = (const char *)a + 0x1B0, *gate = (const char *)a + 0x1D8;
      u32 g = 0, o = 0;
      parse(own, &o); parse(gate, &g);
      if (!pass) { sum = sum * 31 + o * 7 + g; if (g && o && count < most) ip[count++] = g; }
      else LOG("[net]   kind %u, address %s, gateway %s", *(const u32 *)(const void *)(a + 0x1A0), o ? "yes" : "none", g ? "yes" : "none");     /* no addresses and no names in the log */
    }
    if (sum == seen) break;
    seen = sum;
    if (!pass) LOG("[net] the unit's networks:");
  }
  return count;
}

static const char *meaning(int e)
{
  return e == 10061 ? "refused: the phone is there, but its head unit server is not started" : e == 10060 || e == -2 ? "no answer" : e == 10013 ? "this unit's firewall does not permit it"
       : e == 10050 || e == 10051 || e == 10065 ? "no way there" : "failed";
}

static int ready_to(u32 s, int write, u32 ms)          /* 1 ready, 0 not yet, -1 error */
{
  set a = { 1, { s } }, bad = { 1, { s } };
  long t[2] = { (long)(ms / 1000), (long)(ms % 1000 * 1000) };
  int r = n.select(0, write ? 0 : &a, write ? &a : 0, &bad, t);
  return r < 0 || (r && !a.count) ? -1 : r > 0;
}

static void quick(u32 s)
{
  int one = 1, room = 256 * 1024;
  n.option(s, 6, 1, &one, 4);                          /* TCP_NODELAY: a touch must not wait for more */
  n.option(s, 0xFFFF, 0x1002, &room, 4);               /* SO_RCVBUF */
}

static u32 try_to(u32 ip, int port, u32 ms, int *why)
{
  address a = { 2, (WORD)(port >> 8 | (port & 255) << 8), ip, { 0, 0 } };
  u32 on = 1;
  u32 s = n.socket(2, 1, 6);
  *why = 0;
  if (s == NONE) { *why = n.error(); return NONE; }
  n.ioctl(s, (long)FIONBIO, &on);
  if (n.connect(s, &a, 16)) {
    *why = n.error();
    if (*why == 10035) {                               /* under way */
      int r = ready_to(s, 1, ms), e = 0, len = 4;
      *why = r > 0 ? 0 : -2;
      if (r) { if (!n.get_option(s, 0xFFFF, 0x1007, &e, &len) && e) *why = e; else if (r < 0) *why = -3; }
    }
  }
  if (*why) { n.close(s); return NONE; }
  quick(s);
  return s;                                            /* it stays non-blocking */
}

/* The unit's firewall stops an app's connections with 10013. The rule of firewall.c should do for one inside the Wi-Fi network.
 * If it does not, the address is registered with the unit's framework as well: first in the form that is known to work, then with
 * our own port. Not before it is needed: the framework may connect by itself, and the phone's server takes one visitor at a time. */
static u32 open_to(u32 ip, u32 ms, int *why)
{
  static int way;                                      /* what has worked: 0 the rule alone, 1 and 2 registered */
  static u32 way_ip;
  const u8 *p = (const u8 *)&ip;
  char host[40];
  firewall_permit(PORT);
  if (way_ip != ip) way = 0;
  u32 s = try_to(ip, PORT, ms, why);
  for (int i = 1; s == NONE && *why == 10013 && i <= 2; i++) {
    if (way) i = way;                                  /* it was given back meanwhile: the same once more */
    fmt(host, sizeof host, i == 1 ? "%d.%d.%d.%d" : "%d.%d.%d.%d:5277", p[0], p[1], p[2], p[3]);
    LOG("[net] the unit's firewall refuses: registering the phone's address, way %d", i);
    if (permit_ask(host)) s = try_to(ip, PORT, ms, why);
    if (s != NONE || *why != 10013) { way = i; way_ip = ip; LOG("[net] way %d has opened it", i); }
    else if (way) { way = 0; break; }
  }
  return s;
}

static int is_internal(u32 ip) { return (ip & 0xFFFF) == 0x12C6; }   /* 198.18.x.x in the network's order: the module's own bus */
static int is_private(u32 ip) { u32 a = ip & 255, b = ip >> 8 & 255; return a == 10 || (a == 192 && b == 168) || (a == 172 && (b & 0xF0) == 16); }      /* a hotspot's; not a router of the car's own mobile network */

/* When a connectivity module hides the phone, the unit's one gateway is the module and the phone's address is not to be seen. But the
 * phone is the unit's second hop to the internet: an echo whose time-to-live is two is dropped at the phone, which names itself in the
 * answer that comes back. One echo out, no address in the log. Returns the phone's address (in the network's order, ready for a
 * socket) when a hop past the module answers, or 0. */
static u32 discover_phone(void)
{
  static u8 request[32] __attribute__((aligned(8)));
  static u32 answer[128] __attribute__((aligned(8)));  /* ICMP_ECHO_REPLY: the hop that dropped the echo, then why */
  ip_opt opt = { 2, 0, 0, 0, 0 };                      /* time-to-live 2 */
  HANDLE h;
  u32 found = 0;
  if (!n.icmp_open || !n.icmp_echo || !n.icmp_close) return 0;
  h = n.icmp_open();
  if (!h || h == (HANDLE)NONE) return 0;
  if (n.icmp_echo(h, 0x08080808u, request, sizeof request, &opt, answer, sizeof answer, 1000) >= 1 && answer[1] == 11013 && is_private(answer[0])) found = answer[0];
  n.icmp_close(h);
  return found;
}

static int add_ip(u32 *ip, int count, int room, u32 c) /* append c if there is room and it is not there yet; the new count */
{
  if (!c || count >= room) return count;
  for (int i = 0; i < count; i++) if (ip[i] == c) return count;
  ip[count++] = c;
  return count;
}

/* A phone that makes its own hotspot answers at the network's gateway, which GetAdaptersInfo gives when the unit is on that network
 * itself. When a connectivity module sits between the two (seen in a car: the unit's one gateway is the module at 198.18.32.1, and the
 * phone's hotspot is on the far side of it), the phone is found two hops out (discover_phone above); failing that, its usual gateway
 * address is worth trying on its own. Android's hotspot hands out 192.168.43.1 and steps the third number up when that network is
 * taken; other phones want phone_address in the settings.
 * An address that does not answer takes 2.5 s, and a cable that is plugged in is not seen for as long. So of the guesses only one is
 * tried in a round, and for 1 s. The echo is sent anew in every round while it is answered, as the phone may have changed since, and every 15 s while it is not. */
static const char *const known_phone[] = { "192.168.43.1", "192.168.44.1", "192.168.45.1" };
enum { TRACE_MS = 15000, WAIT = 2500, WAIT_GUESS = 1000 };

/* looks for a phone that waits; 1: connected. Otherwise `text` says how it stands, "" with no network at all */
int net_find(char *text, int cap)
{
  u32 ip[12], gate[6], guess[10];
  int count = 0, sure, guesses = 0, internal = 0, gw, e, room = (int)(sizeof ip / sizeof *ip) - 1;
  static u32 told_ip[8], traced_at; static int told_e[8], told_at, turn, traced;
  text[0] = 0;
  load();
  if (!n.ok) return 0;
  if (g_set.phone_address[0]) {
    u32 a;
    if (parse(g_set.phone_address, &a)) count = add_ip(ip, count, room, a);
    else { fmt(text, cap, "phone_address in the settings is not an address."); return 0; }
  }
  gw = gateways(gate, (int)(sizeof gate / sizeof *gate));
  for (int i = 0; i < gw; i++) if (is_internal(gate[i])) internal = 1;
  if (internal && !count) {                            /* a module hides the phone: find it two hops out, and try it first */
    if (!traced || disc_ip || GetTickCount() - traced_at >= TRACE_MS) {
      u32 was = disc_ip;
      disc_ip = discover_phone();
      traced = 1; traced_at = GetTickCount();
      if (disc_ip && disc_ip != was) LOG("[net] the phone sits past the module; found it two hops out");
    }
    count = add_ip(ip, count, room, disc_ip);
    for (int k = 0; k < (int)(sizeof known_phone / sizeof *known_phone); k++) { u32 c; if (parse(known_phone[k], &c)) guesses = add_ip(guess, guesses, 10, c); }
  }
  for (int i = 0; i < gw; i++) if (!is_internal(gate[i])) count = add_ip(ip, count, room, gate[i]); else guesses = add_ip(guess, guesses, 10, gate[i]);     /* a phone that is the gateway; or the module */
  sure = count;
  if (guesses) count = add_ip(ip, count, room + 1, guess[turn++ % guesses]);
  for (int i = 0; i < count; i++) {
    u32 s = open_to(ip[i], i < sure ? WAIT : WAIT_GUESS, &e);
    if (s != NONE) {
      LOG("[net] connected to the phone's head unit server");
      __atomic_store_n(&sock, s, __ATOMIC_RELEASE); turn = 0; memset(told_ip, 0, sizeof told_ip);
      return 1;
    }
    int k = 0;
    while (k < 8 && told_ip[k] != ip[i]) k++;
    if (k == 8) { k = told_at++ % 8; told_ip[k] = ip[i]; told_e[k] = 0; }
    if (told_e[k] != e) { told_e[k] = e; LOG("[net] network %d, port %d: %s, error %d", i + 1, PORT, meaning(e), e); }
    if (!text[0] || e == 10061) {
      if (e == 10061) fmt(text, cap, "The phone is on the Wi-Fi. On it, open Android Auto's settings, menu: Start head unit server.");
      else fmt(text, cap, tr("Wi-Fi: %s (error %d)."), tr(meaning(e)), e);
    }
  }
  return 0;
}

int net_open(void) { return __atomic_load_n(&sock, __ATOMIC_ACQUIRE) != NONE; }
int net_read(u8 *p, int cap, u32 ms)                   /* bytes, 0 nothing yet, -1 it is over */
{
  if (!n.ok) return -1;
  if (cap <= 0) return 0;
  u32 s = sock_acquire();
  if (s == NONE) return -1;
  int out = -1, r = ready_to(s, 0, ms);
  if (!r) out = 0;
  else {
    int k = r < 0 ? -1 : n.recv(s, p, cap, 0);
    if (k > 0) out = k;
    else {
      int e = k ? n.error() : 0;
      if (e == 10035) out = 0;
      else LOG("[net] the connection has ended: %s, error %d", k ? "broken" : "closed by the phone", e);
    }
  }
  sock_release();
  return out;
}
int net_write(const u8 *p, int len)                    /* bytes taken, -1 it is over */
{
  if (!n.ok) return -1;
  if (len <= 0) return 0;
  u32 s = sock_acquire();
  if (s == NONE) return -1;
  int out = -1, r = ready_to(s, 1, 500);
  if (r <= 0) out = r;
  else {
    int k = n.send(s, p, len, 0);
    if (k >= 0) out = k;
    else {
      int e = n.error();
      if (e == 10035) out = 0;
      else LOG("[net] sending failed, error %d", e);
    }
  }
  sock_release();
  return out;
}
void net_close(void)
{
  u32 s = __atomic_exchange_n(&sock, NONE, __ATOMIC_SEQ_CST);
  if (s == NONE) return;
  int i = 0;
  for (; i < 60 && __atomic_load_n(&sock_users, __ATOMIC_SEQ_CST) > 0; i++) Sleep(10);
  if (i == 60 && __atomic_load_n(&sock_users, __ATOMIC_SEQ_CST) > 0) LOGE("[net] closing socket with active user after 600 ms");
  n.close(s);
}

/* ---- CarLife: the phone listens on seven ports (7240 .. 9440) and the head unit connects to each ----
 * All sockets here are non-blocking. The caller keeps the descriptors and reads with cl_net_recv after cl_net_wait. */
static u32 permit_open(u32 ip, int port, u32 ms, int *why)
{
  u32 s = try_to(ip, port, ms, why);
  if (s == NONE && *why == 10013) {                    /* the unit's firewall refuses: register the phone as with port 5277 */
    const u8 *p = (const u8 *)&ip;
    char host[48];
    firewall_permit(port);
    fmt(host, sizeof host, "%d.%d.%d.%d", p[0], p[1], p[2], p[3]);
    LOG("[net] the unit's firewall refuses port %d: registering the phone's address", port);
    if (permit_ask(host)) s = try_to(ip, port, ms, why);
    if (s == NONE && *why == 10013) {
      fmt(host, sizeof host, "%d.%d.%d.%d:%d", p[0], p[1], p[2], p[3], port);
      if (permit_ask(host)) s = try_to(ip, port, ms, why);
    }
  }
  return s;
}

/* one port of the phone; NONE if it could not be reached, *why says why */
u32 cl_net_dial(u32 ip, int port, u32 ms, int *why)
{
  load();
  *why = 0;
  if (!n.ok) { *why = -1; return NONE; }
  firewall_permit(port);
  return permit_open(ip, port, ms, why);
}
int cl_net_recv(u32 s, void *p, int cap)              /* > 0 bytes, 0 nothing yet, -1 closed or broken */
{
  if (!n.ok || s == NONE || cap <= 0) return -1;
  int k = n.recv(s, p, cap, 0);
  if (k > 0) return k;
  if (k == 0) return -1;
  int e = n.error();
  return e == 10035 || e == 10004 ? 0 : -1;
}
int cl_net_send(u32 s, const void *p, int len, u32 ms) /* bytes taken, -1 broken */
{
  const u8 *b = (const u8 *)p;
  int sent = 0;
  u32 start = GetTickCount();
  if (!n.ok || s == NONE) return -1;
  while (sent < len) {
    int k = n.send(s, b + sent, len - sent, 0);
    if (k > 0) { sent += k; continue; }
    if (k < 0) {
      int e = n.error();
      if (e == 10035 || e == 10004) {
        u32 used = GetTickCount() - start;
        if (used >= ms) break;
        int r = ready_to(s, 1, ms - used);
        if (r <= 0) { if (r < 0) return -1; break; }
        continue;
      }
      return -1;
    }
  }
  return sent;
}
void cl_net_close(u32 s) { if (n.ok && s != NONE) n.close(s); }
int cl_net_wait(const u32 *s, int how_many, u32 *ready, int most, u32 ms)
{
  set rd;
  if (!n.ok || how_many <= 0) return 0;
  rd.count = 0;
  for (int i = 0; i < how_many && rd.count < 64; i++) if (s[i] != NONE) rd.s[rd.count++] = s[i];
  if (!rd.count) return 0;
  long t[2] = { (long)(ms / 1000), (long)(ms % 1000 * 1000) };
  int r = n.select(0, &rd, 0, 0, t);
  if (r <= 0) return 0;
  int out = 0;
  for (u32 i = 0; i < rd.count && out < most; i++) ready[out++] = rd.s[i];
  return out;
}

/* ---- discovery for CarLife ---- */
static int probe_one(u32 ip, int *why) { int e = 0; u32 s = permit_open(ip, 7240, 700, &e); if (why) *why = e; if (s == NONE) return 0; n.close(s); return 1; }

/* parallel probes of up to 48 addresses for port 7240; 1 and *hit when one answers */
static int probe_many(const u32 *ip, int count, u32 ms, u32 *hit)
{
  static u32 so[48], at[48];
  int ns = 0;
  u32 on = 1;
  for (int i = 0; i < count && ns < 48; i++) {
    if (!ip[i]) continue;
    u32 s = n.socket(2, 1, 6);
    if (s == NONE) continue;
    n.ioctl(s, (long)FIONBIO, &on);
    address a = { 2, (WORD)((7240 >> 8) | ((7240 & 255) << 8)), ip[i], { 0, 0 } };
    int c = n.connect(s, &a, 16), e = c ? n.error() : 0;
    if (!c) { *hit = ip[i]; n.close(s); for (int k = 0; k < ns; k++) n.close(so[k]); return 1; }
    if (e == 10035) { so[ns] = s; at[ns] = ip[i]; ns++; }
    else n.close(s);
  }
  if (!ns) return 0;
  u32 start = GetTickCount();
  while (ns > 0 && GetTickCount() - start < ms) {
    set wr, ex;
    wr.count = 0; ex.count = 0;
    for (int i = 0; i < ns && i < 64; i++) { wr.s[wr.count++] = so[i]; ex.s[ex.count++] = so[i]; }
    u32 gone = GetTickCount() - start;
    if (gone >= ms) break;                             /* or what is left would be a huge number */
    long t[2] = { 0, (long)((ms - gone) * 1000) };
    int r = n.select(0, 0, &wr, &ex, t);
    if (r <= 0) break;
    for (int k = 0; k < ns; k++) {
      int ready = 0;
      for (u32 j = 0; j < wr.count; j++) if (wr.s[j] == so[k]) ready = 1;
      for (u32 j = 0; j < ex.count; j++) if (ex.s[j] == so[k]) ready = 1;
      if (!ready) continue;
      int err = 1, len = 4;
      n.get_option(so[k], 0xFFFF, 0x1007, &err, &len);
      if (!err) {
        *hit = at[k];
        for (int i = 0; i < ns; i++) n.close(so[i]);
        return 1;
      }
      n.close(so[k]);
      so[k] = so[ns - 1]; at[k] = at[ns - 1]; ns--; k--;
    }
  }
  for (int i = 0; i < ns; i++) n.close(so[i]);
  return 0;
}

static int scan_subnet(u32 around, u32 *hit)
{
  if (!is_private(around)) return 0;
  u32 base = around & 0x00FFFFFFu;                     /* the address is in network order: the last number is the high byte */
  u32 batch[48];
  for (int first = 1; first <= 254; first += 48) {
    int n_ = 0;
    for (int i = first; i <= 254 && i < first + 48; i++) batch[n_++] = base | (u32)i << 24;
    if (probe_many(batch, n_, 350, hit)) return 1;
  }
  return 0;
}

/* Looks for a phone whose CarLife command port 7240 is open. 1: *ip holds it.
 * First the addresses that are known (phone_address, a phone behind the connectivity module, the gateway), then a scan of
 * the gateway's /24. text is a short reason for the screen when nothing was found. */
int cl_net_find(u32 *ip, char *text, int cap)
{
  static u32 told_ip[8], seen_at; static int told_e[8], told_at, traced;
  u32 cand[16], gate[6], scan[6], disc = 0;
  int nc = 0, ng, nscan = 0, internal = 0, tried = 0;
  text[0] = 0;
  load();
  if (!n.ok) { fmt(text, cap, tr("Wi-Fi is not ready.")); return 0; }
  firewall_permit(7240);
  if (g_set.phone_address[0]) {
    u32 a;
    if (parse(g_set.phone_address, &a)) cand[nc++] = a;
    else { fmt(text, cap, tr("phone_address in the settings is not an address.")); return 0; }
  }
  ng = gateways(gate, (int)(sizeof gate / sizeof *gate));
  for (int i = 0; i < ng; i++) if (is_internal(gate[i])) internal = 1;
  if (internal) {
    if (!traced || disc || GetTickCount() - seen_at >= TRACE_MS) {
      u32 was = disc_ip;
      disc_ip = discover_phone();
      if (!traced || disc_ip != was) { traced = 1; seen_at = GetTickCount(); if (disc_ip) LOG("[net] the phone sits past the module; found it two hops out"); }
    }
    disc = disc_ip;
    if (disc && nc < 16) cand[nc++] = disc;
    for (int k = 0; k < (int)(sizeof known_phone / sizeof *known_phone) && nc < 16; k++) { u32 c; if (parse(known_phone[k], &c)) cand[nc++] = c; }
    if (disc) scan[nscan++] = disc;
    else for (int k = 0; k < (int)(sizeof known_phone / sizeof *known_phone) && nscan < 6; k++) { u32 c; if (parse(known_phone[k], &c)) scan[nscan++] = c; }
  }
  for (int i = 0; i < ng && nc < 16; i++) if (!is_internal(gate[i])) { cand[nc++] = gate[i]; if (nscan < 6) scan[nscan++] = gate[i]; }
  for (int i = 0; i < nc; i++) {
    int e = 0;
    if (probe_one(cand[i], &e)) {
      *ip = cand[i];
      return 1;
    }
    tried = 1;
    int k = 0;
    while (k < 8 && told_ip[k] != cand[i]) k++;
    if (k == 8) { k = told_at++ % 8; told_ip[k] = cand[i]; told_e[k] = -999; }
    if (told_e[k] != e) { told_e[k] = e; LOG("[net] CarLife, network %d, port 7240: %s, error %d", i + 1, e == 10061 ? "refused" : meaning(e), e); }
    if (e == 10061) fmt(text, cap, tr("The phone is on the Wi-Fi, but it does not listen for CarLife. Open CarLife / Car+ / CarWith on the phone and choose the wireless connection to this car."));
    else if (!text[0]) fmt(text, cap, tr("Wi-Fi: %s (error %d)."), tr(meaning(e)), e);
  }
  if (!tried && !text[0]) fmt(text, cap, tr("The car is not in a Wi-Fi network. Join the phone's hotspot, or put the phone in the car's hotspot."));
  for (int i = 0; i < nscan; i++) {
    u32 hit = 0;
    if (scan_subnet(scan[i], &hit)) { *ip = hit; return 1; }
  }
  if (!text[0]) fmt(text, cap, tr("No phone with CarLife on this Wi-Fi network. Open CarLife / Car+ / CarWith on the phone and choose the wireless connection to this car."));
  return 0;
}

/* ---- a phone that comes by itself ---- */
static together *us; static volatile u32 us_seen;       /* when the service was last seen alive */
static u32 ago(u32 t) { int d = (int)(GetTickCount() - t); return d < 0 ? 0 : (u32)d; }     /* one kept as `now | 1` may be 1 ms ahead */
static int shared(void)                                /* 1: the service that meets phones runs */
{
  static u32 looked, alive, alive_at;
  u32 now = GetTickCount();
  if (!us) {
    if (looked && ago(looked) < 2000) return 0;
    looked = now | 1;
    SetLastError(0);
    HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4, 0, sizeof *us, TOGETHER);
    int there = GetLastError() == 183;                 /* only what the service has made: without it nothing is left behind */
    if (m && there) us = MapViewOfFile(m, 6, 0, 0, 0);
    if (!us) { if (m) CloseHandle(m); return 0; }
    us->listens = us->session = us->arrived = 0;       /* what an earlier run of the app has left */
  }
  if (us->alive != alive) { alive = us->alive; alive_at = us_seen = now | 1; }
  return alive_at && ago(alive_at) < 15000;           /* it may be waiting for the car's module */
}

/* That service is started by the unit, with the car. Where the unit does not do it (Homebrew takes that away after a bad start), the app
 * starts it: it then runs as long as the app does, see service/service.c. The unit gets its time first, as there is to be one only. */
static volatile int air_is, forced;                    /* AIR_...; the button was tapped while it did not run */
int net_air(void) { return air_is; }
static void service_look(void)
{
  static int there = -1, times;
  static u32 begun, at;
  wchar_t w[320];
  u32 now = GetTickCount();
  if (there < 0) { wsprintfW(w, L"%sAAProdigyWireless.exe", g_app); there = ihu_file_exists(w); begun = now; }
  if (!there) return;                                  /* a package without it */
  if (shared()) {
    if (air_is != AIR_RUNS) LOG("[net] the service that meets phones runs");
    air_is = AIR_RUNS; at = 0;                         /* the tries are not forgotten: three in one run of the app, whatever ends them */
    if (forced) { forced = 0; us->tries++; LOG("[net] it is told to try now"); }
    return;
  }
  if (at && ago(at) < 25000) return;                   /* it needs a few seconds until it is seen */
  if (at && air_is != AIR_FAILED) { air_is = AIR_FAILED; forced = 0; LOG("[net] it has not come up"); }
  if (forced && times >= 3) times = 0;
  if (now < 100000 || ago(begun) < (forced ? 3000 : 20000)) { air_is = AIR_STARTS; return; }
  if (times >= 3 || (at && !forced && ago(at) < 60000)) return;
  times++; at = now | 1;
  wsprintfW(w, L"%sAAProdigyWireless.exe", g_app);
  int ok = ihu_spawn(w, 0);
  air_is = ok ? AIR_STARTS : AIR_FAILED;
  LOG("[net] the unit has not started the service that meets phones: started here, try %d: %d, error %u", times, ok, ok ? 0 : GetLastError());
}

int net_guest(void)
{
  static u32 ear = NONE, asked;
  service_look();
  if (!shared()) return 0;
  load();
  if (!n.ok || !n.bind || !n.listen || !n.accept) return 0;
  if (ear == NONE) {
    if (asked && ago(asked) < 5000) return 0;
    asked = GetTickCount() | 1;
    address a = { 2, (WORD)(AIR_PORT >> 8 | (AIR_PORT & 255) << 8), 0, { 0, 0 } };
    u32 on = 1, s = n.socket(2, 1, 6);
    int rule = firewall_rule(1, 6, AIR_PORT), e = 0, room = 256 * 1024;
    if (s == NONE) return 0;
    firewall_rule(2, 6, AIR_PORT);                     /* seen to work in a car with leave in both directions; the first alone may do */
    n.option(s, 0xFFFF, 0x1002, &room, 4);             /* before listen: the first answer to a phone says how much it may send ahead */
    if (n.bind(s, &a, 16) || n.listen(s, 2) || n.ioctl(s, (long)FIONBIO, &on)) e = n.error();
    LOG("[net] waiting for phones at port %d: %d, leave %x (0 is good)", AIR_PORT, e, rule);
    if (e) { n.close(s); return 0; }
    ear = s;
    us->listens = 1;
  }
  for (;;) {                                           /* the newest one: a phone that has tried twice speaks on its last connection only */
    address who; int len = 16; u32 on = 1;
    u32 s = n.accept(ear, &who, &len);
    if (s == NONE) return net_open();
    us->arrived++;
    if (!is_private(who.ip) && who.ip != MODULE) {   /* the module may put its own address in place of the phone's */
 LOG("[net] somebody who is not in a hotspot has connected: sent away"); n.close(s); continue; }
    n.ioctl(s, (long)FIONBIO, &on);
    quick(s);
    net_close();
    __atomic_store_n(&sock, s, __ATOMIC_RELEASE);
    LOG("[net] a phone has connected by itself");
  }
}

void net_calls(aa_config *c)
{
  const char *car = shared() && __atomic_load_n(&us->car_is, __ATOMIC_ACQUIRE) ? us->car : calls_car();
  int met = net_met();
  if (c->bluetooth[0]) { LOG("[net] calls: the phone is told the address in settings.txt"); return; }
  if (!car) { LOG("[net] calls: the car's Bluetooth is not known here, so the phone sends them where it can: the car has not told it yet"); return; }
  fmt(c->bluetooth, sizeof c->bluetooth, "%s", car);
  c->bluetooth_waits = !met;
  LOG("[net] calls: the phone is told the car's Bluetooth, %s", met ? "which has a phone or had one" : "which has had no phone yet");
}
int net_met(void) { if ((us && us->met) || calls_met()) return 1; calls_look(); return 0; }

void net_hotspot(aa_config *c)
{
  if (!g_set.wireless || !g_set.hotspot[0] || !shared() || !__atomic_load_n(&us->offers, __ATOMIC_ACQUIRE)) return;
  fmt(c->wifi_address, sizeof c->wifi_address, "%s", g_set.hotspot);
  fmt(c->wifi_name, sizeof c->wifi_name, "%s", us->name); fmt(c->wifi_key, sizeof c->wifi_key, "%s", us->key);
  c->wifi_channel = us->band ? 0 : 6;                  /* the module's own at 2.4 GHz; at 5 it is not known */
  if (!c->bluetooth[0]) fmt(c->bluetooth, sizeof c->bluetooth, "%s", us->car);
  LOG("[net] the phone on the cable is offered the car's hotspot, for the next time without one");
}

int net_waits(void) { return us && us->listens && ago(us_seen) < 15000; }
void net_force(void)
{
  int there = shared();
  if (there) us->tries++; else if (air_is) forced = 1;
  LOG("[net] to be tried without a cable now: %s", there ? "the service is told" : air_is ? "the service does not run, it is started first" : "the service does not run");
}
void net_session(int with) { if (us) us->session = (u32)with; }

int net_comes(char *head, int head_cap, char *text, int cap)
{
  static const char *const says[][2] = { { "", "" },
    { "Phone found", "The car's Wi-Fi hotspot is being turned on ..." },
    { "Phone found", "The phone joins the car's Wi-Fi hotspot ..." },
    { "Phone found", "The phone is on the car's hotspot. Waiting for it ..." },
    { "The phone's Wi-Fi is off", "Turn it on; the phone then connects by itself." },
    { "The phone does not get through", "It is on the car's hotspot, but nothing of it arrives here. With a cable it works." },
    { "The car's hotspot does not come on", "Look at it on the car's own page: Settings, Wi-Fi hotspot." },
    { "Connect your phone", "Without a cable is off: it ended badly three times in a row. It is tried once more when the car is started next. With a cable it works." },
    { "Connect your phone", "One is connected to the car's Bluetooth, but has not asked for Android Auto. Turn its Bluetooth off and on again. Or plug it in and unlock it." },
    { "Connect your phone", "Without a cable this phone does not find the car's hotspot: it wants the hotspot's address, which the car does not tell. Type it in once, under Settings. With a cable it works." },
    { "Connect your phone", "Without a cable the car needs the phone's internet: turn on Bluetooth tethering on the phone, and choose Bluetooth for the car's internet." },
    { "Connect your phone", "Trying without a cable: the car's hotspot goes on, and the phone is asked over Bluetooth. This takes up to a minute and a half." },
    { "Connect your phone", "No phone is connected to the car's Bluetooth. Connect it there; it is tried as soon as it is." } };
  if (forced || (!shared() && air_is == AIR_FAILED)) {
    fmt(head, head_cap, "Connect your phone");
    fmt(text, cap, forced ? "Trying without a cable: that part of the app is being started first." : "Without a cable: that part of the app does not start. Install the app again. With a cable it works.");
    return forced ? 3 : 2;
  }
  if (!shared()) return 0;
  u32 s = us->state;
  if (!s || s >= sizeof says / sizeof *says) return 0;
  fmt(head, head_cap, "%s", says[s][0]);
  fmt(text, cap, "%s", s == COMES_NOT_FOUND && g_set.hotspot[0] ? "The phone does not find the car's hotspot with the address that was typed in. Check it under Settings. With a cable it works." : says[s][1]);
  return s >= COMES_CALLED ? 3 : s >= COMES_OFF ? 2 : 1;
}

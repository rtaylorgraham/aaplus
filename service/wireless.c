/* wireless.c - Android Auto without a cable, with nothing to do but having the phone paired. A part of AAProdigyWireless.exe, which the
 * unit starts with the car; docs/WIRELESS.md says where each fact is from.
 *
 *   0. Nothing is done until a phone is connected to the car. Once all of this has worked on a unit it is ready from the start on.
 *   1. The unit gets its internet from a phone (or a stick): only then does the connectivity module let guests of its hotspot through to the unit,
 *      and only to the address the unit has there. See `connection`.
 *   2. A service of Android Auto's own kind waits in the car's Bluetooth. A phone that connects to the car opens it by itself. The car's hotspot is
 *      turned on if it is off. It is made by the module, which the unit speaks to through its program Telematics.
 *   3. The app is opened if it is not, and listens (src/net.c).
 *   4. The phone is told the hotspot's name, password and address, and where the app listens. It joins and connects; from there on all is
 *      as on the cable.
 *
 * The one thing no program of the unit knows is the address of the hotspot's radio (its BSSID): no answer of the module has it (docs/WIRELESS.md).
 * It can be typed in once (hotspot_address in settings.txt). A phone goes without only where Google has turned that on for it. There are two such
 * ways, and both are tried if none is typed in: see `band` and `way`.
 *
 * What the libraries call back only copies; everything else is on one thread. A program that starts with the car and crashes takes the unit
 * down with it, again and again: see `risk`. No name, password or address goes into the log. */
#include "service.h"
#include "join.h"
#include "../src/together.h"

int firewall_rule(int incoming, int protocol, int port);
void firewall_service(void);
HANDLE dll_load(const char *name);
void *dll_function(HANDLE dll, const char *name);

typedef struct { int cs[8]; } lock;
static lock lk;                                        /* for what the other threads write: `radio` and `events` */
static HANDLE wake;
static together *us;
static u32 since(u32 t) { int d = (int)(GetTickCount() - t); return d < 0 ? 0 : (u32)d; }     /* a time kept as `now | 1`, so that it is never 0, may be 1 ms ahead */

/* ---- the hotspot: requests to Telematics, and its answers, which come to a queue of this process ---- */
enum { MODE = 0x400, BAND = 0x401, ACCESS_POINT = 0x40b, INTERNET_FROM = 0x30f, HOTSPOT = 2, GUEST = 1, FROM_FIRST = 1, FROM_BLUETOOTH = 3 };     /* FROM_FIRST: as cars have it that nobody has changed. NOT "none": seen with 1, a car was online over Wi-Fi, and no longer once 3 was chosen */
static struct {
  int ready;
  int (*request)(const void *, int, u32, u32, u32, u32, void *);
  const void *telematics;
  void *queue; int (*receive)(void *, u8 *, u32, u32 *, u32);
  volatile int mode;                                   /* -1: not told yet */
  volatile u32 told, errors;                           /* how often it has */
  char name[34], key[66]; int have; int band; int from; int guests;     /* band: 0 2.4 GHz, 1 5 GHz; guests: how many devices are on it */
} radio;

static u32 at32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static volatile int phone_there; static volatile u32 phone_for, phone_for_at;     /* what BT.exe says it is connected for (calls, music ...), and since when that is so */
/* for calls, see `calls`: the car's address in Bluetooth as BT.exe tells it, and the state of a call's sound over Bluetooth */
static char car_told[18]; static volatile int car_known; static volatile u32 sco_status, sco_factor, sco_news;
static volatile int pan_said = -1;                     /* its answer to having been asked for the phone's internet */
static DWORD answers(void *unused)
{
  static u8 b[0x2000];
  (void)unused;
  for (;;) {
    u32 n = 0;
    int r = radio.receive(radio.queue, b, sizeof b, &n, 5000);
    if (r) { if (r != 3) Sleep(200); continue; }       /* 3: nothing has come */
    if (n > sizeof b) continue;
    if (n >= 26 && at32(b) == 0x1140) {                /* BT.exe: which phone is connected. Its address and its name, then what it is connected for */
      u32 o = 18, k;
      for (int i = 0; i < 2 && o + 4 <= n; i++) { k = at32(b + o); o = k <= 1000 ? o + 4 + 2 * k : n; }
      if (o + 4 <= n) { k = at32(b + o); if (k != phone_for || !phone_for_at) { phone_for = k; phone_for_at = GetTickCount() | 1; } phone_there = k != 0; EventModify(wake, 3); }
      memset(b, 0, n);                                 /* neither is kept */
      continue;
    }
    if (n >= 22 && at32(b) == 0x114d) {                /* BT.exe about the car itself: how it went, whether Bluetooth is on, its name, its address as twelve digits */
      u32 o = 18, k = at32(b + o);
      char v[13]; u32 i = 0;
      u8 mac[6];
      o = k <= 1000 ? o + 4 + 2 * k : n;
      if (o + 4 + 24 <= n && at32(b + o) >= 12) for (; i < 12 && !b[o + 5 + 2 * i]; i++) v[i] = (char)b[o + 4 + 2 * i];
      if (i == 12 && !car_known && mac_read(mac, v, 12) && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) { mac_text(car_told, mac); __atomic_store_n(&car_known, 1, __ATOMIC_RELEASE); }
      memset(b, 0, n); memset(v, 0, sizeof v);
      EventModify(wake, 3);
      continue;
    }
    if (n >= 18 && at32(b) == 0x1141) {                /* BT.exe: the sound of a call over Bluetooth, and why it has changed; then the phone's address */
      sco_status = at32(b + 10); sco_factor = at32(b + 14); sco_news++;
      memset(b, 0, n);
      EventModify(wake, 3);
      continue;
    }
    if (n >= 14 && at32(b) == 0x114a) { pan_said = (int)(at32(b + 10) & 0xFFFF); EventModify(wake, 3); continue; }     /* BT.exe: how RequestDataProfileConnect went */
    if (n < 34 || at32(b) != 0x100a) continue;
    u32 command = at32(b + 14), kind = at32(b + 26), len = at32(b + 30);
    const u8 *d = b + 34;
    if (len > n - 34) continue;
    EnterCriticalSection(&lk);
    if (kind == 0xe0) radio.errors++;
    else if (command == MODE && len >= 4) { radio.mode = (int)at32(d); radio.told++; }
    else if (command == INTERNET_FROM && len >= 4) radio.from = (int)at32(d);
    else if (command == ACCESS_POINT && len >= 0x70) {
      memcpy(radio.name, d + 4, 33); memcpy(radio.key, d + 0x25, 65);
      radio.name[33] = radio.key[65] = 0;
      radio.have = radio.name[0] && strlen(radio.key) >= 8;
      radio.guests = (int)at32(d + 0x68); radio.band = (int)at32(d + 0x6c);     /* as WLAN.exe writes them to its log; +0 is the access point's status */
    }
    LeaveCriticalSection(&lk);
    EventModify(wake, 3);
  }
}

static int (*bt_tell)(void), (*bt_enough)(void);       /* see wait_for_phone */
static int (*bt_car)(void), (*bt_sound)(void), (*bt_sound_enough)(void);     /* see calls; they may be missing */
static int (*bt_connect)(int);                         /* a profile for data; 2: the phone's internet */
static int radio_load(void)
{
  static u32 queue[64] __attribute__((aligned(8)));
  static wchar_t name[40];
  HANDLE ipi = dll_load("IPILib.dll"), std = dll_load("NStandardLib.dll");
  void *(*instance)(void) = dll_function(ipi, "?GetInstance@IPI_ExternalInterface@@KAPAV1@XZ");
  void (*make)(void *) = dll_function(ipi, "??_FIPI_ExternalInterface@@QAAXXZ");
  void *(*make_queue)(void *) = dll_function(std, "??0NProcMsgReceiver@@QAA@XZ");
  int (*create)(void *, const wchar_t *, u32, u32) = dll_function(std, "?Create@NProcMsgReceiver@@QAAHPB_WKG@Z");
  radio.receive = dll_function(std, "?ReceiveMsg@NProcMsgReceiver@@QAA?AW4NPROC_MSG_RESULT@@PAEKPAKK@Z");
  radio.request = dll_function(ipi, "?RequestTelematicsCommand@IPI_Unknown@@SA?AW4IPI_RESULT@@ABVNString@@HKKKKPAE@Z");
  radio.telematics = dll_function(ipi, "?IPI_APLNAME_TELEMATICS@@3VNString@@B");
  bt_tell = dll_function(ipi, "?SubscribeConnectDeviceStatus@IPI_BT@@SA?AW4IPI_RESULT@@XZ"); bt_enough = dll_function(ipi, "?UnsubscribeConnectDeviceStatus@IPI_BT@@SA?AW4IPI_RESULT@@XZ");
  bt_connect = dll_function(ipi, "?RequestDataProfileConnect@IPI_BT@@SA?AW4IPI_RESULT@@W4IPI_BT_DATA_COMM_PROFILE@@@Z");
  bt_car = dll_function(ipi, "?RequestGetBluetoothInfo@IPI_BT@@SA?AW4IPI_RESULT@@XZ");
  bt_sound = dll_function(ipi, "?SubscribeSCOConnectStatus@IPI_BT@@SA?AW4IPI_RESULT@@XZ"); bt_sound_enough = dll_function(ipi, "?UnsubscribeSCOConnectStatus@IPI_BT@@SA?AW4IPI_RESULT@@XZ");
  if (!bt_tell || !instance || !make || !make_queue || !create || !radio.receive || !radio.request || !radio.telematics) return 0;
  u32 *me = instance();
  if (!me) { me = ihu_alloc(0x800); if (!me) return 0; memset(me, 0, 0x800); make(me); }
  wsprintfW(name, L"ipi_server_%X", me[1]);            /* where an answer to this process goes */
  make_queue(queue);
  radio.queue = queue;
  if (!create(queue, name, 0x2000, 1)) { say("[hotspot] no queue for the answers"); return 0; }
  DWORD id;
  return ihu_thread(0x10000, answers, 0, 0x10000, &id) != 0;
}

static void radio_ask(int command) { int r = radio.request(radio.telematics, command, 0, 0, 0, 0, 0); if (r) say("[hotspot] question %x: refused, %d", command, r); }
static void radio_mode(u32 mode)
{
  int r = radio.request(radio.telematics, MODE, 0, 0, 2, 4, &mode);      /* as the switch on the car's own page */
  say("[hotspot] the car's Wi-Fi is set to %s: %d (0 is good)", mode == HOTSPOT ? "hotspot" : "what it was before", r);
}

static u32 from_at;                                    /* when the choice was last changed here */
static void radio_internet(u32 from)                   /* as the choice on the car's own page */
{
  from_at = GetTickCount() | 1;
  int r = radio.request(radio.telematics, INTERNET_FROM, 0, 0, 2, 4, &from);
  say("[internet] the car's choice is set to %s: %d (0 is good)", from == FROM_BLUETOOTH ? "Bluetooth, for as long as the phone needs the hotspot" : "what it was before", r);
}

/* ---- the hotspot's band ----
 * A phone joins only the network whose radio has the address it was told, and that address cannot be learnt here. But Android Auto (18.2, read) looks
 * around after 7 s, and when it sees the hotspot's name with another address it takes that one and tries again: only at 5 GHz, and only if Google
 * has turned that on for the phone (retry_network_request_on_bssid_mismatch). So the hotspot goes to 5 GHz, and any address will do.
 * The other way needs no band: told no address at all, a phone joins by the name alone where Google has turned on omit_bssid_in_network_request.
 * Which of the two a phone has cannot be told from here, so they take turns (`way`), and the one that worked is the first from then on.
 * The band is changed as WLAN.exe does it for the car's own page, which does not offer 5 GHz where the car's configuration says 1. */
static const u8 any_address[6] = { 2, 0, 0, 0, 0, 1 };
static int may_5ghz(void)
{
  static u32 setting[128] __attribute__((aligned(8)));     /* APS_SystemSetting: below 0xA0 bytes in WLAN.exe */
  static int known = -1;
  if (known >= 0) return known;
  HANDLE d = dll_load("AppSettingLib.dll");
  void *(*begin)(void *) = dll_function(d, "??0APS_SystemSetting@@QAA@XZ"); void (*end)(void *) = dll_function(d, "??1APS_SystemSetting@@UAA@XZ");
  u8 (*allowed_band)(void *) = dll_function(d, "?GetWiFiFrequencyBand@APS_SharedMemoryCarConfigGetter@@QAAEXZ");
  if (!begin || !end || !allowed_band) { say("[hotspot] which bands this car may use cannot be read: its band is left as it is"); return known = 0; }
  begin(setting);
  int v = allowed_band(setting);
  end(setting);
  say("[hotspot] the car's configuration for its band: %d (1: its own page does not offer 5)", v);
  return known = v != 1;
}
static void radio_band(u32 band)
{
  int r = radio.request(radio.telematics, BAND, 0, 0, 2, 4, &band);
  say("[hotspot] its band is set to %s GHz: %d (0 is good)", band ? "5" : "2.4", r);
}

/* ---- the unit's networks ---- */
#define BUS 0x12C6                                     /* 198.18.x.x in the network's order: the car's own network */
#define MODULE_IP 0x012012C6u                          /* 198.18.32.1 */
#define GUESTS 0x0037A8C0u                             /* 192.168.55.0, of which the module gives its guests 14 */
static struct {
  DWORD (*adapters)(void *, DWORD *), (*route_add)(const void *), (*route_away)(const void *);
  DWORD (*routes)(void *, DWORD *, int);
  HANDLE (*icmp_open)(void); DWORD (*icmp_echo)(HANDLE, u32, void *, WORD, void *, void *, DWORD, DWORD); int (*icmp_close)(HANDLE);
} net;
static u32 row[14]; static int routed, theirs;         /* the way back to the guests: added here; the unit's own */

static void net_load(void)
{
  HANDLE i = dll_load("iphlpapi.dll");
  net.adapters = dll_function(i, "GetAdaptersInfo"); net.routes = dll_function(i, "GetIpForwardTable");
  net.route_add = dll_function(i, "CreateIpForwardEntry"); net.route_away = dll_function(i, "DeleteIpForwardEntry");
  net.icmp_open = dll_function(i, "IcmpCreateFile"); net.icmp_echo = dll_function(i, "IcmpSendEcho"); net.icmp_close = dll_function(i, "IcmpCloseHandle");
}

static int on_bus(char ip[16], u32 *index)             /* the unit's own address on the car's network */
{
  static u8 b[16384];
  DWORD size = sizeof b;
  int left = 24;
  if (!net.adapters || net.adapters(b, &size)) return 0;
  for (const u8 *a = b; a && left--; a = *(u8 *const *)(const void *)a) {     /* IP_ADAPTER_INFO */
    const char *own = (const char *)a + 0x1B0;
    if (memcmp(own, "198.18.", 7)) continue;
    memcpy(ip, own, 15); ip[15] = 0;
    *index = at32(a + 0x19C);
    return 1;
  }
  return 0;
}

/* The address the unit has where its internet comes from: that of the adapter with the shortest way out, or else of any that was given its address
 * together with a way out. Only one that was given it counts, and never one on the car's own network: what a guest of the hotspot sends there is
 * dropped by the module. It is another one after every connection. */
static u32 ways[1 + 14 * 128];                         /* MIB_IPFORWARDTABLE: how many, then rows as in `row` */
static u32 ways_read(void)
{
  DWORD size = sizeof ways;
  if (!net.routes || net.routes(ways, &size, 0)) return 0;
  return ways[0] < 128 ? ways[0] : 128;
}
static int an_address(const char *t) { return t[0] >= '1' && t[0] <= '9' && memcmp(t, "198.18.", 7) && memcmp(t, "169.254.", 8) && memcmp(t, "127.", 4); }
static int internet(char ip[16], int *blue)
{
  static u8 b[16384];
  DWORD size = sizeof b;
  u32 best = 0, metric = ~0u, count = ways_read();
  int found = 0;
  for (u32 i = 0; i < count; i++) { const u32 *r = ways + 1 + 14 * i; if (!r[0] && !r[1] && r[9] < metric) { metric = r[9]; best = r[4]; found = 1; } }
  if (!net.adapters || net.adapters(b, &size)) return 0;
  for (int pass = found ? 0 : 1; pass < 2; pass++) {
    int left = 24;
    for (const u8 *a = b; a && left--; a = *(u8 *const *)(const void *)a) {
      const char *own = (const char *)a + 0x1B0, *gate = (const char *)a + 0x1D8, *giver = (const char *)a + 0x200, *text = (const char *)a + 0x10C;
      if (!at32(a + 0x1A4) || !an_address(own)) continue;     /* DhcpEnabled */
      if (pass ? !an_address(gate) && !an_address(giver) : at32(a + 0x19C) != best) continue;     /* CE takes the gateway out of the list with the way out itself; who gave the address stays */
      memcpy(ip, own, 15); ip[15] = 0;
      *blue = 0;
      for (int i = 0; i < 124 && text[i]; i++) if (!memcmp(text + i, "BTCENDIS", 8)) *blue = 1;
      return 1;
    }
  }
  return 0;
}

static void networks(void)                             /* for the log: what the unit has, without any address */
{
  static u8 b[16384];
  DWORD size = sizeof b;
  int left = 24;
  if (!net.adapters || net.adapters(b, &size)) { say("[internet] the unit's networks cannot be read"); return; }
  for (const u8 *a = b; a && left--; a = *(u8 *const *)(const void *)a) {
    const char *own = (const char *)a + 0x1B0, *gate = (const char *)a + 0x1D8;
    char t[25]; int n = 0;
    for (const char *s = (const char *)a + 0x10C; n < 24 && s[n] >= ' ' && s[n] < 127; n++) t[n] = s[n];
    t[n] = 0;
    say("[internet]   network \"%s\": %s, address given to it: %s, way out: %s", t, !memcmp(own, "198.18.", 7) ? "the car's own" : an_address(own) ? "has an address" : "no address", at32(a + 0x1A4) ? "yes" : "no", gate[0] >= '1' && gate[0] <= '9' ? "yes" : "no");
  }
}

/* The unit has a way back to a guest of the hotspot only while a phone shares its internet with it: CommManager.exe adds it then. Without it an
 * answer to the phone goes nowhere, so it is added here. It is gone when the unit starts anew. */
static void route(int on)
{
  static const u32 metric[] = { 20, 50, 100, 300, 1000 };     /* it may not be below that of the network itself, which is not known */
  u32 r[14];
  char ip[16];
  DWORD e = 0;
  if (!net.route_add || !net.route_away) return;
  if (!on) {
    theirs = 0;
    if (routed) { e = net.route_away(row); routed = 0; say("[hotspot] the way back to its guests is taken away: %u", e); }
    return;
  }
  /* every time, also when it was added before: the unit may have dropped it while it slept */
  for (u32 i = 0, k = ways_read(); i < k; i++) if (ways[1 + 14 * i] == GUESTS) { if (!routed && !theirs) say("[hotspot] the unit has a way back to its guests"); theirs = !routed; return; }
  memset(r, 0, sizeof r);
  r[0] = GUESTS; r[1] = 0xF0FFFFFFu; r[3] = MODULE_IP; r[5] = 4; r[6] = 3;
  if (!on_bus(ip, &r[4])) { say("[hotspot] the unit has no address on the car's network"); return; }
  for (int i = 0; i < 5; i++) { r[9] = metric[i]; e = net.route_add(r); if (!e || e == 5010 || e == 183) break; }
  if (!e) { memcpy(row, r, sizeof row); routed = 1; }
  if (e == 5010 || e == 183) say("[hotspot] the way back to its guests is there already");
  else say("[hotspot] the way back to its guests is added: %u (0 is good)", e);
}

static int echo_in(u32 ip, DWORD ms)
{
  static u8 q[32] __attribute__((aligned(8))); static u32 a[128] __attribute__((aligned(8)));
  if (!net.icmp_open || !net.icmp_echo || !net.icmp_close) return -1;
  HANDLE h = net.icmp_open();
  if (!h || h == INVALID_HANDLE_VALUE) return -1;
  DWORD n = net.icmp_echo(h, ip, q, sizeof q, 0, a, sizeof a, ms);
  net.icmp_close(h);
  return n >= 1 && a[1] == 0;
}
static int echo(u32 ip) { return echo_in(ip, 1000); }

enum { NOBODY, MEETS, ASKED, IS_IN, RUNS };
static struct { int phase, linked, wants, seen_hotspot, opened, alone, was_with_us, band, told; u32 at, linked_at, gone_at, mode_at, name_at, open_at, hotspot_at, set_at, band_at, in_at, arrived; } now;     /* band: 1 asked for, 2 settled; told: where the app listens */

/* "Force Wi-Fi" on the app's page: for two minutes nothing is waited for that can be done at once, see by_hand */
static u32 force_at, tries;
static int forced(void) { return force_at && since(force_at) < 120000; }

/* ---- the Bluetooth service ---- */
enum { ASKS = 1, IS_OPEN = 2, HAS_CLOSED = 4, DATA = 5, CREDITS = 8, FRAME = 0x7DB };
static struct {
  int (*start)(void), (*user)(void *, u32 *), (*channel)(u32, u32, u32, u32, u32 *, u32 *, u32, u32), (*record)(u32, u32, u32, const u8 *, const wchar_t *, const wchar_t *, const wchar_t *, u32, u32 *);
  int (*accept)(u32), (*reject)(u32), (*close)(u32), (*send)(u32, const void *, u32, u32), (*with_credits)(u32), (*credit)(u32, u32);
  /* these may be missing: then it goes on without what they are for */
  int (*create)(u32 *), (*attribute)(u32, u32, const u8 *), (*commit)(u32), (*remove)(u32);     /* a record that can be taken back */
  int (*end_service)(u32, u32), (*end_user)(u32);      /* the library is told that nobody waits here any more */
  int (*near)(u8 *, int *), (*own)(u8 *), (*known)(const u8 *, u32, u32 *), (*call)(u32, u32, u32, const u8 *, u32, const wchar_t *, const wchar_t *, const wchar_t *, u32, u32, u32, u32, u32 *);
  u32 me, at, service, entry;
  int shown, ours;                                     /* the record is there; made by record_up in pieces, so `entry` is what `remove` takes */
} bt;
static const u8 uuid[16] = { 0x4d, 0xe1, 0x7a, 0x00, 0x52, 0xcb, 0x11, 0xe6, 0xbd, 0xf4, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66 };
static struct { u8 kind; u16 n; u8 b[FRAME]; } events[16];
static volatile u32 event_in, event_out; static volatile u32 lost;

static void on_bluetooth(const u8 *e)                  /* on the library's thread */
{
  u32 kind = e[0];
  if (kind != ASKS && kind != IS_OPEN && kind != HAS_CLOSED && kind != DATA) return;
  EnterCriticalSection(&lk);
  if (event_in - event_out >= 16) lost++;
  else {
    u32 k = event_in % 16, n = 0;
    if (kind == DATA) {
      const u8 *p = *(const u8 *const *)(const void *)(e + 0x14);
      n = *(const u16 *)(const void *)(e + 0x10);
      if (n > FRAME) n = FRAME;
      if (p) memcpy(events[k].b, p, n); else n = 0;
    }
    events[k].kind = (u8)kind; events[k].n = (u16)n;
    event_in++;
  }
  LeaveCriticalSection(&lk);
  EventModify(wake, 3);
}

static int bluetooth_load(void)
{
  HANDLE d = dll_load("btapi4.dll");
  bt.start = dll_function(d, "BT_Startup"); bt.user = dll_function(d, "BTRF_RegisterUser"); bt.channel = dll_function(d, "BTRF_RegisterServerChannelEx");
  bt.record = dll_function(d, "BTRF_AddServiceRecord"); bt.accept = dll_function(d, "BTRF_AcceptChannel"); bt.reject = dll_function(d, "BTRF_RejectChannel");
  bt.close = dll_function(d, "BTRF_CloseChannel"); bt.send = dll_function(d, "BTRF_SendData"); bt.with_credits = dll_function(d, "BTRF_CreditFlowEnabled"); bt.credit = dll_function(d, "BTRF_AdvanceCredit");
  bt.create = dll_function(d, "SDPCreateRecord"); bt.attribute = dll_function(d, "SDPAddAttribute"); bt.commit = dll_function(d, "SDPCommitRecord"); bt.remove = dll_function(d, "SDPDeleteRecord");
  bt.end_service = dll_function(d, "BTRF_DeregisterService"); bt.end_user = dll_function(d, "BTRF_DeregisterUser");
  bt.near = dll_function(d, "XCBM_GetConnections"); bt.own = dll_function(d, "XCBM_GetLocalAddress"); bt.known = dll_function(d, "BTDDB_AddDevice"); bt.call = dll_function(d, "BTRF_ConnectToProfile");
  return bt.start && bt.user && bt.channel && bt.record && bt.accept && bt.reject && bt.close && bt.send && bt.with_credits && bt.credit;
}
static int bluetooth_begin(void)                       /* 0: it can be shown to phones */
{
  static int step;                                     /* what is done already is not done again */
  int e;
  if (step == 0) { e = bt.start(); if (e) return e; step = 1; }
  if (step == 1) { e = bt.user((void *)on_bluetooth, &bt.me); if (e) return 100 + e; step = 2; }
  if (step == 2) { e = bt.channel(bt.me, FRAME, 0, 0, &bt.service, &bt.at, 0x12, CREDITS); if (e) return 200 + e; step = 3; }
  return 0;
}

/* The library keeps the record of a program that has crashed until the unit starts anew, and phones then fail at a service that nobody has. So its number is
 * kept in wireless.rec, and the next start takes it away: only if it is from the same run of the unit (that began at the same moment by the clock), and
 * if the library still counts on from that service's number. Else the number may by now be that of one of the car's own, and nothing is done. */
static u32 unit_began(void)                            /* in seconds, within a month. Another one once the unit has slept: then nothing is taken away */
{
  WORD t[8];
  GetLocalTime(t);
  return t[3] * 86400u + t[4] * 3600u + t[5] * 60u + t[6] - GetTickCount() / 1000;
}
static void record_note(int put)
{
  wchar_t w[320];
  u32 t[3] = { unit_began(), bt.entry, bt.service };
  wsprintfW(w, L"%swireless.rec", g_place);
  if (put) keep_file(w, t, sizeof t); else DeleteFileW(w);
}
static void record_left(void)                          /* one of an earlier start; after the channel is there, before a record of ours */
{
  wchar_t w[320];
  DWORD n = 0;
  u32 t[3];
  wsprintfW(w, L"%swireless.rec", g_place);
  char *p = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0;
  if (!p) return;
  if (n == sizeof t) {
    memcpy(t, p, sizeof t);
    if (unit_began() - t[0] + 3 <= 6 && bt.service > t[2] && bt.remove) say("[bluetooth] an earlier start has left its service behind: taken away, %d (0 is good)", bt.remove(t[1]));
  }
  ihu_free(p);
  DeleteFileW(w);
}

/* What a phone finds of the service. It is made in pieces, as the library's own BTRF_AddServiceRecord is not known to give a number that SDPDeleteRecord
 * takes; that one is used if the pieces do not go, and its record is then never taken back. */
static int record_up(void)
{
  static const u8 page[] = { 0x35, 3, 0x19, 0x10, 0x02 };     /* listed among all of the car's services */
  static const wchar_t name[] = L"Android Auto Wireless";
  static u8 kind[19], way[14], title[2 + sizeof name / 2];
  const struct { u32 id; const u8 *p; u32 n; } part[4] = { { 1, kind, sizeof kind }, { 4, way, sizeof way }, { 5, page, sizeof page }, { 0x100, title, sizeof title - 1 } };
  int e;
  if (bt.create && bt.attribute && bt.commit && bt.remove) {
    static const u8 rfcomm[14] = { 0x35, 12, 0x35, 3, 0x19, 0x01, 0x00, 0x35, 5, 0x19, 0x00, 0x03, 0x08, 0 };
    kind[0] = 0x35; kind[1] = 17; kind[2] = 0x1C; memcpy(kind + 3, uuid, 16);
    memcpy(way, rfcomm, 14); way[13] = (u8)bt.service;
    title[0] = 0x25; title[1] = (u8)(sizeof name / 2 - 1);
    for (u32 i = 0; i < sizeof name / 2 - 1; i++) title[2 + i] = (u8)name[i];
    e = bt.create(&bt.entry);
    if (!e) {
      for (int i = 0; i < 4 && !e; i++) e = bt.attribute(bt.entry, part[i].n << 16 | part[i].id, part[i].p);
      if (!e) e = bt.commit(bt.entry);
      if (!e) { bt.ours = bt.shown = 1; record_note(1); return 0; }
      int r = bt.remove(bt.entry);
      say("[bluetooth] the record in pieces: refused, %d, and taken back, %d", e, r);
      if (r) return e;                                 /* what became of it is not known: no second one on top */
    }
  }
  e = bt.record(0x12, 0, bt.service, uuid, name, L"", L"", 0, &bt.entry);
  if (!e) { bt.shown = 1; bt.ours = 0; }
  return e;
}
static int record_down(void)                           /* 0: it is gone */
{
  if (!bt.shown) return 0;
  int e = bt.ours ? bt.remove(bt.entry) : -1;
  if (!e) { bt.shown = 0; record_note(0); }            /* else it stays, and is as good as before: phones are answered as ever. Never a second one beside it */
  return e;
}
static void tell(const u8 *p, int n)
{
  int r = n > 0 ? bt.send(bt.at, p, (u32)n, 0) : -1;
  if (r && r != 2) say("[phone] a message to it is refused: %d", r);
}

/* ---- a way out of a restart loop ----
 * This program cannot know that it was the one that crashed. It writes down that it is about to do something risky, and takes the note back once that
 * has gone well; a note that is still there at the next start means it did not end well. There are three kinds of risky, counted apart, so that one
 * that goes well does not take back the note of another: the start itself, the Bluetooth library, and the talk with a phone. At three in a row of
 * any kind nothing is done at all, until the app has been opened by hand: then there is one more try, not three. */
enum { AT_START, AT_BLUETOOTH, AT_TALK, KINDS };
static struct { char count[KINDS]; u8 on[KINDS]; u32 at[KINDS]; } risk;
static void file_path(wchar_t *w, const wchar_t *name) { wsprintfW(w, L"%s%s", g_place, name); }
static void risk_read(char out[KINDS])
{
  wchar_t w[320];
  DWORD n = 0;
  file_path(w, L"wireless.try");
  char *t = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0;
  for (DWORD i = 0; i < KINDS; i++) out[i] = t && i < n && t[i] >= '0' && t[i] <= '9' ? t[i] : '0';
  if (t) ihu_free(t);
}
static int risk_write(void)                            /* 1: it is on the disk */
{
  wchar_t w[320];
  char there[KINDS];
  int none = 1;
  file_path(w, L"wireless.try");
  for (int i = 0; i < KINDS; i++) none &= risk.count[i] == '0';
  if (none) DeleteFileW(w); else keep_file(w, risk.count, KINDS);
  risk_read(there);
  return !memcmp(there, risk.count, KINDS);
}
static int risk_begin(int kind)                        /* 1: go on */
{
  risk.at[kind] = GetTickCount();
  if (risk.on[kind]) return 1;
  risk.count[kind]++;
  risk.on[kind] = 1;
  if (risk_write()) return 1;
  say("[wireless] no note can be written: without it nothing risky is done");
  risk.count[kind]--; risk.on[kind] = 0;
  return 0;
}
static void risk_over(int kind) { if (risk.on[kind]) { risk.on[kind] = 0; risk.count[kind] = '0'; risk_write(); } }
static void risks_over(void) { for (int i = 0; i < KINDS; i++) risk_over(i); }

static int proven(int now_it_is)                       /* it has worked on this unit once, from the phone to the picture */
{
  wchar_t w[320];
  file_path(w, L"wireless.ok");
  if (now_it_is && !ihu_file_exists(w)) keep_file(w, "1", 1);
  return ihu_file_exists(w);
}

/* ---- a phone that does not find the hotspot ----
 * Then all this only costs the car its own Wi-Fi. After four times (two, if it was so on an earlier drive) it is left alone until the next drive, and the
 * band is as before. wireless.band: the band was changed here, and to 5 GHz; wireless.no: it was given up. */
static int not_found, given_up;
static int typed; static u8 typed_address[6];          /* the hotspot's address, from settings.txt */
static int note(const wchar_t *name, int put)          /* put: 1 make it, 0 take it away, -1 only look. Returns whether it was there */
{
  wchar_t w[320];
  file_path(w, name);
  int there = ihu_file_exists(w);
  if (put == 1 && !there) keep_file(w, "1", 1);
  if (!put && there) DeleteFileW(w);
  return there;
}
/* The two ways to tell a phone the hotspot without its address: 0 with a made-up one, 1 with none. They take turns from one try to the next.
 * wireless.way: the last time it worked without an address, so that is the first to be tried. Neither is a value of one car. */
enum { TYPED = 2 };
static int told_way;
static int way(void) { return typed ? TYPED : (!!note(L"wireless.way", -1) + not_found) & 1; }
static void it_was_not_found(void)
{
  if (++not_found < (note(L"wireless.no", -1) ? 2 : 4)) return;     /* each way the same number of times */
  given_up = 1; note(L"wireless.no", 1);
  if (typed) { say("[phone] it does not find the hotspot with the address that was typed in: given up for this drive"); return; }
  say("[phone] it does not find the hotspot, neither with a made-up address nor with none (band: %s GHz): given up for this drive", radio.band ? "5" : "2.4");
  if (note(L"wireless.band", 0)) radio_band(0);
}

/* ---- the app ---- */
static void open_app(void)
{
  static int (*activate)(void *, int); static void *(*text)(void *, const wchar_t *);
  static u32 id[16] __attribute__((aligned(8)));
  if (!activate) {
    activate = dll_function(dll_load("IPILib.dll"), "?RequestActivateQtApplication@IPI_QtArbiter@@SA?AW4IPI_RESULT@@VNString@@H@Z");
    text = dll_function(dll_load("NStandardLib.dll"), "??0NString@@QAA@PB_W@Z");
  }
  if (!activate || !text) return;
  text(id, L"0x000000DA");                             /* the function takes it apart again */
  say("[app] the unit is asked to open it: %d (0 is good)", activate(id, 0));
}

/* ---- all of it in its order ---- */
static int before = -1, before_from = -1;              /* what the car's Wi-Fi was before it was changed here, and the choice of its internet */
static volatile int leaving, left;                     /* asked to leave; done with that */
static u32 off_at;                                     /* the hotspot was turned off by somebody else */
static u32 on_at;                                      /* when it was last seen on, and nothing here has turned it off since */
static u32 alone_at;                                   /* a phone was last sent away because the app was closed by the user */
static join_stream stream;
static int allowed;

/* what the car has of the phone, and of its internet: see `connection` */
static struct {
  int near, misses, opened, nudged, asked, said, old; u32 near_at, quiet_at, looked_at, nudged_at, ask_at, connect_at, first_at;     /* the phone over Bluetooth. opened: it has asked in this connection, first at first_at; quiet_at: since when nothing was done to the car or the phone; old: the unit has slept, and the record is from before */
  int source, blue; char ip[16]; u32 source_at, read_at, record_at, shown_at;     /* source_at: when there last was one */
  u8 phone[6];
} link;
/* The car gets back what it had: also after the unit was turned off in between, so it is written down */
static void before_keep(void)
{
  wchar_t w[320];
  char t[2] = { (char)('0' + (before < 0 ? 0 : before)), (char)('0' + (before_from < 0 ? 0 : before_from)) };
  file_path(w, L"wireless.was");
  if (before < 0 && before_from < 0) DeleteFileW(w); else keep_file(w, t, 2);
}
static void before_read(void)
{
  wchar_t w[320];
  DWORD n = 0;
  file_path(w, L"wireless.was");
  char *t = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0;
  if (!t) return;
  if (n >= 2 && t[0] == '0' + GUEST) before = GUEST;
  if (n >= 2 && t[1] == '0' + FROM_FIRST) before_from = FROM_FIRST;
  ihu_free(t);
  if (before >= 0 || before_from >= 0) say("[wireless] the car has not got back yet what was changed for the last phone");
}
static void give_back(void)
{
  if (before_from >= 0) radio_internet((u32)before_from);     /* first: it is what the car's Wi-Fi is then used for */
  if (before == GUEST && (radio.mode == HOTSPOT || radio.mode < 0)) { route(0); radio_mode(GUEST); on_at = 0; }
  before = before_from = -1;
  link.asked = 0; link.connect_at = 0;
  before_keep();
}
static void phase(int p) { now.phase = p; now.at = risk.at[AT_TALK] = GetTickCount(); }
static void state(int s) { us->state = (u32)s; }

static void not_typed(void)
{
  static int said;
  if (!said && !typed) say("[hotspot] its address is not typed in (Settings, Hotspot address): most phones do not join without it");
  said = 1;
}
static void settings_now(void)
{
  wchar_t w[320];
  DWORD n = 0;
  wsprintfW(w, L"%ssettings.txt", g_place);
  char *t = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0;
  allowed = 1;
  if (!t) { typed = 0; not_typed(); return; }
  allowed = setting(t, n, "wireless", 1);
  int had = typed;
  u8 mac[6];
  typed = 0;
  static const char key[] = "hotspot_address";
  for (DWORD i = 0, e; i < n; i = e + 1) {
    char v[40]; u32 k = 0; DWORD j = i;
    for (e = i; e < n && t[e] != '\n'; e++) { }
    while (j < e && (t[j] == ' ' || t[j] == '\t')) j++;
    if (e - j < sizeof key || memcmp(t + j, key, sizeof key - 1)) continue;
    for (j += sizeof key - 1; j < e && (t[j] == ' ' || t[j] == '\t'); j++) { }
    if (j == e || t[j++] != '=') continue;
    for (; j < e && t[j] != ';' && k < sizeof v; j++) if (t[j] > ' ') v[k++] = t[j];
    if (mac_read(mac, v, k)) { typed = 1; if (memcmp(mac, typed_address, 6)) { memcpy(typed_address, mac, 6); had = 0; } }
  }
  not_typed();
  if (typed != had) { given_up = not_found = 0; say("[hotspot] its address is %s", typed ? "typed in: phones are told that one" : "not typed in: phones are told a made-up one and none, in turn"); }
  ihu_free(t);
}

static int welcome(void)                               /* 1: a phone may come now */
{
  settings_now();
  int runs = view_runs(), cable = runs && us->session == WITH_CABLE;
  if (allowed && !cable && !now.alone && !off_at && !given_up) return 1;
  if (now.alone) alone_at = GetTickCount();
  say("[phone] one asks, and is sent away: %s", !allowed ? "wireless is off in the settings" : cable ? "one is on the cable" : now.alone ? "the app was closed by the user" : off_at ? "the hotspot was turned off by the user" : "it did not find the hotspot on this drive");
  return 0;
}

static void begins(void)
{
  memset(&stream, 0, sizeof stream);
  now.linked = 1; now.wants = now.seen_hotspot = now.opened = now.told = 0; now.linked_at = GetTickCount(); now.mode_at = now.name_at = now.set_at = 0; now.band = 0;
  EnterCriticalSection(&lk); radio.mode = -1; radio.have = 0; LeaveCriticalSection(&lk);
  phase(MEETS);
  link.opened = 1;
  if (!link.first_at) link.first_at = GetTickCount() | 1;
  say("[phone] one has opened the service");
}
/* The car's internet has to come from the phone (see `connection`), but its Wi-Fi may be where it comes from now, and somebody may be using that. So nothing
 * is touched until a phone is at it and the hotspot is on: then that internet has gone anyway. The car gets all of it back later. */
static void needs_internet(void)
{
  if (link.source || !now.seen_hotspot || radio.mode != HOTSPOT) return;
  if (!link.ask_at || since(link.ask_at) > 3000) { link.ask_at = GetTickCount() | 1; radio_ask(INTERNET_FROM); }
  if (radio.from == FROM_FIRST && before_from < 0) { before_from = FROM_FIRST; before_keep(); radio_internet(FROM_BLUETOOTH); radio.from = -1; link.connect_at = GetTickCount() | 1; return; }     /* any other choice is the user's own */
  if (radio.from != FROM_BLUETOOTH || !bt_connect || link.asked >= 3) return;
  if (!link.connect_at) { link.connect_at = GetTickCount() | 1; return; }
  if (since(link.connect_at) < (link.asked ? 25000u : 6000u)) return;
  link.connect_at = GetTickCount() | 1; link.asked++;
  say("[internet] the car has not connected to the phone's by itself: it is asked to: %d (0 is good)", bt_connect(2));
}
enum { BY_SOURCE = 1, BY_BUS = 2 };
/* Told at once if there is an address that a guest of the hotspot is known to get through to. If not, the phone is held: it lets go after ten seconds, and
 * comes again. After 40 s it is told the address on the car's own network, so that it joins at least; there the module is likely to be in the way. */
static void where_we_are(void)
{
  static u8 m[200];
  char ip[16];
  u32 index;
  if (!link.source) {
    if (since(now.linked_at) > 5000 && us->state != COMES_NO_SOURCE) { say("[phone] it waits: the car has no internet from it yet"); state(COMES_NO_SOURCE); }
    if (since(link.first_at) < 40000 || !on_bus(ip, &index)) return;
    say("[internet] none from the phone in 40 s; chosen in the car: %d (3 Bluetooth). Is Bluetooth tethering on on the phone?", radio.from);
    networks();
  }
  now.told = link.source ? BY_SOURCE : BY_BUS;
  phase(MEETS); if (link.source) state(COMES_HOTSPOT);
  say("[phone] it is told where the app listens: %s", link.source ? "the unit's address on the side its internet comes from" : "the unit's address on the car's own network, as it has no other");
  tell(m, join_start(m, sizeof m, link.source ? link.ip : ip, AIR_PORT));
}

static void is_over(void) { now.linked = 0; now.gone_at = GetTickCount(); if (now.phase != RUNS) phase(NOBODY); }     /* what the screen says stays for a moment, see goes_on */

static void message(int type, const u8 *b, u32 n)
{
  static u8 m[JOIN_MOST + 4];
  int s;
  if (type == JOIN_PING) { tell(m, join_pong(m, sizeof m, b, n)); return; }
  if (type == JOIN_ASKS) { say("[phone] it asks for the hotspot"); now.wants = 1; if (now.phase == NOBODY || now.phase == IS_IN) phase(MEETS); return; }
  if (type == JOIN_STARTED) { s = join_status(b, n, 3); say("[phone] its answer to where the app listens: %d, %s", s, join_meaning(s)); return; }
  if (type != JOIN_STATUS) { say("[phone] message %d, %u bytes", type, n); return; }
  s = join_status(b, n, 1);
  say("[phone] on the hotspot: %d, %s, after %u ms", s, join_meaning(s), since(now.at));
  if (!s) {
    if (now.phase == ASKED && told_way == TYPED) say("[phone] it has found the hotspot with the address that was typed in");
    else if (now.phase == ASKED) { note(L"wireless.way", told_way); say("[phone] it has found the hotspot %s", told_way ? "by its name alone" : "with a made-up address"); }
    not_found = 0; note(L"wireless.no", 0);
    if (now.phase != ASKED) say("[phone] it did not need to be told the hotspot");
    now.in_at = GetTickCount(); now.arrived = us->arrived;
    phase(IS_IN); state(COMES_JOINED);
    route(1);
    say("[hotspot] an echo to it is answered: %d", echo(GUESTS | 0x01000000u));
  } else {
    if ((s == -11 || s == -3) && now.phase == ASKED && radio.mode == HOTSPOT) { state(COMES_NOT_FOUND); it_was_not_found(); }
    if (s == -5 || s == -10) state(COMES_WIFI_OFF);
    phase(MEETS); now.wants = 0;                       /* it lets go now, and comes again */
  }
}

static void bluetooth_events(void)
{
  static u8 b[FRAME], body[JOIN_MOST];
  for (;;) {
    EnterCriticalSection(&lk);
    int any = event_in != event_out, kind = 0; u32 n = 0;
    if (any) { u32 k = event_out % 16; kind = events[k].kind; n = events[k].n; memcpy(b, events[k].b, n); event_out++; }
    u32 l = lost; lost = 0;
    LeaveCriticalSection(&lk);
    if (l) say("[phone] %u messages were lost here", l);
    if (!any) return;
    if (kind == ASKS) {
      link.opened = 1;
      if (us->state == COMES_SILENT) state(COMES_NOT);
      if (welcome() && risk_begin(AT_TALK)) bt.accept(bt.at); else bt.reject(bt.at);
    } else if (kind == IS_OPEN) begins();
    else if (kind == HAS_CLOSED) { if (now.linked) say("[phone] it has let go of the service after %u s", since(now.linked_at) / 1000); is_over(); }
    else {
      int type; u32 len;
      if (bt.with_credits(bt.at)) bt.credit(bt.at, 1);
      if (!now.linked) continue;
      if (!join_put(&stream, b, n)) { say("[phone] what it says makes no sense"); bt.close(bt.at); is_over(); continue; }
      while (join_next(&stream, &type, body, &len)) message(type, body, len);
    }
  }
}

/* somebody has turned the hotspot off on the car's page: that is respected for ten minutes, or until the car has been parked */
static int by_us(void) { return from_at && since(from_at) < 20000; }     /* a new choice for the internet may take the hotspot away for a moment */
static void turned_off(void)
{
  say("[hotspot] it was turned off by somebody else: it is left off");
  off_at = GetTickCount() | 1; on_at = 0; now.seen_hotspot = 0; before = -1;
  route(0);
  give_back();
  if (now.phase != RUNS) { phase(NOBODY); state(COMES_NOT); }
  if (now.linked && now.phase != RUNS) bt.close(bt.at);
}

/* The unit sleeps when the car is parked for a while, and its counter of milliseconds with it, but not its clock. What the user did on the last drive
 * does not count on the next. */
static void has_slept(void)
{
  static u32 ticks, clock;
  static int begun;
  WORD t[8];                                           /* year, month, day of the week, day, hour, minute, second */
  GetLocalTime(t);
  u32 c = t[4] * 3600u + t[5] * 60u + t[6], k = GetTickCount();
  u32 by_clock = (c + 86400u - clock) % 86400u, by_ticks = (k - ticks) / 1000;
  int slept = begun && by_clock > by_ticks + 30 && by_clock < 86400u - 60;     /* the last: the clock was set back a little */
  begun = 1; ticks = k; clock = c;
  if (!slept) return;
  say("[wireless] the unit has slept for %u s, or its clock was set", by_clock - by_ticks);
  now.alone = 0; off_at = 0; on_at = 0; given_up = not_found = 0;
  link.near = link.misses = link.source = 0; link.source_at = link.read_at = 0;     /* the phone comes anew, and the car's own connections to it go first */
  link.old = 1;
}

static void meets(void)                                /* a phone is there: all that has to be ready before it is told the hotspot */
{
  static u8 m[JOIN_MOST + 4];
  static char name[34], key[66];
  int runs = view_runs(), have, mode, band;
  EnterCriticalSection(&lk);
  mode = radio.mode; have = radio.have; band = radio.band;
  if (have) { memcpy(name, radio.name, 34); memcpy(key, radio.key, 66); }
  LeaveCriticalSection(&lk);
  if (!now.mode_at || since(now.mode_at) >= 1000) { now.mode_at = GetTickCount() | 1; radio_ask(MODE); }
  if (mode == HOTSPOT) on_at = GetTickCount() | 1;
  /* a new band may take the hotspot away for a moment */
  if (mode >= 0 && mode != HOTSPOT && !now.set_at && !(now.band && since(now.band_at) < 20000) && !by_us() && on_at && since(on_at) < 60000) { turned_off(); return; }     /* it was on a moment ago, and was not turned off here */
  if (mode >= 0 && mode != HOTSPOT) {
    if (!now.set_at || since(now.set_at) > 8000) { if (before < 0) { before = mode; before_keep(); } now.set_at = GetTickCount() | 1; radio_mode(HOTSPOT); }
    now.seen_hotspot = 0;
  }
  if (mode == HOTSPOT && !now.seen_hotspot) {
    now.seen_hotspot = 1; now.hotspot_at = GetTickCount() - (now.set_at ? 0 : 60000);     /* it was on before: no wait for it to be seen */
    say("[hotspot] it is on%s", now.set_at ? "" : " already");
    route(1);
  }
  if (mode == HOTSPOT && (!now.name_at || since(now.name_at) >= 2000) && !have) { now.name_at = GetTickCount() | 1; radio_ask(ACCESS_POINT); }
  if (mode == HOTSPOT && have && !now.band) {
    now.band = 2; now.band_at = GetTickCount();
    if (typed) say("[hotspot] its band is left as it is, %s GHz: its address is known", band ? "5" : "2.4");
    else if (band) say("[hotspot] it is at 5 GHz already");
    else if (may_5ghz()) { now.band = 1; note(L"wireless.band", 1); radio_band(1); }
  }
  if (now.band == 1) {
    if (band) { now.band = 2; now.hotspot_at = GetTickCount(); say("[hotspot] it is at 5 GHz, after %u ms", since(now.band_at)); }     /* begun anew: the phone needs a moment to see it */
    else if (since(now.band_at) > 10000) { now.band = 2; note(L"wireless.band", 0); say("[hotspot] it stays at 2.4 GHz: %u errors", radio.errors); }
    else if (since(now.name_at) >= 1000) { now.name_at = GetTickCount() | 1; radio_ask(ACCESS_POINT); }
  }
  if (!runs && (!now.opened || (now.opened == 1 && since(now.open_at) > 15000))) { now.opened++; now.open_at = GetTickCount(); open_app(); }
  if (now.told && now.wants && now.seen_hotspot && have && now.band == 2 && since(now.hotspot_at) >= 4000 && ((runs && us->listens) || since(now.linked_at) > 25000)) {
    told_way = way();
    say("[phone] it is told the hotspot, at %s GHz, %s; the app %s", band ? "5" : "2.4", told_way == TYPED ? "with the address that was typed in" : told_way ? "with no address" : "with a made-up address", runs && us->listens ? "listens" : "does not listen yet");
    state(COMES_JOINS);
    now.wants = 0;
    phase(ASKED);
    tell(m, join_network(m, sizeof m, name, key, told_way == TYPED ? typed_address : told_way ? 0 : any_address));
    memset(m, 0, sizeof m); memset(name, 0, sizeof name); memset(key, 0, sizeof key);
  } else if (!now.seen_hotspot && since(now.at) > 30000 && us->state != COMES_NO_HOTSPOT) {
    say("[hotspot] it does not come on: mode %d, %u errors", mode, radio.errors);
    state(COMES_NO_HOTSPOT);
  }
}

/* Does the module let the unit and a guest of its hotspot speak at all? That is seen here even when a phone was joined to it by hand. */
static void guests(void)
{
  static u32 at, turn; static int heard; static u32 arrived;
  if (us->arrived != arrived) { arrived = us->arrived; if (arrived) say("[app] %u connections have come to it so far", arrived); }
  if ((!routed && !theirs) || radio.mode != HOTSPOT || now.phase == RUNS) { heard = 0; return; }
  if (heard || since(at) < 1000) return;
  u32 last = 2 + turn++ % 13;                          /* the module is 1; its guests are 2 to 14 */
  if (echo_in(GUESTS | last << 24, 250) == 1) { heard = 1; say("[hotspot] a guest answers an echo of the unit: the module lets the two speak"); }
  at = GetTickCount();
}

static void goes_on(void)
{
  guests();
  int runs = view_runs(), with = runs ? (int)us->session : WITH_NOBODY;
  if (with == WITH_AIR && now.phase != RUNS) { say("[phone] Android Auto runs, %u ms after it was on the hotspot", since(now.in_at)); phase(RUNS); state(COMES_NOT); now.was_with_us = 1; }
  if (now.phase == RUNS && with != WITH_AIR) {
    if (!runs && now.was_with_us) { now.alone = 1; alone_at = GetTickCount(); say("[app] closed while Android Auto ran: it is not opened by itself again on this drive, unless it is opened by hand"); }
    else say("[phone] Android Auto has ended");
    now.was_with_us = 0; now.gone_at = GetTickCount();
    phase(NOBODY);
    if (now.alone && now.linked) bt.close(bt.at);
  }
  if (now.alone && (runs || since(alone_at) > 300000)) now.alone = 0;     /* or no phone has asked for five minutes: it is another drive */
  if (now.linked && now.phase != RUNS) needs_internet();
  if (now.linked && !now.told) where_we_are();
  if (now.phase == MEETS && now.linked) meets();
  if (now.linked && now.told == BY_BUS && link.source && (now.phase == MEETS || (now.phase == IS_IN && us->arrived == now.arrived))) {
    say("[phone] now there is an address it gets through to: it is let go, so that it comes again and is told that one");
    bt.close(bt.at); is_over();
  }
  if (now.phase == IS_IN && now.in_at && since(now.at) > 45000 && us->state == COMES_JOINED) {
    say("[phone] it is on the hotspot, and no connection of its has begun Android Auto in 45 s: %u have come to the app. An echo to the hotspot: %d. The car's internet is from: %d", us->arrived - now.arrived, echo(GUESTS | 0x01000000u), radio.from);
    state(COMES_NO_WAY);
  }
  if (now.phase >= ASKED) {
    if (since(now.mode_at) > (now.phase == RUNS ? 20000u : 5000u)) { now.mode_at = GetTickCount(); radio_ask(MODE); if (now.phase == IS_IN) radio_ask(INTERNET_FROM); }
    if (now.seen_hotspot && radio.mode == HOTSPOT) on_at = GetTickCount() | 1;
    if (now.seen_hotspot && radio.mode >= 0 && radio.mode != HOTSPOT && since(now.band_at) > 20000) {
      if (!by_us()) turned_off();
      else if (!now.set_at || since(now.set_at) > 8000) { now.set_at = GetTickCount() | 1; radio_mode(HOTSPOT); }
    }
    static int count = -1;
    if (now.phase != RUNS && since(now.name_at) > 5000) { now.name_at = GetTickCount() | 1; radio_ask(ACCESS_POINT); }
    if (radio.guests != count) { count = radio.guests; say("[hotspot] devices on it, as the module counts them: %d", count); }
  }
  if (off_at && since(off_at) > 600000) off_at = 0;
  if (now.phase == NOBODY && !now.linked && us->state && us->state != COMES_SILENT && us->state != COMES_NO_SOURCE && !forced() && !(us->state == COMES_NOT_FOUND && given_up) && now.gone_at && since(now.gone_at) > 15000) state(COMES_NOT);
  /* two minutes without a phone: the car goes back to the network it was in */
  if (now.phase == NOBODY && !now.linked && now.gone_at && since(now.gone_at) > 120000) {
    now.gone_at = 0;
    give_back();
  }
}

/* ---- the phone in the car's Bluetooth, and the car's internet ----
 * What was seen in a car (not this program's, see docs/WIRELESS.md):
 * - The connectivity module lets a guest of its hotspot through to the unit only while the unit gets its internet from elsewhere: from a phone over
 *   Bluetooth, or from a stick. CommManager.exe then adds the way back and translates the addresses.
 * - The car connects to the phone's internet by itself, if Bluetooth is chosen for it and Bluetooth tethering is on on the phone.
 * - With the service shown while the car was still connecting to the phone, the phone opened it at once, and the car never got to calls and internet.
 *   So it is shown once the internet is there, or else when the car is done with the phone, see `settled`. Not only with the internet, as in 3.8.5: that may need the choice
 *   changed first, and the phone was then never met at all (seen in a car).
 * - A phone that has looked already does not look again by itself. A short connection of the kind a headset makes has it look. Once for each time the phone
 *   comes, and not before the car's own have settled: made again and again, the car dropped the phone. */
static u32 nudge_user, nudge_at; static volatile int nudge_open;
static void on_nudge(const u8 *e) { if (e[0] == IS_OPEN) { nudge_open = 1; EventModify(wake, 3); } }
static void nudge(void)
{
  static const u8 headset[16] = { 0, 0, 0x11, 0x12, 0, 0, 0x10, 0, 0x80, 0, 0, 0x80, 0x5f, 0x9b, 0x34, 0xfb };
  static int have;
  u32 device = 0;
  int e;
  link.nudged = 1; link.nudged_at = GetTickCount();
  if (!bt.known || !bt.call || !risk_begin(AT_TALK)) return;
  if (!have) { e = bt.user((void *)on_nudge, &nudge_user); if (e) { say("[phone] it cannot be asked to look: %d", e); return; } have = 1; }
  e = bt.known(link.phone, 0, &device);
  if (e && e != 129) { say("[phone] it cannot be asked to look: the car's list says %d", e); return; }     /* 129: it is in the list, as it should be */
  e = bt.call(nudge_user, 18, 0, headset, device, L"", L"", L"", 2011, 0, 18, 0, &nudge_at);
  say("[phone] it has not looked for the service: it is asked to, once: %d (0 and 2 are good)", e);
}

/* ---- calls ----
 * The sound of a call goes from the phone to the car over Bluetooth, also when Android Auto runs on the cable. The car's own Android Auto tells the phone
 * the car's address, and the phone (18.2, read) then connects for calls, looks after that connection and sends calls there; a phone that is not told
 * sends them where it can, which may be itself. So BT.exe is asked for the address, as the car's own program does it: a question that changes nothing,
 * asked with `wireless = 0` as well. For the log it also tells when a call's sound comes and goes. */
static int bt_told;
static void calls(void)
{
  static u32 car_at, sound_at, tell_at, news; static int car_said = -1, tries_left = 24, sound_on, sound_tries = 3;
  if (!bt_told && (!tell_at || since(tell_at) > 5000)) {
    static int told = -1;
    tell_at = GetTickCount() | 1;
    int e = bt_tell();
    if (e != told) say("[wireless] to be told of phones: %d (0 is good)", e);
    told = e; bt_told = !e;
  }
  if (car_known && !us->car_is) {
    memcpy(us->car, car_told, 18);
    __atomic_store_n(&us->car_is, 1, __ATOMIC_RELEASE);
    say("[calls] the car has told its address in Bluetooth: phones are told it");
  }
  if (!car_known && bt_car && (!car_at || since(car_at) > (tries_left > 0 ? 5000u : 60000u))) {     /* at the start of the car BT.exe may not be there yet, or not know it */
    car_at = GetTickCount() | 1;
    if (tries_left > 0) tries_left--;
    int e = bt_car();
    if (e != car_said) say("[calls] the car is asked for its address in Bluetooth: %d (0 is good)", e);
    car_said = e;
  }
  if (bt_told && !sound_on && sound_tries && bt_sound && (!sound_at || since(sound_at) > 5000)) {
    sound_at = GetTickCount() | 1; sound_tries--;
    int e = bt_sound();
    sound_on = !e;
    say("[calls] to be told of their sound: %d (0 is good)", e);
  }
  if (phone_there && !us->met) { us->met = 1; say("[calls] the car has a phone in its Bluetooth"); }
  if (news != sco_news) { news = sco_news; say("[calls] their sound over Bluetooth: state %u, reason %u, message %u", sco_status, sco_factor, news); }
}

static void offers(void)                               /* for a phone on the cable, see together.h */
{
  static u32 asked;
  char name[34], key[66]; int have; u32 band;
  if (!typed || !us->car[0]) { us->offers = 0; return; }
  EnterCriticalSection(&lk);
  have = radio.have; band = (u32)radio.band; memcpy(name, radio.name, 34); memcpy(key, radio.key, 66);
  LeaveCriticalSection(&lk);
  if (have && !(us->offers && us->band == band && !memcmp(us->name, name, 34) && !memcmp(us->key, key, 66))) {
    us->offers = 0;
    memcpy(us->name, name, 34); memcpy(us->key, key, 66); us->band = band;
    __atomic_store_n(&us->offers, 1, __ATOMIC_SEQ_CST);
    say("[hotspot] its name and password are ready for a phone on the cable");
  }
  memset(name, 0, sizeof name); memset(key, 0, sizeof key);
  if (!us->offers && (!asked || since(asked) > 30000)) { asked = GetTickCount() | 1; radio_ask(ACCESS_POINT); }
}

/* Is the car done with connecting to the phone? BT.exe says what it is connected for, each time that changes: eight seconds without a change, and twenty
 * in all. If nothing is heard of it, half a minute, which was enough in the other car. */
static int settled(void) { u32 t = since(link.near_at); return t > (forced() ? 10000u : 30000u) || (t > 20000 && phone_for && phone_for_at && since(phone_for_at) > 8000); }

/* Somebody has tapped "Force Wi-Fi". What was given up or turned off on this drive is forgotten, and the hotspot and the phone's internet do not wait for
 * the phone to ask. Two things stay: a phone on the cable goes first, and one that has just come into the car's Bluetooth is not touched at once. */
static void by_hand(void)
{
  static u32 asked, set; static int sets, on;
  if (us->tries != tries) {
    tries = us->tries;
    settings_now();
    const char *no = !allowed ? "wireless is off in the settings" : us->session == WITH_CABLE ? "a phone is on the cable" : now.phase == RUNS || us->session == WITH_AIR ? "Android Auto runs" : 0;
    say("[wireless] to be tried now, by hand%s%s", no ? ": not done, " : "", no ? no : "");
    if (no) return;
    if (now.linked) { bt.close(bt.at); is_over(); }
    now.alone = 0; off_at = on_at = 0; given_up = not_found = 0;
    link.asked = link.nudged = link.said = link.opened = 0; link.connect_at = link.ask_at = link.first_at = 0;
    link.shown_at = GetTickCount();
    EnterCriticalSection(&lk); radio.mode = radio.from = -1; LeaveCriticalSection(&lk);
    sets = on = 0; asked = set = 0;
    now.gone_at = force_at = GetTickCount() | 1;       /* two minutes without a phone: all is given back, see goes_on */
    state(link.near || !bt.near ? COMES_CALLED : COMES_NO_PHONE);
  }
  if (!force_at) return;
  if (!forced() || us->session == WITH_CABLE) {
    force_at = 0;
    if (us->state == COMES_CALLED || us->state == COMES_NO_PHONE) state(COMES_NOT);
    return;
  }
  if (now.linked || now.phase != NOBODY || (bt.near && !link.near)) return;
  if (us->state == COMES_NO_PHONE) state(COMES_CALLED);
  if (!asked || since(asked) >= 1000) { asked = GetTickCount() | 1; radio_ask(MODE); }
  if (radio.mode == HOTSPOT) {
    if (!on) { on = now.seen_hotspot = 1; say("[hotspot] it is on, before the phone has asked"); route(1); }
    needs_internet();
  } else if (radio.mode >= 0 && sets < 2 && (!set || since(set) > 8000)) {     /* twice: somebody may turn it off again */
    if (before < 0) { before = radio.mode; before_keep(); }
    sets++; set = GetTickCount() | 1;
    radio_mode(HOTSPOT);
  }
}

static void connection(void)
{
  static u32 heard;
  calls();
  if (phone_for != heard) { heard = phone_for; say("[phone] what the car is connected to it for: %x, calls: %s", heard, heard & 1 ? "yes" : "no"); }
  if (pan_said >= 0) { say("[internet] the car's answer to being asked for the phone's: %d (0 is good; else mostly Bluetooth tethering is off on the phone)", pan_said); pan_said = -1; }
  if (nudge_open) { nudge_open = 0; bt.close(nudge_at); say("[phone] it was asked, and that connection is closed again"); }
  if (link.old && !now.linked) { link.old = 0; if (bt.shown) say("[bluetooth] the service is taken back until the car is done with the phone: %d (0 is good)", record_down()); }
  if (link.read_at && since(link.read_at) < 1000) return;
  link.read_at = GetTickCount() | 1;
  static u32 settings_at;
  if (since(settings_at) > 10000) { settings_at = GetTickCount(); settings_now(); }
  offers();
  if (bt.near && (!link.looked_at || since(link.looked_at) >= 3000)) {
    static u8 all[64 * 6];
    int count = 0;
    link.looked_at = GetTickCount() | 1;
    if (!bt.near(all, &count) && count > 0) {
      int same = 0;                                    /* there may be two phones, in any order: the one that was first stays the one that counts */
      for (int i = 0; link.near && i < count && i < 64; i++) same |= !memcmp(all + 6 * i, link.phone, 6);
      link.misses = 0;
      if (!same) {
        memcpy(link.phone, all, 6);
        link.near = 1; link.near_at = link.quiet_at = GetTickCount(); link.opened = now.linked; link.nudged = link.asked = link.said = 0; link.ask_at = link.connect_at = link.first_at = 0;
        EnterCriticalSection(&lk); radio.from = -1; LeaveCriticalSection(&lk);
        say("[phone] one is in the car's Bluetooth");
      }
    } else if (link.near && ++link.misses >= 3) {      /* one that is missed once is still there */
      link.near = link.misses = 0;
      say("[phone] it has left the car's Bluetooth");
      if (us->state == COMES_NO_SOURCE || us->state == COMES_SILENT) state(COMES_NOT);
    }
  }
  int blue = 0, had = link.source;
  link.source = internet(link.ip, &blue);
  if (link.source) link.source_at = GetTickCount() | 1;
  if (link.source && (!had || blue != link.blue)) { link.blue = blue; say("[internet] the car has it from %s", blue ? "a phone, over Bluetooth" : "a stick or a phone on a cable"); }
  if (had && !link.source) say("[internet] the car has it no longer from a phone or a stick");
  if (link.source && us->state == COMES_NO_SOURCE) state(COMES_NOT);
  /* the phone's internet is the last thing the car connects to, so with it the car is done with the phone */
  int near = link.near || !bt.near;
  int done = near && ((link.source && link.blue) || !bt.near || settled());
  /* Not while one is on the cable: the phone would look every 5 s, be sent away each time, and was seen to lose the car's Bluetooth over it, calls and all */
  int cable = us->session == WITH_CABLE && view_runs();
  if ((allowed && done && !cable ? !bt.shown : bt.shown && bt.ours && !now.linked && (!allowed || !near || cable)) && (!link.record_at || since(link.record_at) >= 2000)) {
    int up = !bt.shown, e = up ? record_up() : record_down();
    static int told = -1;
    link.record_at = GetTickCount() | 1;
    if (!e || e != told) say("[bluetooth] the service is %s: %d (0 is good)", up ? "shown to phones" : "taken back", e);
    told = e ? e : -1;
    if (!e && up) { link.shown_at = GetTickCount(); link.said = 0; }
  }
  if (us->session == WITH_CABLE) link.quiet_at = GetTickCount();
  if (!allowed || !link.near || us->session == WITH_CABLE) return;     /* on a cable nothing of the car's has to be changed */
  u32 here = since(link.quiet_at);
  int may = bt.shown && !link.opened && !now.linked && !given_up && !now.alone && !off_at && us->session == WITH_NOBODY;
  int soon = forced() && since(link.near_at) > 15000 && (!link.nudged_at || since(link.nudged_at) > 20000);     /* a phone that is asked too often is dropped by the car */
  if (may && !link.nudged && (soon || here > 30000) && since(link.shown_at) > (soon ? 3000u : 5000u)) nudge();
  /* it looked before the service was there, or does not do this at all */
  if (may && !link.said && since(link.shown_at) > 90000 && (!link.nudged || since(link.nudged_at) > 60000) && (us->state == COMES_NOT || us->state == COMES_CALLED)) { link.said = 1; say("[phone] the one that is connected has not asked in 90 s"); state(COMES_SILENT); }
}

/* ---- is a phone connected to the car at all? ----
 * BT.exe tells every program that has asked for it which phone is connected, and tells a new one the last that it has told the others. So nothing of
 * Bluetooth's own has to be touched to know it. */
static void wait_for_phone(void)                       /* comes back when there is something to do */
{
  u32 read = GetTickCount(), begun = read;
  int early = risk.count[AT_START] <= '1' && risk.count[AT_BLUETOOTH] == '0' && risk.count[AT_TALK] == '0' && proven(0);
  if (early) say("[wireless] it has worked here before, and the last start went well: ready from the start of the car on");
  else say("[wireless] nothing is done until a phone is connected to the car's Bluetooth");
  while (!leaving) {
    if (allowed && early) return;
    if (us->tries != tries) return;                    /* see by_hand */
    if ((before >= 0 || before_from >= 0) && since(begun) > 120000) give_back();     /* no phone on this drive */
    if (allowed && phone_there) { say("[wireless] a phone is connected to the car's Bluetooth"); return; }     /* it goes on telling, see `settled` */
    calls();
    WaitForSingleObject(wake, 1000);
    us->alive++;
    if (since(risk.at[AT_START]) > 30000) risk_over(AT_START);
    if (since(read) > 10000) { read = GetTickCount(); settings_now(); }
  }
}

static DWORD wireless(void *unused)
{
  int e = -1, told = -1, off = 0;
  (void)unused;
  for (int i = 0; i < KINDS; i++) off |= risk.count[i] >= '3' && !risk.on[i];
  if (off) {
    say("[wireless] three times in a row it did not end well (start %c, Bluetooth %c, phone %c): nothing is done until the app has been opened by hand and the unit has started again", risk.count[0], risk.count[1], risk.count[2]);
    state(COMES_OFF);
    for (int seen = 0; ; Sleep(1000)) {
      us->alive++;
      if (seen || !view_runs()) continue;
      seen = 1;
      for (int i = 0; i < KINDS; i++) if (risk.count[i] >= '3') risk.count[i] = '2';
      risk_write();
      say("[wireless] the app has been opened: the next start gets one more try");
    }
  }
  if (!risk.on[AT_START]) return 0;                    /* no note could be written */
  settings_now();
  radio.mode = -1; radio.from = -1;
  if (!radio_load()) { say("[wireless] this unit does not have what it needs: nothing is done"); risk_over(AT_START); return 0; }
  before_read();
  tries = us->tries;
  wait_for_phone();
  if (before >= 0 || before_from >= 0) now.gone_at = GetTickCount() | 1;
  if (leaving) { give_back(); left = 1; return 0; }
  if (!risk_begin(AT_BLUETOOTH)) return 0;
  firewall_service();
  net_load();
  if (!bluetooth_load()) { say("[wireless] this unit does not have what it needs: nothing is done"); risks_over(); return 0; }
  for (u32 t = GetTickCount(); since(t) < 600000 && !leaving; Sleep(1000)) {
    us->alive++;
    e = bluetooth_begin();
    if (e != told) { told = e; say("[bluetooth] ready for a service of ours: %d (0 is good)", e); }
    if (!e) break;
  }
  if (e) { if (leaving) { give_back(); left = 1; } else risks_over(); return 0; }
  u32 ready = GetTickCount();
  risk.at[AT_BLUETOOTH] = ready;
  record_left();
  u8 own[6] = { 0 };
  if (bt.own && !bt.own(own)) {                        /* the last pair comes first */
    u8 mac[6];
    char text[18];
    for (int i = 0; i < 6; i++) mac[i] = own[5 - i];
    mac_text(text, mac);
    if (!us->car_is) memcpy(us->car, text, 18);        /* only for a phone that is given the hotspot, until the car itself has told it */
    else say("[calls] Bluetooth's library names the same address: %s", str_eq(us->car, text) ? "yes" : "NO, the car's own word is taken");
  }
  say("[wireless] ready for a phone");
  while (!leaving) {
    WaitForSingleObject(wake, 250);
    us->alive++;
    has_slept();
    bluetooth_events();
    by_hand();
    connection();
    goes_on();
    for (int i = AT_START; i <= AT_BLUETOOTH; i++) if (since(risk.at[i]) > 30000) risk_over(i);
    if (now.phase == RUNS && since(now.at) > 30000) { risk_over(AT_TALK); proven(1); }
    if (now.phase == NOBODY && !now.linked && since(now.gone_at) > 30000 && since(risk.at[AT_TALK]) > 30000) risk_over(AT_TALK);
    if (since(risk.at[AT_TALK]) > 120000) risk_over(AT_TALK);     /* nothing new has been done for two minutes */
  }
  /* First what the car needs, then the library: a thread of it that still waits for a phone can keep the whole program from ending, even by force */
  give_back();
  if (now.linked) bt.close(bt.at);
  record_down();
  if (bt_told && bt_enough) bt_enough();
  if (bt_told && bt_sound_enough) bt_sound_enough();
  int a = bt.end_user && nudge_user ? bt.end_user(nudge_user) : 0, b = bt.end_service ? bt.end_service(bt.me, bt.service) : -1, c = bt.end_user ? bt.end_user(bt.me) : -1;
  say("[bluetooth] signed off: %d %d %d (0 is good)", a, b, c);
  left = 1;
  return 0;
}

void wireless_end(void)                                /* asked to leave, on Qt's thread */
{
  leaving = 1;
  if (wake) EventModify(wake, 3);
  if (us && radio.request) for (int i = 0; i < 100 && !left; i++) Sleep(20);
  risks_over();                                        /* not a crash */
}

int wireless_first(void)                               /* the very first of all that the service does. 0: nothing of this part may be done */
{
  risk_read(risk.count);
  for (int i = 0; i < KINDS; i++) if (risk.count[i] >= '3') return 0;
  return risk_begin(AT_START);
}

void wireless_begin(void)
{
  DWORD id;
  InitializeCriticalSection(&lk);
  wake = CreateEventW(0, 0, 0, 0);
  HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4, 0, sizeof *us, TOGETHER);
  us = m ? MapViewOfFile(m, 6, 0, 0, 0) : 0;
  if (!wake || !us) { say("[wireless] no memory to share with the app: nothing is done"); return; }
  ihu_thread(0x20000, wireless, 0, 0x10000, &id);
}

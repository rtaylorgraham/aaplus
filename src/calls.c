/* calls.c - the car's own address in Bluetooth, for telephone calls. IHU 3.0, 3.1 and 3.2.
 *
 * The sound of a call goes from the phone to the car over Bluetooth, also with Android Auto on the cable. A phone that is told the car's address
 * connects for calls by itself, looks after that connection and sends calls there; one that is not told sends them where it can, which may be
 * itself. The car's own Android Auto asks BT.exe for that address. So does this, with the same library (IPILib.dll): one question, which changes
 * nothing. Nothing here turns on a hotspot, opens a connection or starts a program. The build for phones without a cable has a service that knows the
 * address as well (service/wireless.c, from where the way of asking comes: it has asked BT.exe in a car, about the phone and not yet about this).
 *
 * The answer comes to a queue with the program's number in its name, and there is one for all of IPILib. guide.c has it if the car's own source for
 * directions is chosen: then the question goes out beside it, and it hands on what comes. Otherwise the queue is made here, and stays until the
 * app ends, as the library cannot be told to forget its end again. So guide.c can start only with the next run of the app then: calls_line.
 *
 * Whether a phone is in the car's Bluetooth is asked for by signing on for the news about it and off again at once: signed on, the car would go on
 * writing to a program that has been ended meanwhile.
 *
 * The address is kept in data\calls.car, as the first phone after a start is often there before BT.exe answers. It is in no log. */
#include "join.h"
#include "unit.h"

enum { ASKED = 5000, SELDOM = 60000, LISTENS = 1500 };  /* ms: between two questions, after the first two dozen, and how long the news about phones is waited for */
static char car[18];
static volatile int is, met, look, ended, own_line;
static int (*tell_car)(void), (*tell)(void), (*enough)(void);
static u32 at32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static int since(u32 t) { return (int)(GetTickCount() - t); }

const char *calls_car(void) { return __atomic_load_n(&is, __ATOMIC_ACQUIRE) ? car : 0; }
int calls_met(void) { return met; }

/* Whether a phone is in the car's Bluetooth for calls right now, and which: for the warning. BT.exe tells the one that is connected as the news are signed on for;
 * if it says nothing twice, there is none. The address stays here, and is in no log. */
static volatile int linked = -1, again, heard_now;
static char linked_phone[13];
static volatile u32 linked_seq;
void calls_again(void) { __atomic_store_n(&again, 1, __ATOMIC_RELEASE); }
static void link_is(int on, const char *phone)
{
  u32 s = __atomic_load_n(&linked_seq, __ATOMIC_RELAXED);
  __atomic_store_n(&linked_seq, s + 1, __ATOMIC_RELEASE);
  memset(linked_phone, 0, sizeof linked_phone);
  if (on && phone) memcpy(linked_phone, phone, 12);
  __atomic_store_n(&linked, on, __ATOMIC_RELEASE);
  __atomic_store_n(&linked_seq, s + 2, __ATOMIC_RELEASE);
}
int calls_linked(const char *phone)
{
  char a[13], p[13];
  int l = -1, k = 0;
  for (int tries = 0; tries < 8; tries++) {
    u32 s = __atomic_load_n(&linked_seq, __ATOMIC_ACQUIRE);
    if (s & 1) { Sleep(0); continue; }
    memcpy(a, linked_phone, 13); l = __atomic_load_n(&linked, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&linked_seq, __ATOMIC_ACQUIRE) == s) break;
    l = -1;
  }
  if (l != 1 || !phone || !a[0]) return l;
  for (; *phone && k < 12; phone++) if (*phone != ':') p[k++] = *phone >= 'a' && *phone <= 'f' ? (char)(*phone - 32) : *phone;
  if (k != 12 || *phone) return l;                     /* it has not said which it is: the one that is there counts */
  return !memcmp(a, p, 12);
}
void calls_look(void) { look = 1; }
int calls_line(void) { return own_line; }

static void file(wchar_t *w, const wchar_t *name) { wsprintfW(w, L"%s%s", g_data, name); }
static void write_file(const wchar_t *name, const char *t, u32 n)
{
  wchar_t w[320];
  DWORD done = 0;
  file(w, name);
  HANDLE f = CreateFileW(w, 0x40000000, 0, 0, 2, 0x80 | 0x80000000u, 0);      /* written through, as in guide.c */
  if (f == INVALID_HANDLE_VALUE) return;
  WriteFile(f, t, n, &done, 0); FlushFileBuffers(f); CloseHandle(f);
}
static u32 read_small(const wchar_t *name, char *t, u32 cap)
{
  wchar_t w[320];
  DWORD got = 0;
  file(w, name);
  if (!ihu_file_exists(w)) return 0;
  HANDLE f = CreateFileW(w, 0x80000000u, 1, 0, 3, 0x80, 0);
  if (f == INVALID_HANDLE_VALUE) return 0;
  if (!ReadFile(f, t, cap, &got, 0)) got = 0;
  CloseHandle(f);
  return got;
}
static int good(char out[18], const char *t, u32 n)
{
  u8 mac[6];
  if (!mac_read(mac, t, n) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) return 0;
  mac_text(out, mac);
  return 1;
}

/* a message to this program: from the queue here, or handed on by guide.c, on its thread */
void calls_hear(const u8 *b, u32 n)
{
  if (n >= 22 && at32(b) == 0x114d) {                  /* BT.exe about the car: how it went, whether Bluetooth is on, its name, its address as twelve digits */
    static volatile int heard;
    u32 o = 18, k = at32(b + o), i = 0;
    char v[12], t[18];
    o = k <= 1000 ? o + 4 + 2 * k : n;
    if (o + 4 + 24 > n || at32(b + o) < 12) return;    /* it does not know it yet */
    for (; i < 12 && !b[o + 5 + 2 * i]; i++) v[i] = (char)b[o + 4 + 2 * i];
    if (i != 12 || __atomic_load_n(&heard, __ATOMIC_ACQUIRE) || !good(t, v, 12)) return;
    if (!is || !str_eq(car, t)) {                      /* another one than was kept: the unit has been changed. Phones read it only as a session begins */
      __atomic_store_n(&is, 0, __ATOMIC_RELEASE);
      memcpy(car, t, sizeof car);
      __atomic_store_n(&is, 1, __ATOMIC_RELEASE);
      write_file(L"calls.car", car, 17);
    }
    __atomic_store_n(&heard, 1, __ATOMIC_RELEASE);
    tell_car = 0;                                      /* not asked again */
    LOG("[calls] the car has told its address in Bluetooth: phones are told it");
  } else if (n >= 26 && at32(b) == 0x1140) {           /* BT.exe: which phone is connected. Its address and its name, which are passed over, then what it is connected for */
    u32 o = 18, k, i = 0;
    char v[13];
    memset(v, 0, sizeof v);
    if (at32(b + o) >= 12 && n >= o + 4 + 24) for (; i < 12 && !b[o + 5 + 2 * i]; i++) v[i] = b[o + 4 + 2 * i] >= 'a' && b[o + 4 + 2 * i] <= 'f' ? (char)(b[o + 4 + 2 * i] - 32) : (char)b[o + 4 + 2 * i];
    for (int j = 0; j < 2 && o + 4 <= n; j++) { k = at32(b + o); o = k <= 1000 ? o + 4 + 2 * k : n; }
    if (o + 4 > n) return;
    k = at32(b + o);
    __atomic_store_n(&heard_now, 1, __ATOMIC_RELEASE);
    link_is(k & 1, i == 12 ? v : 0);
    memset(v, 0, sizeof v);
    if (!k || met) return;
    met = 1;
    LOG("[calls] the car has a phone in its Bluetooth, for: %x, calls: %s", k, k & 1 ? "yes" : "no");
  }
}

static void *queue; static int (*receive)(void *, u8 *, u32, u32 *, u32);
static int line(HANDLE ipi)                            /* the queue, made here. As in service/wireless.c */
{
  static u32 room[64] __attribute__((aligned(8)));
  static wchar_t name[40];
  HANDLE std = dll_load("NStandardLib.dll");
  void *(*instance)(void) = dll_function(ipi, "?GetInstance@IPI_ExternalInterface@@KAPAV1@XZ");
  void (*make)(void *) = dll_function(ipi, "??_FIPI_ExternalInterface@@QAAXXZ");
  void *(*make_queue)(void *) = dll_function(std, "??0NProcMsgReceiver@@QAA@XZ");
  int (*create)(void *, const wchar_t *, u32, u32) = dll_function(std, "?Create@NProcMsgReceiver@@QAAHPB_WKG@Z");
  receive = dll_function(std, "?ReceiveMsg@NProcMsgReceiver@@QAA?AW4NPROC_MSG_RESULT@@PAEKPAKK@Z");
  if (!instance || !make || !make_queue || !create || !receive) { LOG("[calls] the car's library is another one: it is not asked"); return 0; }
  if (instance()) { LOG("[calls] the program has an end in the car's library already: it is not asked"); return 0; }
  u32 *me = ihu_alloc(0x800);
  if (!me) return 0;
  memset(me, 0, 0x800);
  own_line = 1;
  make(me);
  if (!instance()) own_line = 0;
  if (instance() != me) { LOG("[calls] the car's library does not take this program: it is not asked"); return 0; }
  wsprintfW(name, L"ipi_server_%X", me[1]);
  make_queue(room);
  if (!create(room, name, 0x2000, 1)) { LOG("[calls] no queue for the answer"); return 0; }
  queue = room;
  return 1;
}

static void wait(int ms)                               /* and hear meanwhile */
{
  static u8 b[0x2000];
  u32 t = GetTickCount();
  while (!ended && since(t) < ms) {
    u32 n = 0;
    if (!queue) { Sleep(100); continue; }
    int r = receive(queue, b, sizeof b, &n, 250);
    if (r) { if (r != 3) Sleep(200); continue; }       /* 3: nothing has come */
    if (n > sizeof b) continue;
    calls_hear(b, n);
    memset(b, 0, n);                                   /* names and addresses are not kept */
  }
}

static DWORD asks(void *unused)
{
  char t[24], tries = '0', v[24];
  int left = 24, said = -1, told = -1, silent = 0, was = -2;
  u32 at = 0, looked = 0, n = read_small(L"calls.car", t, sizeof t);
  (void)unused;
  if (n == 17 && good(car, t, n)) __atomic_store_n(&is, 1, __ATOMIC_RELEASE);
  LOG("[calls] the car's address in Bluetooth is %s", is ? "known from an earlier run" : "not known yet");
  n = read_small(L"calls.try", t, sizeof t - 1); t[n] = 0;
  if (n > 1 && str_eq(t + 1, APP_VERSION)) tries = t[0];     /* another version of the app may do it better */
  if (tries >= '2' && tries <= '9') { LOGE("[calls] two runs have ended while the car was being asked: it is left alone until the app is updated"); return 0; }
  for (int i = 0; i < 200 && guide_begins() && !ended; i++) Sleep(100);      /* first come, first served: the setting goes before this */
  HANDLE ipi = dll_load("IPILib.dll");
  tell_car = dll_function(ipi, "?RequestGetBluetoothInfo@IPI_BT@@SA?AW4IPI_RESULT@@XZ");
  tell = dll_function(ipi, "?SubscribeConnectDeviceStatus@IPI_BT@@SA?AW4IPI_RESULT@@XZ"); enough = dll_function(ipi, "?UnsubscribeConnectDeviceStatus@IPI_BT@@SA?AW4IPI_RESULT@@XZ");
  if (ended || !tell_car || !tell || !enough) { if (!ended) LOG("[calls] the car's library has no such question"); return 0; }
  n = (u32)fmt(v, sizeof v, "%c%s", tries == '1' ? '2' : '1', APP_VERSION);
  log_flush();
  write_file(L"calls.try", v, n);                 /* until it has gone well once: a run that ends here is counted */
  int open = guide_ready() || line(ipi), first = 1;
  while (!ended && open) {
    int (*ask)(void) = tell_car;
    if (ask && (!at || since(at) > (left > 0 ? ASKED : SELDOM))) {     /* at the start of the car BT.exe may not be there yet, or not know it */
      at = GetTickCount() | 1;
      if (left > 0) left--;
      int e = ask();
      if (e != said) LOG("[calls] the car is asked for its address in Bluetooth: %d (0 is good)", e);
      said = e;
    }
    if (__atomic_exchange_n(&again, 0, __ATOMIC_ACQ_REL) || (!met && (!looked || since(looked) > (look ? ASKED : SELDOM)))) {
      looked = GetTickCount() | 1; look = 0;
      __atomic_store_n(&heard_now, 0, __ATOMIC_RELEASE);
      int e = tell();
      if (e != told) LOG("[calls] whether a phone is in its Bluetooth: %d (0 is good)", e);
      told = e;
      if (!e) {
        wait(LISTENS); enough();
        if (__atomic_load_n(&heard_now, __ATOMIC_ACQUIRE)) silent = 0; else if (++silent >= 2) link_is(0, 0);
        int l = __atomic_load_n(&linked, __ATOMIC_ACQUIRE);
        if (l != was) { was = l; if (l >= 0) LOG("[calls] a phone is connected to the car for calls: %s", l ? "yes" : "no"); }
      }
    }
    if (first) { wchar_t w[320]; first = 0; file(w, L"calls.try"); DeleteFileW(w); }
    wait(500);
  }
  if (first) { wchar_t w[320]; file(w, L"calls.try"); DeleteFileW(w); }
  return 0;
}

static HANDLE runs;
void calls_start(void)
{
  if (str_eq(g_set.bluetooth, "off")) return;
  /* An IHU 3.0 is asked as well, from 3.8.20: its own Android Auto asks the very same way (IPI_BT, the same library,
   * the same answer 0x114D), and its BT.exe runs the same pairing sequence. Not yet seen in a 3.0 car, only on a PC. */
  runs = thread_start("calls", asks, 0, 65536, 252);
}
void calls_end(void) { ended = 1; if (runs) WaitForSingleObject(runs, 1000); }

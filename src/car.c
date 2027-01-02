/* car.c - what the car says: whether it drives, day or night, what else runs, and the things worth knowing in a log */
#include "unit.h"
volatile int car_stock_app;

void *qvi(const char *name)
{
  static volatile int qvi_state, qvi_at_it;
  static HANDLE qvi_dll;
  if (!__atomic_load_n(&qvi_state, __ATOMIC_ACQUIRE)) {
    while (__atomic_exchange_n(&qvi_at_it, 1, __ATOMIC_ACQUIRE)) Sleep(1);
    if (!__atomic_load_n(&qvi_state, __ATOMIC_ACQUIRE)) { qvi_dll = dll_load("QtVictoriaIF.dll"); __atomic_store_n(&qvi_state, 1, __ATOMIC_RELEASE); }
    __atomic_store_n(&qvi_at_it, 0, __ATOMIC_RELEASE);
  }
  return dll_function(qvi_dll, name);
}

/* ---- driving: AbstractQVICIFHUInfoCallBack. Its third entry tells the speed level and whether the driver's use of the screen is
 * restricted. Nothing gives the present value, and the car speaks only when it changes: started in a car that stands, the app heard nothing
 * until the car had driven and stopped again, and the phone kept its keyboard and lists locked all that while. So it counts as standing
 * until the car says otherwise, which it does within moments of moving off. ---- */
static void hu_other(void *self, int a, int b) { (void)self; static int told; if (told++ < 30) LOGD("[car] another message: %x %x", a, b); }
static void hu_gone(void *self) { (void)self; }
static volatile int driving;
int car_driving(void) { return driving; }
static void hu_speed(void *self, int level, int r)
{
  static int before = -1;
  (void)self;
  r = (r & 0xFF) != 0;
  if (before != level * 2 + r) LOG("[car] speed level %d, the driver is %s", level, r ? "restricted" : "free to use everything");
  before = level * 2 + r;
  driving = r;
  session_driving(r);
}
static void *const hu_calls[20] = { (void *)hu_gone, (void *)hu_other, (void *)hu_speed, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other,
                                    (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other, (void *)hu_other };
static const void *const hu_listener[1] = { hu_calls };

/* ---- what runs ---- */
typedef struct { DWORD size, usage, id, heap, module, threads, parent; LONG priority; DWORD flags; wchar_t exe[260]; DWORD base, key; } process_entry;
typedef struct { DWORD size, module, process, global_usage, process_usage; BYTE *base; DWORD bytes; HANDLE handle; wchar_t name[260], path[260]; DWORD flags; } module_entry;
static HANDLE (*snapshot)(DWORD, DWORD);
static BOOL (*snapshot_close)(HANDLE), (*first)(HANDLE, void *), (*next)(HANDLE, void *), (*mod_first)(HANDLE, void *), (*mod_next)(HANDLE, void *);

static int alike(const wchar_t *a, const char *b)
{
  for (; *a && *b; a++, b++) if ((*a | 32) != (*b | 32)) return 0;
  return !*a && !*b;
}

static void tools(void)                                /* of toolhelp.dll; whoever comes first, and twice does no harm */
{
  HANDLE th = dll_load("toolhelp.dll");
  snapshot_close = dll_function(th, "CloseToolhelp32Snapshot");
  first = dll_function(th, "Process32First"); next = dll_function(th, "Process32Next");
  mod_first = dll_function(th, "Module32First"); mod_next = dll_function(th, "Module32Next");
  __atomic_store_n(&snapshot, dll_function(th, "CreateToolhelp32Snapshot"), __ATOMIC_RELEASE);
}

void car_processes(int all)
{
  process_entry p;
  int found = 0;
  HANDLE (*snap)(DWORD, DWORD) = __atomic_load_n(&snapshot, __ATOMIC_ACQUIRE);
  if (!snap || !first || !next) return;
  HANDLE h = snap(2 | 0x40000000, 0);
  if (h == INVALID_HANDLE_VALUE || !h) { LOGD("[car] no list of programs, error %u", GetLastError()); return; }
  p.size = sizeof p;
  if (first(h, &p)) do {
    if (alike(p.exe, "AndroidAuto.exe")) found = 1;
    if (all) LOGD("[car] runs: %S, id %x, %u threads", p.exe, p.id, p.threads);
    p.size = sizeof p;
  } while (next(h, &p));
  if (snapshot_close) snapshot_close(h); else CloseHandle(h);
  if (found != car_stock_app) LOG("[car] the car's own Android Auto %s", found ? "is running" : "has ended");
  car_stock_app = found;
}

u32 car_process_id(const char *name)
{
  process_entry p;
  u32 id = 0, many = 0;
  if (!__atomic_load_n(&snapshot, __ATOMIC_ACQUIRE)) tools();
  HANDLE (*snap)(DWORD, DWORD) = __atomic_load_n(&snapshot, __ATOMIC_ACQUIRE);
  if (!snap || !first || !next) return 0;
  HANDLE h = snap(2 | 0x40000000, 0);
  if (h == INVALID_HANDLE_VALUE || !h) return 0;
  p.size = sizeof p;
  if (first(h, &p)) do { if (alike(p.exe, name)) { id = p.id; many++; } p.size = sizeof p; } while (next(h, &p));
  if (snapshot_close) snapshot_close(h); else CloseHandle(h);
  return many == 1 ? id : 0;
}

static void modules(void)                              /* where our own DLLs lie: a crash gives only an address */
{
  static module_entry m;
  if (!snapshot || !mod_first || !mod_next) return;
  HANDLE h = snapshot(8, 0);
  if (h == INVALID_HANDLE_VALUE || !h) return;
  m.size = sizeof m;
  if (mod_first(h, &m)) do { LOGD("[car] module %S at %x, %x bytes", m.name, (u32)m.base, m.bytes); m.size = sizeof m; } while (mod_next(h, &m));
  if (snapshot_close) snapshot_close(h);
}

/* how busy each processor was since the last time */
static void processors(void)
{
  static BOOL (*idle)(DWORD, DWORD *);
  static u32 was[4], at;
  static int looked;
  if (!looked) { looked = 1; idle = dll_function(dll_load("coredll.dll"), "CeGetIdleTimeEx"); if (!idle) LOG("[car] the unit does not tell how busy it is"); }
  if (!idle) return;
  u32 now = GetTickCount(), ms = now - at;
  char t[120];
  int o = 0;
  for (u32 i = 0; i < 4; i++) {
    DWORD v = 0;
    if (!idle(i + 1, &v)) break;
    u32 free_ms = v - was[i];
    was[i] = v;
    if (at && ms) o += fmt(t + o, (int)sizeof t - o, "%s%u%%", o ? ", " : "", free_ms >= ms ? 0 : 100 - free_ms * 100 / ms);
  }
  at = now;
  if (o) LOGD("[car] processors busy: %s", t);
}

/* ---- day or night. The car sends it to the unit as it changes; the first word of QVICIFCarSignal's record has it: 0 nothing came yet,
 * 1 day, 2 night. The unit also stores a value (GetNightMode, 1 is night), which the car's own programs read once, at their start: in a car
 * it said day through a whole evening. So it counts only until the signal speaks.
 * The signal jumps to night and back within 2 to 8 seconds (logs of an IHU 3.0), and may stop for a while. So what it says first counts at
 * once, a change after that only when it has lasted, and a gap changes nothing. ---- */
#define LASTS 10000
static int lasting(int signal, u32 now)                /* the car's day (0) or night (1) as it is told on; -1: the signal has not spoken yet */
{
  static int told = -1, other;                         /* other: the signal says the other one, since `since` */
  static u32 since;
  if (signal != 1 && signal != 2) return told;
  int n = signal == 2;
  if (told < 0) told = n;
  if (n == told) other = 0;
  else if (!other) { other = 1; since = now; }
  else if (now - since >= LASTS) { told = n; other = 0; }
  return told;
}
static int dark(int mode)
{
  static void *(*settings_make)(void *), *signals;
  static void (*settings_drop)(void *), (*signal_info)(void *, void *);
  static unsigned char (*stored_night)(void *);
  static int looked, last = -1, last_signal = -1, last_stored = -1, last_mode = -1;
  static u32 room[64];                                 /* the unit's object, or the 0x28 bytes of the record */
  if (!looked) {
    looked = 1;
    HANDLE as = dll_load("AppSettingLib.dll");
    settings_make = dll_function(as, "??0APS_UserDataSetting@@QAA@XZ");
    stored_night = dll_function(as, "?GetNightMode@APS_UserDataSetting@@QAAEXZ");
    settings_drop = dll_function(as, "??1APS_UserDataSetting@@UAA@XZ");
    void *(*get)(void) = qvi("?GetInstance@QVICIFCarSignal@@SAPAV1@XZ");
    void (*begin)(void *) = qvi("?Initialize@QVICIFCarSignal@@QAAXXZ");
    signal_info = qvi("?GetInfo@QVICIFCarSignal@@QBA?AUQVICIF_CarSignal_Info@@XZ");
    signals = get && begin && signal_info ? get() : 0;
    if (signals) begin(signals);                       /* without it nothing is received; a second time it does nothing */
    else LOG("[car] no live day/night signal, using the stored setting");
  }
  int stored = -1, signal = 0;
  if (settings_make && stored_night && settings_drop) { settings_make(room); stored = stored_night(room) & 0xFF; settings_drop(room); }
  if (signals) { memset(room, 0, sizeof room); signal_info(signals, room); signal = (int)room[0]; }
  int live = lasting(signal, GetTickCount()), n = live >= 0 ? live : stored == 1;
  if (n != last || signal != last_signal || stored != last_stored || mode != last_mode) {      /* n: also when it is told on, some seconds after the signal */
    LOG("[car] %s (signal %d, stored %d), mode %d", n ? "night" : "day", signal, stored, mode);
    last = n; last_signal = signal; last_stored = stored; last_mode = mode;
  }
  return n;
}

/* ---- the driver display: only read, the car's menu sets it ---- */
static volatile int small_display, display_view = -1, first_known;
static int doubt;                                      /* it said that it is the 8-inch one, but only once */
int car_known(void) { return __atomic_load_n(&first_known, __ATOMIC_ACQUIRE); }
int car_small_display(void) { return small_display; }
int car_display_view(void) { return display_view; }

/* Not on an IHU 3.0: nothing of this was ever asked there, and what the numbers mean there is not known.
 * The kind is what the car's own DIMManager.exe takes for the size of the display (1: the 8-inch one, which gets no picture of any app; 2: the
 * 12.3-inch one). It is read anew each time, and 1 counts when it was said twice in a row: a unit may not know it at first. */
static void look_at_display(void)
{
  static u32 setting[64], user[64];                    /* an APS_SystemSetting has 108 bytes */
  static void *(*user_make)(void *);
  static void (*user_drop)(void *);
  static int (*view_of)(void *), (*theme_of)(void *);
  static void *(*make)(void *);
  static int (*kind_of)(void *);
  static void (*drop)(void *);
  static int asked, kind = -1, theme = -1;
  if (!asked) {
    HANDLE as = dll_load("AppSettingLib.dll");
    asked = 1;
    make = dll_function(as, "??0APS_SystemSetting@@QAA@XZ");
    kind_of = dll_function(as, "?GetCombinedInstrument@APS_SharedMemoryCarConfigGetter@@QAAEXZ");
    drop = dll_function(as, "??1APS_SystemSetting@@UAA@XZ");
    user_make = dll_function(as, "??0APS_UserDataSetting@@QAA@XZ"); user_drop = dll_function(as, "??1APS_UserDataSetting@@UAA@XZ");
    view_of = dll_function(as, "?GetDriverDisplayBackGroundSettings@APS_UserDataSetting@@QAAEXZ");
    theme_of = dll_function(as, "?GetDriverDisplaySkinSettings@APS_UserDataSetting@@QAAEXZ");
  }
  if (make && kind_of && drop) {
    make(setting); int k = kind_of(setting) & 0xFF; drop(setting);
    int small = k == 1 && kind == 1;
    doubt = k == 1 && !small;
    if (k != kind) { kind = k; LOG("[car] the driver display is of kind %d", k); }
    if (small != small_display) {
      small_display = small;
      LOG("[car] %s", small ? "that is the 8-inch one, which shows no map: the phone is not asked for one" : "that is not the 8-inch one after all: the map is asked for again");
      session_map(small ? 0 : g_set.map && g_set.display);
    }
  }
  int v = -1, t = -1;
  if (user_make && user_drop && (view_of || theme_of)) { user_make(user); if (view_of) v = view_of(user) & 0xFF; if (theme_of) t = theme_of(user) & 0xFF; user_drop(user); }
  if (v == display_view && t == theme) return;
  display_view = v; theme = t;
  LOG("[car] the driver display is set to view %d, theme %d", v, t);
}

/* ---- where the car is: AbstractQVICIFLocationCallback. Its second entry gives longitude and latitude in thousandths of a second of arc, then the
 * rest of the record (three shorts and eight bytes, whose meaning is not known) and the satellites. It is called about once a second. ---- */
static int e7(int mas) { return mas / 9 * 25 + mas % 9 * 25 / 9; }      /* 3600000 to 10^7: fits in 32 bits all the way */
static void place_gone(void *self) { (void)self; }
static void place_told(void *self, int lon, int lat, u32 a, u32 b, u32 c, u32 d, const void *satellites, int count)
{
  static int told;
  (void)self; (void)a; (void)b; (void)c; (void)d; (void)satellites; (void)count;
  if ((!lon && !lat) || lon < -648000000 || lon > 648000000 || lat < -324000000 || lat > 324000000) return;
  if (!told) { told = 1; LOG("[car] the first position has come"); }                /* never the position itself */
  session_location(e7(lat), e7(lon));
}
static void *const place_calls[2] = { (void *)place_gone, (void *)place_told };
static const void *const place_listener[1] = { place_calls };

static void place_start(void)
{
  void *(*get)(void) = qvi("?GetInstance@QVICIFLocation@@SAPAV1@XZ");
  void (*begin)(void *) = qvi("?Initialize@QVICIFLocation@@QAAXXZ");
  unsigned char (*listen)(void *, const void *) = qvi("?SetOnEventCallback@QVICIFLocation@@QAA_NPAVAbstractQVICIFLocationCallback@@@Z");
  unsigned char (*ask)(void *, int) = qvi("?RequestGNSSData@QVICIFLocation@@QBA_N_N@Z");
  void *it = get && begin && listen && ask ? get() : 0;
  int heard = 0, asked = 0;
  if (it) { begin(it); heard = listen(it, place_listener) & 0xFF; if (heard) asked = ask(it, 1) & 0xFF; }
  LOG("[car] the car's position is heard: %d, asked for: %d", heard, asked);
}

/* ---- */
static DWORD car_thread(void *unused)
{
  int night = -1;
  (void)unused;
  Sleep(1000);
  tools();
  car_processes(1);
  modules();
  void *(*info)(void) = qvi("?GetInstance@QVICIFHUInfo@@SAPAV1@XZ");
  unsigned char (*listen)(void *, const void *) = qvi("?AddEventCallback@QVICIFHUInfo@@QAA_NPBVAbstractQVICIFHUInfoCallBack@@@Z");
  void *hu = info ? info() : 0;
  LOG("[car] the car's speed messages are heard: %d. Until one comes, the phone is told that the car stands", hu && listen ? listen(hu, hu_listener) & 0xFF : 0);
  const int display = !old_unit();
  int placing = 0;
  for (u32 i = 0; ; i++) {
    int mode = g_set.night, car = dark(mode), n = mode ? mode == 2 : car;      /* keep reading the car during a manual override */
    if (n != night) { night = n; LOG("[car] Android Auto is told: %s%s", n ? "night" : "day", mode ? " (as set by hand)" : ""); session_night(n); }
    if (display && g_set.car_position && !placing) { placing = 1; place_start(); }      /* only on a 3.2, and only once "Position: Car" is chosen: before that the car is not asked */
    if (display) look_at_display();
    const int soon = doubt && !i;                      /* the first phone is told about its map: the second look comes sooner then */
    if (!soon) __atomic_store_n(&first_known, 1, __ATOMIC_RELEASE);
    if (i % 3 == 2) processors();
    if (i % 15 == 14) {
      DWORD m[8] = { 32 }, room[2] = { 0, 0 };
      GlobalMemoryStatus(m);
      GetDiskFreeSpaceExW(g_data, room, 0, 0);
      LOGD("[car] memory in use %u%%, free %u of %u kB, address space free %u kB; disk free %u MB", m[1], m[3] >> 10, m[2] >> 10, m[7] >> 10, room[0] >> 20 | room[1] << 12);
      car_processes(0);
    }
    Sleep(soon ? 500 : 2000);
  }
  return 0;
}
void car_start(void) { thread_start("car", car_thread, 0, 0, 252); }

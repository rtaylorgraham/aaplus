/* service.c - AAProdigyService.exe: what is there from the start of the car on, long before the tile is opened.
 *
 * The app itself runs only while its tile has been opened. Until then the car's own Android Auto gets every phone, also one that is plugged in
 * while the car starts, and with its auto-launch on it then comes to the screen. This program keeps it from the phone in the meantime, in the
 * way the app does it (src/usb.c): the driver's events wake one listener only, the most urgent one, and the car's app begins when it hears
 * AOA_DEVICEATTACH_EVENT. It never hears it, so it never has a session, and without one it does not ask for the screen.
 *
 * A phone that the car's app has already, because it was quicker at the start of the car, is reset once, as the app does it when it is opened:
 * to the car's app that is a phone being unplugged. A small file is written before that and taken away a minute later; found at the next start,
 * it is not done again (take_over = 2 dares it).
 *
 * Nothing of the phone is read here. It waits as an accessory until the app is opened; the event "AAProdigy_held" tells the app that the
 * car's app has not had it, so it needs no reset. While the app runs ("AAProdigy_view" exists) this program only waits.
 *
 * By itself only on an IHU 3.0, where it was made for: from_car_start = 1 turns it on elsewhere, 2 off everywhere, and take_over = 0 as well.
 * Nothing of the car is changed, and nothing is ended: with the app uninstalled, or the setting off, the car's own Android Auto is as before.
 *
 * Built with WIRELESS it is AAProdigyWireless.exe, which has phones without a cable as well: wireless.c.
 *
 * QtArbiter starts a service with the package's ID and expects a Qt application that runs until it is asked to leave. */
#include "service.h"

enum { CONNECTED = 0x80002024u, RESET = 0x00222008u, ROUND = 250 };
wchar_t g_place[300];
#define data g_place
static HANDLE aoa = INVALID_HANDLE_VALUE, events[3], held, ours, burnt;    /* burnt: set when an earlier reset has gone wrong */
static int take_over = 1, from_car_start;

static struct { int cs[8]; } log_lk;
static volatile int stopping, keeper_done;

/* ---- the log: data\logs\view-service.log, which the app copies to a stick with its own; a few lines per drive; begun anew when it has grown.
 * The wireless one also writes service.log in the folder all apps share (applog.h): from its own folder no other program can fetch it ---- */
#ifdef WIRELESS
#include "../ihu/applog.h"
#endif
static void say_v(const char *f, va_list ap)
{
  char line[300];
  wchar_t w[340];
  DWORD put;
  int n = fmt(line, 16, "%9u  ", GetTickCount());
  n += fmt_v(line + n, (int)sizeof line - n - 2, f, ap);
  if (n < 0) n = 0;
  if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
  line[n++] = '\r'; line[n++] = '\n';
  wsprintfW(w, L"%slogs\\view-service.log", data);
  EnterCriticalSection(&log_lk);
  HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, 0, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (h != INVALID_HANDLE_VALUE) {
    DWORD sz = GetFileSize(h, 0);
    if (sz != 0xFFFFFFFFu && sz > 200000) { CloseHandle(h); h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0); }
    if (h != INVALID_HANDLE_VALUE) {
      SetFilePointer(h, 0, 0, FILE_END);
      WriteFile(h, line, (DWORD)n, &put, 0);
      CloseHandle(h);
    }
  }
#ifdef WIRELESS
  applog_write(line, (unsigned)n);
#endif
  LeaveCriticalSection(&log_lk);
}
void say(const char *f, ...) { va_list ap; va_start(ap, f); say_v(f, ap); va_end(ap); }

#ifdef WIRELESS                                        /* what src/firewall.c has from the app's src/log.c */
void log_line(int level, const char *f, ...) { va_list ap; (void)level; va_start(ap, f); say_v(f, ap); va_end(ap); }
static const wchar_t *wide(const char *t, wchar_t *w, int cap) { int i = 0; for (; t[i] && i < cap - 1; i++) w[i] = (wchar_t)t[i]; w[i] = 0; return w; }
HANDLE dll_load(const char *name)
{
  wchar_t w[80];
  HANDLE h = LoadLibraryW(wide(name, w, 80));
  if (!h) say("[dll] %s cannot be loaded, error %u", name, GetLastError());
  return h;
}
void *dll_function(HANDLE dll, const char *name)
{
  wchar_t w[220];
  void *p = dll ? GetProcAddressW(dll, wide(name, w, 220)) : 0;
  if (dll && !p) say("[dll] there is no %s", name);
  return p;
}
#endif

/* ---- the settings that count here, read anew before every phone ---- */
int setting(const char *t, DWORD n, const char *name, int otherwise)
{
  for (DWORD i = 0; i < n; ) {
    DWORD k = 0;
    while (i < n && (t[i] == ' ' || t[i] == '\t')) i++;
    while (name[k] && i + k < n && t[i + k] == name[k]) k++;
    if (!name[k]) {
      DWORD j = i + k;
      while (j < n && (t[j] == ' ' || t[j] == '\t')) j++;
      if (j + 1 < n && t[j] == '=') { j++; while (j < n && (t[j] == ' ' || t[j] == '\t')) j++; if (j < n && t[j] >= '0' && t[j] <= '9') otherwise = t[j] - '0'; }
    }
    while (i < n && t[i] != '\n') i++;
    i++;
  }
  return otherwise;
}
static void settings_read(void)
{
  wchar_t w[320];
  DWORD n = 0;
  wsprintfW(w, L"%ssettings.txt", data);
  char *t = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0;
  take_over = 1; from_car_start = 0;
  if (!t) return;
  take_over = setting(t, n, "take_over", 1);
  from_car_start = setting(t, n, "from_car_start", 0);
  ihu_free(t);
}

static int unit_30(void)                               /* as src/video.c tells them apart */
{
  static int known = -1;
  if (known < 0) { HANDLE h = LoadLibraryW(L"libomxr_core.dll"); known = !h; if (h) FreeLibrary(h); }
  return known;
}
static int wanted(void) { return take_over && from_car_start != 2 && (from_car_start == 1 || unit_30()); }

static int connected(void) { DWORD v = 0, got = 0; return aoa != INVALID_HANDLE_VALUE && DeviceIoControl(aoa, CONNECTED, 0, 0, &v, 4, &got, 0) && v == 1; }
int view_runs(void)
{
  SetLastError(0);
  HANDLE h = CreateEventW(0, 1, 0, L"AAProdigy_view");
  int there = h && GetLastError() == 183;
  if (h) CloseHandle(h);
  return there;
}

static int went_wrong(void)                            /* a reset, here or in the app, after which that program had no time to say that all is well */
{
  wchar_t w[320];
  wsprintfW(w, L"%sservice.try", data);
  if (ihu_file_exists(w)) return 1;
  wsprintfW(w, L"%stakeover.try", data);
  return ihu_file_exists(w);
}

/* ---- a phone the car's own Android Auto had before this program was there ---- */
static volatile u32 reset_at;
static void sleep_stop(u32 ms)
{
  for (u32 left = ms; left && !__atomic_load_n(&stopping, __ATOMIC_ACQUIRE); ) {
    u32 step = left > ROUND ? ROUND : left;
    Sleep(step);
    left -= step;
  }
}
void keep_file(const wchar_t *w, const void *p, DWORD n)
{
  DWORD put;
  HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | 0x80000000u, 0);     /* FILE_FLAG_WRITE_THROUGH */
  if (h == INVALID_HANDLE_VALUE) return;
  WriteFile(h, p, n, &put, 0);
  FlushFileBuffers(h);
  CloseHandle(h);
}
static void mark(int on)
{
  wchar_t w[320];
  wsprintfW(w, L"%sservice.try", data);
  if (on) keep_file(w, "1", 1); else DeleteFileW(w);
}
static void take_from_car(void)
{
  DWORD one = 1, got = 0;
  if (burnt && !WaitForSingleObject(burnt, 0)) { say("the car's own Android Auto has the phone. The last time one was taken from it, the program ended within a minute: it is left to the car"); return; }
  mark(1);
  int r = DeviceIoControl(aoa, RESET, &one, 4, 0, 0, &got, 0);
  __atomic_store_n(&reset_at, GetTickCount() | 1, __ATOMIC_RELEASE);
  say("the car's own Android Auto had the phone before this program was there: reset of the accessory, once: %d, error %u", r, GetLastError());
}

static DWORD keeper(void *unused)
{
  int was_on = -1, with_view = 0, first = 1;
  u32 kept = 0, tried = 0;
  (void)unused;
  while (!__atomic_load_n(&stopping, __ATOMIC_ACQUIRE)) {
    u32 ra = __atomic_load_n(&reset_at, __ATOMIC_ACQUIRE);
    if (ra && GetTickCount() - ra > 60000) { __atomic_store_n(&reset_at, 0, __ATOMIC_RELEASE); mark(0); }
    if (!connected()) { if (held) ResetEvent(held); settings_read(); }     /* no phone: what is set counts for the next one */
    int on = wanted();
    if (on != was_on) { was_on = on; say("the car's own Android Auto is %s (take_over %d, from_car_start %d, IHU 3.0: %d)", on ? "kept from the phone while the app is closed" : "left alone", take_over, from_car_start, unit_30()); }
    if (!on) { sleep_stop(1000); continue; }
    if (aoa == INVALID_HANDLE_VALUE) {
      aoa = CreateFileW(L"AOA1:", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
      if (aoa == INVALID_HANDLE_VALUE) { if (!tried++) say("the driver AOA1: cannot be opened, error %u: nothing is done", GetLastError()); sleep_stop(2000); continue; }
    }
    if (!events[0]) {
      events[0] = CreateEventW(0, 0, 0, L"AOA_DEVICEATTACH_EVENT"); events[1] = CreateEventW(0, 0, 0, L"AOA_DATA_RECV_EVENT"); events[2] = CreateEventW(0, 0, 0, L"AOA_AOAPCMD_COMPLETE_EVENT");
      held = CreateEventW(0, 1, 0, L"AAProdigy_held");
      if (!events[0] || !events[1] || !events[2] || !held) { say("the driver's events cannot be opened, error %u: nothing is done", GetLastError()); break; }
    }
    if (view_runs()) {                                 /* the app keeps the car's own out itself, and counts what it hears */
      if (!with_view) say("the app is open: left to it");
      with_view = 1; first = 0;
      sleep_stop(ROUND);
      continue;
    }
    if (with_view) {
      with_view = 0;
      if (connected() && ours && !WaitForSingleObject(ours, 0)) SetEvent(held);     /* it was the app's, and stays out of the car's reach */
      say("the app has gone: the car's own Android Auto is kept from the phone here again; a phone is %s", connected() ? "there" : "not there");
    }
    if (first) {
      first = 0;
      if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE)) break;
      if (connected()) take_from_car();
    }
    DWORD k = WaitForMultipleObjects(3, events, 0, ROUND);
    if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE)) break;
    if (k == 0) { SetEvent(held); kept++; say("a phone has become an accessory, and the car's own Android Auto was not told: %u so far. It waits for the app to be opened", kept); }
    else if (k > 2 && k != WAIT_TIMEOUT) sleep_stop(1000);
  }
  __atomic_store_n(&keeper_done, 1, __ATOMIC_RELEASE);
  return 0;
}

/* ---- the start: Qt's, by name, as nothing else of Qt is needed ---- */
static struct { void *(*app)(void *, int *, char **, int); void (*app_end)(void *); int (*exec)(void); } qt;
static int qt_load(void)
{
  static const wchar_t *const names[3] = { L"??0QCoreApplication@@QAA@AAHPAPADH@Z", L"??1QCoreApplication@@UAA@XZ", L"?exec@QCoreApplication@@SAHXZ" };
  HANDLE dll = LoadLibraryW(L"Qt5Core.dll");
  void **f = (void **)&qt;
  for (int i = 0; dll && i < 3; i++) if (!(f[i] = GetProcAddressW(dll, names[i]))) return 0;
  return dll != 0;
}

int ihu_main(void)
{
  static u32 app[16] __attribute__((aligned(8)));
  static char *argv[18], text[1024];
  static wchar_t me[260];
  static int argc = 1;
  int n = (int)GetModuleFileNameW(0, me, 259), o = 0;
  for (int i = 0; i < n && o < 300; i++) text[o++] = me[i] < 127 ? (char)me[i] : '?';
  text[o++] = 0;
  argv[0] = text;
  for (const wchar_t *c = ihu_cmdline; c && *c && argc < 16 && o < 1000; ) {     /* Windows CE leaves the program's name out: see src/args.h */
    while (*c == ' ') c++;
    if (!*c) break;
    argv[argc++] = text + o;
    while (*c && *c != ' ' && o < 1000) text[o++] = *c < 127 ? (char)*c : '?', c++;
    text[o++] = 0;
  }
  while (n > 0 && me[n - 1] != L'\\') n--;             /* ...\app\ */
  if (n > 0) n--;
  while (n > 0 && me[n - 1] != L'\\') n--;
  me[n] = 0;
  wsprintfW(data, L"%sdata", me);
  CreateDirectoryW(data, 0);
  wsprintfW(data, L"%sdata\\logs", me);
  CreateDirectoryW(data, 0);
  wsprintfW(data, L"%sdata\\", me);
  SetLastError(0);
  HANDLE one = CreateMutexW(0, 0, L"AAProdigy_service");
  int two = one && GetLastError() == 183;
#ifdef WIRELESS
  /* The unit gives five arguments. Without any it is the app that has started this, as the unit did not (src/net.c): the unit can end only what it
   * has started, and would find the files in use at an update. So it leaves with the app, and as soon as the unit starts one of its own. */
  int by_unit = argc >= 4;
  HANDLE yield = CreateEventW(0, 1, 0, L"AAProdigy_yield");
  if (two && by_unit && yield) {
    SetEvent(yield);
    for (int i = 0; two && i < 80; i++) {
      CloseHandle(one); Sleep(100); SetLastError(0);
      one = CreateMutexW(0, 0, L"AAProdigy_service"); two = one && GetLastError() == 183;
    }
  }
  if (!two && yield) ResetEvent(yield);
#endif
  if (two) return 0;                                   /* it runs already */
  ours = CreateEventW(0, 1, 0, L"AAProdigy_ours"); burnt = CreateEventW(0, 1, 0, L"AAProdigy_burnt");
  if (went_wrong() && burnt) SetEvent(burnt);          /* before the app can start: it does not try either then */
  InitializeCriticalSection(&log_lk);
#ifdef WIRELESS
  wireless_first();
  applog_start(L"\\HDD3", L"AAProdigy", L"service");
#endif
  say("the service of Android Auto+ " APP_VERSION " has started, %d arguments", argc - 1);
#ifdef WIRELESS
  if (!by_unit) say("the app has started it, as the unit had not: it ends with the app");
  else
#endif
  if (!qt_load()) { say("Qt5Core.dll does not have what a service needs: nothing is done"); return 1; }
#ifdef WIRELESS
  if (by_unit)
#endif
  qt.app(app, &argc, argv, 0x050100);
  DWORD id = 0;
  HANDLE th = ihu_thread(0x10000, keeper, 0, 0x10000 /* STACK_SIZE_PARAM_IS_A_RESERVATION */, &id);
  if (th) {
    HANDLE core = LoadLibraryW(L"coredll.dll");
    int (*urgent)(HANDLE, int) = core ? GetProcAddressW(core, L"CeSetThreadPriority") : 0;
    if (urgent) urgent(th, 100);                       /* as the app's listener: before the car's own */
  }
#ifdef WIRELESS
  wireless_begin();
#endif
#ifdef WIRELESS
  int r = 0;
  if (by_unit) r = qt.exec();
  else for (int gone = 0; gone < 2; ) {
    Sleep(ROUND);
    if (yield && !WaitForSingleObject(yield, 0)) { say("the unit has started one of its own: left to that one"); break; }
    gone = view_runs() ? 0 : gone + 1;
  }
#else
  int r = qt.exec();
#endif
#ifdef WIRELESS
  wireless_end();
#endif
  __atomic_store_n(&stopping, 1, __ATOMIC_SEQ_CST);
  if (th) {
    int i = 0;
    for (; i < 50 && !__atomic_load_n(&keeper_done, __ATOMIC_ACQUIRE); i++) Sleep(10);
    if (i == 50 && !__atomic_load_n(&keeper_done, __ATOMIC_ACQUIRE)) say("keeper still running after 500 ms");
    CloseHandle(th);
  }
  if (__atomic_load_n(&reset_at, __ATOMIC_ACQUIRE)) mark(0);     /* in good order */
  say("asked to leave: %d", r);
#ifdef WIRELESS
  /* Bluetooth's library keeps threads of its own, and with those the program stayed after its end, seen in a car: the unit, which starts its services
   * anew when the car wakes, then had one too many, and the new one left again because of the name above */
  if (one) CloseHandle(one);                           /* the name is free even if something of this program stays all the same */
  TerminateProcess((HANDLE)66, 0);                     /* 66: Windows CE's handle for the process itself */
#endif
  return r;
}

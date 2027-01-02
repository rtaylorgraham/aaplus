/* radio.c - the car's source of sound: which one plays, and the request to change it. Only with keep_radio, on an IHU 3.1 or 3.2.
 *
 * The unit gives its sound to a media app that it opens, unasked, so opening this app ends the radio; and once the radio was chosen again, no
 * function of the unit's library for apps gets the sound back: RequestAudioOutputEntertainment only tells whose it is, and
 * ReleaseAudioOutputEntertainment as well (read in the firmware of a 3.2). What changes the source is a message to the unit's audio manager,
 * DirectSourceChange(1, source, 0). QtArbiter.exe sends it for the app that it opens (source 0x92), the car's own Android Auto for itself (0x86).
 *
 * How to send it, and where to read the source that plays, is from SensusCarPlay (klusekP, GPL 3.0; src/route.h and src/quiet.h there), which does
 * both in cars: from the radio to CarPlay and back. The code is written anew. The source is read from the memory of DiPO.exe, the car's own
 * CarPlay, which runs all the time and is told of every change. Only read, and only in the very program that was looked at: its code is summed first.
 * Which number the radio has is not known and need not be: the one that played before is asked for again. */
#include "unit.h"

enum { OURS = 0x92, CARPLAY = 0x5d, ANDROID_AUTO = 0x86 };
enum { CODE = 0x1e000, BYTES = 0x1a000, SUM = 0x4971fd1f, AUDIO = 0xd03a4 };       /* it is always loaded at 0x10000 */
#define OPENING 20000                                  /* ms since the app began, in which the sound comes unasked */
#define SHOWN 5000                                     /* and since it came back to the screen */
#define PATIENCE 4000                                  /* until the car has changed over; seen: 0.2 to 0.6 s */

static HANDLE program;
static BOOL (*peek)(HANDLE, const void *, void *, DWORD, DWORD *);
static HANDLE (*open_process)(DWORD, BOOL, DWORD);
static void *(*make)(void *);
static int (*connect_to)(void *, const wchar_t *), (*send_it)(void *, const u8 *, u32, unsigned short), (*leave)(void *);
static double box[32];                                 /* the library's object, with more room than it takes */
static lock lk;                                        /* one message at a time */
static volatile int begun, usable, hold, failed;       /* usable: the source can be read and asked for; failed: requests in a row that changed nothing */
static volatile int playing, pending;                  /* the source, 0: not known; pending: it is being changed back */
static volatile u32 since, shown_at, took_at;
static volatile int picked;                            /* by the button: 1 the car's sound, 2 the phone's */
static int visible;
static volatile int went_on;                           /* this app was the source when the last run ended, and is as this one begins: the car goes on with what it played */
static u32 back_at[3];                                 /* when it was given back: at most three times a minute */
static int often(void) { return back_at[0] && (int)(GetTickCount() - back_at[0]) < 60000; }

static void marker(wchar_t *w) { wsprintfW(w, L"%sradio.try", g_data); }
static void mark(int on)
{
  wchar_t w[320];
  marker(w);
  if (!on) { DeleteFileW(w); return; }
  log_flush();
  HANDLE f = CreateFileW(w, 0x40000000, 0, 0, 2, 0x80 | 0x80000000u, 0);      /* written through, as in guide.c */
  if (f != (HANDLE)-1) { FlushFileBuffers(f); CloseHandle(f); }
}

static int word(u32 at, u32 *v) { DWORD got = 0; return peek(program, (const void *)(size_t)at, v, 4, &got) && got == 4; }
static int source(void)                                /* 0: not known */
{
  u32 at, v;
  if (!program || !word(AUDIO, &at) || at < 0x10000 || at & 3 || !word(at + 0x4c, &v)) return 0;
  return (int)(v & 255);
}

/* 1: found, 0: not yet, -1: another program */
static int find(void)
{
  static u32 part[1024];
  u32 id = car_process_id("DiPO.exe"), sum = 0x811c9dc5u;
  if (!id) return 0;
  if (!(program = open_process(0, 0, id)) && !(program = open_process(0x1f0fff, 0, id))) { LOG("[radio] the program that knows the source cannot be opened, error %u", GetLastError()); return -1; }
  for (u32 at = CODE; at < CODE + BYTES; at += sizeof part) {
    DWORD got = 0;
    if (!peek(program, (const void *)(size_t)at, part, sizeof part, &got) || got != sizeof part) { LOG("[radio] the program that knows the source cannot be read, error %u", GetLastError()); CloseHandle(program); program = 0; return -1; }
    for (int i = 0; i < 1024; i++) sum = (sum ^ part[i]) * 0x01000193u;
  }
  if (sum == SUM) return 1;
  LOG("[radio] the program that knows the source is another than the one that was looked at (%x): it is left alone", sum);
  CloseHandle(program); program = 0;
  return -1;
}

static int library(void)
{
  HANDLE core = dll_load("coredll.dll"), s = dll_load("NStandardLib.dll");
  peek = dll_function(core, "ReadProcessMemory"); open_process = dll_function(core, "OpenProcess");
  make = dll_function(s, "??0NProcMsgForwarder@@QAA@XZ"); connect_to = dll_function(s, "?Connect@NProcMsgForwarder@@QAAHPB_W@Z");
  send_it = dll_function(s, "?SendMsg@NProcMsgForwarder@@QAA?AW4NPROC_MSG_RESULT@@PBEKG@Z"); leave = dll_function(s, "?Disconnect@NProcMsgForwarder@@QAAHXZ");
  return peek && open_process && make && connect_to && send_it && leave;
}

/* from, to, a call, 0, 0, a running number, the function 0x09020001 as it is written there, the first place, the source, 0 */
static int request(int to)
{
  static unsigned short count;
  static int made;
  lock_in(&lk);
  u8 m[17] = { 0x40, 9, 0x24, 0, 0, (u8)count, (u8)(count >> 8), 0x09, 0x02, 0x01, 0x00, 1, (u8)to, 0, 0, 0, 0 };
  count++;
  mark(1);                                             /* until the message is sent */
  if (!made) { made = 1; make(box); }
  int met = connect_to(box, L"RN_Communication_2"), e = met ? send_it(box, m, sizeof m, 0) : -1;
  if (met) leave(box);
  mark(0);
  lock_out(&lk);
  LOG("[radio] the car is asked for its source %x, it plays %x: connected %d, sent %d (0 is good)", to, playing, met, e);
  return met && !e;
}

static int comes(int to, int ms)
{
  u32 t = GetTickCount();
  while (source() != to && (int)(GetTickCount() - t) < ms) Sleep(50);
  int s = source(), good = s == to;
  LOG("[radio] after %u ms it plays %x", GetTickCount() - t, s);
  failed = good ? 0 : failed + 1;
  if (failed == 2) LOG("[radio] it does not follow: not asked again until the app is started anew");
  return good;
}

static int able(void) { return g_set.keep_radio && __atomic_load_n(&usable, __ATOMIC_ACQUIRE) && failed < 2; }
static int just_opened(void)
{
  u32 now = GetTickCount(), s = __atomic_load_n(&shown_at, __ATOMIC_ACQUIRE);
  return (int)(now - since) < OPENING || (s && (int)(now - s) < SHOWN);
}

/* 1: if the sound is ours now, that is because the unit has opened the app, and it is being given back */
int radio_unasked(void)
{
  if (!able() || !g_set.last_source || often()) return 0;
  if (__atomic_load_n(&went_on, __ATOMIC_ACQUIRE)) return 0;
  return __atomic_load_n(&pending, __ATOMIC_ACQUIRE) || (__atomic_load_n(&playing, __ATOMIC_ACQUIRE) != OURS && just_opened());
}

/* somebody wants to hear the phone, and another source has the sound. 1: the car is asked, and `sound_ours` says when it is */
int radio_take(void)
{
  if (!able()) return 0;
  u32 t = __atomic_load_n(&took_at, __ATOMIC_ACQUIRE);
  if (t && playing != OURS && (int)(GetTickCount() - t) < PATIENCE) return 1;      /* it is on its way */
  __atomic_store_n(&took_at, GetTickCount() | 1, __ATOMIC_RELEASE);
  return request(OURS);
}

int radio_went_on(void) { return able() && __atomic_load_n(&went_on, __ATOMIC_ACQUIRE); }
int radio_state(void) { int p = __atomic_load_n(&playing, __ATOMIC_ACQUIRE); return !able() || !p || !g_set.last_source ? 0 : p == OURS ? 1 : 2; }
void radio_pick(int car) { __atomic_store_n(&picked, car ? 1 : 2, __ATOMIC_RELEASE); }
static void pick(int what)
{
  LOG("[radio] the button: %s", what == 1 ? "the car's sound" : "the phone's");
  if (what == 2) { if (playing != OURS) radio_take(); return; }
  if (playing != OURS || !g_set.last_source) return;
  sound_forget();                                      /* or a touch a moment ago would let the phone have it back at once */
  __atomic_store_n(&took_at, 0, __ATOMIC_RELEASE);
  if (request(g_set.last_source)) comes(g_set.last_source, PATIENCE); else failed++;
}

void radio_opened(int on)                              /* the app is on the screen, or not */
{
  if (on && !visible) __atomic_store_n(&shown_at, GetTickCount() | 1, __ATOMIC_RELEASE);
  visible = on;
}

static void given(void)                                /* the source is ours: by whom? */
{
  u32 t = __atomic_load_n(&took_at, __ATOMIC_ACQUIRE);
  int why = t && (int)(GetTickCount() - t) < PATIENCE + 2000 ? 1 : sound_claimed() ? 2 : went_on ? 6 : !just_opened() ? 3 : !g_set.last_source ? 4 : often() || failed >= 2 ? 5 : 0;
  static const char *const text[] = { "the app was opened and nobody has asked for music: what played before goes on", "as asked for", "somebody has asked for music", "it was chosen in the car", "it is not known what played before", "it was given back too often", "it was when the car was shut off, and the car goes on with it" };
  LOG("[radio] the car's sound is ours: %s", text[why]);
  if (why == 1) failed = 0;
  if (why) return;
  __atomic_store_n(&pending, 1, __ATOMIC_RELEASE);
  back_at[0] = back_at[1]; back_at[1] = back_at[2]; back_at[2] = GetTickCount() | 1;
  if (request(g_set.last_source)) comes(g_set.last_source, PATIENCE); else failed++;
  __atomic_store_n(&playing, source(), __ATOMIC_RELEASE);
  __atomic_store_n(&pending, 0, __ATOMIC_RELEASE);
}

static DWORD radio_thread(void *unused)
{
  (void)unused;
  if (!library()) { LOG("[radio] the unit has no way to ask for a source"); return 0; }
  int f = 0;
  u32 judged = 0;
  for (int i = 0; ; i++) {
    if (!g_set.keep_radio) { __atomic_store_n(&playing, 0, __ATOMIC_RELEASE); Sleep(500); continue; }
    if (!program) {
      if (!(f = find())) { Sleep(i < 20 ? 100 : 2000); continue; }
      if (f < 0) return 0;
    }
    int button = __atomic_exchange_n(&picked, 0, __ATOMIC_ACQ_REL);
    if (button && able()) pick(button);
    int now = source(), was = playing;
    if (!now) {                                        /* it has ended, or was never told */
      u32 v;
      if (!word(AUDIO, &v)) { __atomic_store_n(&usable, 0, __ATOMIC_RELEASE); CloseHandle(program); program = 0; Sleep(2000); continue; }
    } else {
      if (now != was) {
        LOG("[radio] the car plays its source %x, before that %x", now, was);
        __atomic_store_n(&usable, 1, __ATOMIC_RELEASE);
        /* A car that is shut off while the phone plays starts with this app as its source, and opens it. That is not the radio being ended by an app that was
           opened: in cars the radio of days before came on then, until the phone was there (3.8.21 to 3.8.31). Only at the first look of a run. */
        if (!was) __atomic_store_n(&went_on, now == OURS && g_set.source_ours, __ATOMIC_RELEASE); else if (now != OURS) __atomic_store_n(&went_on, 0, __ATOMIC_RELEASE);
        if (now == OURS && !pending) __atomic_store_n(&pending, !went_on && able() && !sound_claimed() && just_opened() && g_set.last_source, __ATOMIC_RELEASE);      /* before the other thread can see it as ours for good */
        __atomic_store_n(&playing, now, __ATOMIC_RELEASE);
        if (now == OURS) { given(); __atomic_store_n(&pending, 0, __ATOMIC_RELEASE); }
        else if (now != CARPLAY && now != ANDROID_AUTO && now != g_set.last_source) { g_set.last_source = now; settings_save(); }      /* what a phone played cannot go on without it */
        __atomic_store_n(&took_at, 0, __ATOMIC_RELEASE);      /* what was asked for has come, or something else: the next wish is a new request, not one that is "on its way" */
      }
    }
    int ours = playing == OURS;
    if (playing && ours != g_set.source_ours) { g_set.source_ours = ours; settings_save(); }      /* after it was given back, if it was */
    u32 t = __atomic_load_n(&took_at, __ATOMIC_ACQUIRE);
    if (t && t != judged && (int)(GetTickCount() - t) > PATIENCE) {
      judged = t;
      if (playing != OURS && ++failed == 2) LOG("[radio] it does not follow: not asked again until the app is started anew");
    }
    Sleep(just_opened() ? 50 : 200);
  }
}

/* at the start as early as can be: the source has to be seen before the unit gives it to us. Again when the setting is chosen */
void radio_start(void)
{
  int none = 0;
  wchar_t w[320];
  if (!since) since = GetTickCount() | 1;
  if (!g_set.keep_radio || old_unit() || hold) return;
  if (!__atomic_compare_exchange_n(&begun, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
  marker(w);
  if (ihu_file_exists(w)) { hold = 1; begun = 0; LOGE("[radio] the last run ended while the car was asked for a source: that is left alone until the setting is chosen anew"); return; }
  if (!thread_start("radio", radio_thread, 0, 65536, 251)) begun = 0;
}
void radio_dare(void) { mark(0); hold = 0; }

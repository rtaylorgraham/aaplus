/* wheel.c - holding the voice button on the steering wheel starts the phone's assistant, as with the car's own Android Auto.
 *
 * The unit offers that button to no app: it goes to HMIManager. That one calls notifyKeyEvent(3, type) of the car's own AndroidAuto.exe each
 * time, whether a phone is connected there or not: type 0 when the button goes down, 1 after 800 ms, 2 when it is let go. The calls to a program lie
 * in a named memory that keeps the last one until the next. We only read it, so nobody loses a call: no waiting on the events, no locks, no writing.
 *
 * Both memories begin with their size, 4 bytes that the unit's NProcSharedMemory puts before what it hands out; the places below count from behind it.
 * In cars another call (8000) follows about 3 ms after the button's. So its words are taken as soon as they are seen, and a hold may miss its press.
 *
 * UI_FUNCDB_SHAREDINFO_MEMORY: +0x80 number of programs, +0x88 + 128 * i the name of number i, "ANDROIDAUTO"
 * UI_FUNCDB_QUEUE_FUNCTION_ii: room, bytes written, bytes read, state, then from +0x10 on the function and its arguments, 4 bytes each */
#include "unit.h"
#include "graph30.h"
#define PROGRAMS 40
/* Function 0 is notifyApplicationScreenStatus(status), by the order of that program's table: 0 when the reversing camera is about to come. On an
 * IHU 3.0 the picture is taken away for it (graph30.c). Seen in one car: the picture was gone 5 to 20 ms after the word, the camera came 0.6 s later. */
#define SCREEN_CALL 0x00210000u
#define NO_WORD 0xFFFFFFFFu
#define KEY_CALL 0x00210002u                           /* service 0x21, Android Auto, function 2: notifyKeyEvent(key, type) */
#define KEY_VOICE 3
enum { PRESSED, HELD, RELEASED };

static const volatile u32 *shared(const wchar_t *name, HANDLE *h, u32 min_size)      /* 0 if nobody has made it yet */
{
  SetLastError(0);
  *h = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4 /* PAGE_READWRITE, as the unit's own do */, 0, 0x100, name);
  if (!*h) return 0;
  const volatile u32 *p = GetLastError() == 183 /* ERROR_ALREADY_EXISTS */ ? MapViewOfFile(*h, 4 /* FILE_MAP_READ */, 0, 0, 0) : 0;
  if (p && p[0] < min_size) { UnmapViewOfFile((void *)p); p = 0; }
  if (!p) { CloseHandle(*h); *h = 0; }
  return p ? p + 1 : 0;                                /* behind the size */
}

static int slot_limit(const volatile u32 *info)
{
  u32 bytes = info[-1];
  if (bytes <= 0x88) return 0;
  u32 max_n = (bytes - 0x88) / 128;
  return max_n > PROGRAMS ? PROGRAMS : (int)max_n;
}

static int number(const volatile u32 *info)            /* of the car's own Android Auto; the last one, should it have been started again */
{
  static const char name[] = "ANDROIDAUTO";
  int n = (int)info[0x80 / 4], cap = slot_limit(info);
  for (int i = (n < 0 || n > cap ? cap : n) - 1; i >= 0; i--) {
    const volatile WORD *w = (const volatile WORD *)info + (0x88 + 128 * i) / 2;
    u32 k = 0;
    while (k < sizeof name && w[k] == (WORD)name[k]) k++;
    if (k == sizeof name) return i;
  }
  return -1;
}

static void names(const volatile u32 *info)            /* for the log: who is in the list, if the one we look for is not */
{
  char t[400] = "";
  int n = (int)info[0x80 / 4], cap = slot_limit(info), o = 0;
  for (int i = 0; i < n && i < cap && o < 370; i++) {
    const volatile WORD *w = (const volatile WORD *)info + (0x88 + 128 * i) / 2;
    if (o) t[o++] = ' ';
    for (int k = 0; k < 24 && w[k] && o < 395; k++) t[o++] = w[k] > 32 && w[k] < 127 ? (char)w[k] : '?';
  }
  t[o] = 0;
  LOG("[wheel] a list of %u bytes with %d programs: %s", info[-1], n, t);
}

static u32 key_type(const volatile u32 *call)          /* of the button's call that lies there, 9: another call. Read twice the same a moment apart, as it is written word by word */
{
  static u32 key, kind, known;                         /* the one understood last: it lies there until the next call, and is not read twice again each time */
  if (call[4] != KEY_CALL) { known = 0; return 9; }
  if (known && call[5] == key && call[6] == kind) return key == KEY_VOICE ? kind : 9;
  for (int tries = 0; tries < 8; tries++) {
    u32 f = call[4], k = call[5], t = call[6];
    if (f != KEY_CALL) { known = 0; return 9; }
    for (volatile int i = 0; i < 3000; i++) { }        /* some microseconds */
    __sync_synchronize();
    if (call[4] == f && call[5] == k && call[6] == t) { key = k; kind = t; known = 1; return k == KEY_VOICE ? t : 9; }
  }
  return 9;
}

static void ask_phone(void)
{
  int r = session_voice();
  LOG("[wheel] %s", r > 0 ? "the phone is asked to listen" : r < 0 ? "the phone listens already" : "no phone is connected");
}

/* ms until the next look. With a phone the next call follows within milliseconds, and nothing keeps the one before it. Without one the button has nobody
 * to call, and a thousand looks a second would be all that the app does. An IHU 3.0 looks on as ever: the camera's word comes the same way */
static u32 rest(u32 down)
{
  int stage = session_stage();
  if (old_unit()) return down ? 1 : 2;
  return stage > AA_IDLE && stage <= AA_RUNNING ? 1 : 50;
}

static DWORD wheel_thread(void *unused)
{
  static const char *const what[] = { "pressed", "held", "let go" };
  const volatile u32 *info = 0, *call = 0;
  HANDLE hi = 0, hc = 0;
  int id = -1, told = 0, listed = 0;
  u32 type = 9, down = 0, alone = 0, seen = 0, last = 0, calls = 0, word = NO_WORD, word_before = NO_WORD, words = 0;
  (void)unused;
  Sleep(2000);
  u32 checked = GetTickCount() - 2000;
  for (;;) {
    if (!call || GetTickCount() - checked >= 2000) {
      checked = GetTickCount();
      if (!info) info = shared(L"UI_FUNCDB_SHAREDINFO_MEMORY", &hi, 0x84);
      int now = info ? number(info) : -1;
      if (now != id || !call) {
        wchar_t name[48];
        if (call) { UnmapViewOfFile((void *)(call - 1)); CloseHandle(hc); call = 0; }
        id = now;
        wsprintfW(name, L"UI_FUNCDB_QUEUE_FUNCTION_%02d", id);
        if (id >= 0) call = shared(name, &hc, 0x1C);
        if (call) { word = word_before = call[4] == SCREEN_CALL ? call[5] : NO_WORD; type = key_type(call); LOG("[wheel] the voice button can be heard, program %d of %d", id, (int)info[0x80 / 4]); }
        else if (!told++) LOG("[wheel] the voice button cannot be heard yet: %s", !info ? "no list of programs" : id < 0 ? "the car's own Android Auto is not in it" : "it has no calls");
        if (!call && info && !listed) { listed = 1; names(info); }
      }
      if (!call) { Sleep(2000); continue; }
    }
    u32 t = key_type(call), f = call[4];               /* the button first: a line in the log takes longer than its call stays */
    if (f != last && calls < 80) { calls++; LOGD("[wheel] the car calls %x", f); }     /* which calls come at all: only their numbers */
    last = f;
    u32 w = f == SCREEN_CALL ? call[5] : NO_WORD;      /* read twice the same */
    if (old_unit() && w == word_before && w != word) {
      word = w;
      if (w != NO_WORD) {
        if (words++ < 400) LOG("[wheel] the car calls %x, value %u, words %x %x %x", f, w, call[1], call[2], call[3]);
        graph30_car_says((int)w);
      }
    }
    word_before = w;
    u32 now = GetTickCount();
    /* A hold whose press was not seen: is it whole, or the next press or release half written over an old hold? That one becomes a press or a
     * release at once; a whole one stays, or another call follows. */
    if (alone && (t != HELD || now - alone > 20)) {
      if (t == 9 || t == HELD) { LOG("[wheel] its press was not seen"); ask_phone(); }
      alone = 0;
    }
    if (t != type) {
      type = t;
      if (t <= RELEASED && seen++ < 60) LOG("[wheel] the voice button is %s", what[t]);
      if (t == PRESSED) down = now | 1;
      else if (t == HELD && (!down || now - down > 2000)) { alone = now | 1; down = 0; }      /* a press that old is another one's: its release was not seen */
      else if (t == HELD && now - down > 500) { ask_phone(); down = 0; }
      else if (t == RELEASED) {
        if (down && now - down >= 800 && now - down < 3000) { LOG("[wheel] it was held for %u ms, and the word for that was not seen", now - down); ask_phone(); }
        down = 0;
      }
    }
    Sleep(rest(down));
  }
  return 0;
}
void wheel_start(void) { thread_start("wheel", wheel_thread, 0, 0, 120); }

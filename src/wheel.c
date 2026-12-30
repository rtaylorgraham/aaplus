/* wheel.c - holding the voice button on the steering wheel starts the phone's assistant, as with the car's own Android Auto.
 *
 * The unit offers that button to no app: it goes to HMIManager. That one calls notifyKeyEvent(3, type) of the car's own AndroidAuto.exe each
 * time, whether a phone is connected there or not: type 0 when the button goes down, 1 after 800 ms, 2 when it is let go. The calls to a program lie
 * in a named memory that keeps the last one until the next. We only read it, so nobody loses a call: no waiting on the events, no locks, no writing.
 *
 * Both memories begin with their size, 4 bytes that the unit's NProcSharedMemory puts before what it hands out; the places below count from behind it.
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

static u32 heading(const volatile u32 *call) { return (call[1] * 31 + call[2]) * 31 + call[3]; }      /* the diagnostic version: the three words in front of a call, as one, to see that they changed */

static DWORD wheel_thread(void *unused)
{
  static const char *const what[] = { "pressed", "held", "let go" };
  const volatile u32 *info = 0, *call = 0;
  HANDLE hi = 0, hc = 0;
  int id = -1, told = 0, listed = 0;
  u32 type = 9, before = 9, down = 0, seen = 0, same = 0, last = 0, calls = 0, word = NO_WORD, word_before = NO_WORD, words = 0;
  u32 kind[24], kinds = 0, key_said = NO_WORD, key_before = NO_WORD, head_said = 0, head_before = 0, key_lines = 0;      /* the diagnostic version: which calls were seen, and the last key told */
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
        if (call) { word = word_before = call[4] == SCREEN_CALL ? call[5] : NO_WORD; type = before = call[4] == KEY_CALL && call[5] == KEY_VOICE ? call[6] : 9; LOG("[wheel] the voice button can be heard, program %d of %d", id, (int)info[0x80 / 4]);
          key_said = key_before = call[4] == KEY_CALL ? (call[5] & 0xFFFF) << 16 | (call[6] & 0xFFFF) : NO_WORD;      /* the call that lies there from before is not a new key */
          head_said = head_before = heading(call);
          LOG("[keys] the car's last call to its own Android Auto so far: %x", call[4]); }
        else if (!told++) LOG("[wheel] the voice button cannot be heard yet: %s", !info ? "no list of programs" : id < 0 ? "the car's own Android Auto is not in it" : "it has no calls");
        if (!call && info && !listed) { listed = 1; names(info); }
      }
      if (!call) { Sleep(2000); continue; }
    }
    u32 f = call[4];
    if (f != last) {                                   /* which calls come at all: only their numbers */
      u32 i = 0;
      if (calls < 4000 && ++calls < 4000) LOGD("[wheel] the car calls %x", f); else if (calls == 4000) { calls++; LOG("[keys] no more lines about the car's calls in this run"); }
      while (i < kinds && kind[i] != f) i++;
      if (i == kinds && kinds < 24) { kind[kinds++] = f; LOG("[keys] the car calls its own Android Auto with %x, for the first time in this run", f); }
    }
    last = f;
    /* The diagnostic version: every key the car tells its own Android Auto, not only the voice button, to see whether the car has noticed a
     * press that never reached our window. Read twice the same, as the button below. Only read and written down.
     * How to read a line: a call is written word by word over the one before it, its number first, so for a moment the key of the last call can stand
     * under a new number. Such a line has another right behind it. A call that is overwritten within 4 ms is missed. The three words in front of a
     * call are written down as they are: the first is not 0 while the call is still being written. They also tell a second call with the same key. */
    u32 kt = f == KEY_CALL ? (call[5] & 0xFFFF) << 16 | (call[6] & 0xFFFF) : NO_WORD;
    u32 head = kt != NO_WORD ? heading(call) : 0;
    if (kt == key_before && head == head_before && (kt != key_said || head != head_said)) {
      key_said = kt; head_said = head;
      if (kt != NO_WORD && key_lines <= 4000) {
        if (key_lines++ < 4000) LOG("[keys] the car tells its own Android Auto: key %u, %u (0 pressed, 1 held, 2 let go), words %x %x %x", kt >> 16, kt & 0xFFFF, call[1], call[2], call[3]);
        else LOG("[keys] no more lines about the car's keys in this run");
      }
    }
    key_before = kt; head_before = head;
    u32 w = f == SCREEN_CALL ? call[5] : NO_WORD;      /* read twice the same, as the button below: but this one is not waited for any longer */
    if (old_unit() && w == word_before && w != word) {
      word = w;
      if (w != NO_WORD) {
        if (words++ < 400) LOG("[wheel] the car calls %x, value %u, words %x %x %x", f, w, call[1], call[2], call[3]);
        graph30_car_says((int)w);
      }
    }
    word_before = w;
    u32 t = call[4] == KEY_CALL && call[5] == KEY_VOICE ? call[6] : 9;
    if (down && GetTickCount() - down > 2000) down = 0;
    same = t == before ? same + 1 : 0;
    /* Read twice the same: a call is written word by word over the one before it. A hold whose press was not seen, as another call came right after
     * it, has to stand for longer. */
    if (t != type && same >= (t == HELD && !down ? 4u : 1u)) {
      type = t;
      if (t <= RELEASED && seen++ < 60) LOG("[wheel] the voice button is %s", what[t]);
      if (t == PRESSED) down = GetTickCount() | 1;
      else if (t == HELD && (!down || GetTickCount() - down > 500)) {
        if (!down) LOG("[wheel] its press was not seen");
        int r = session_voice();
        LOG("[wheel] %s", r > 0 ? "the phone is asked to listen" : r < 0 ? "the phone listens already" : "no phone is connected");
        down = 0;
      }
      else if (t == RELEASED) down = 0;
    }
    before = t;
    Sleep(down ? 1 : 2);                               /* the next call can follow within milliseconds, and nothing keeps the one before it */
  }
  return 0;
}
void wheel_start(void) { thread_start("wheel", wheel_thread, 0, 0, 120); }

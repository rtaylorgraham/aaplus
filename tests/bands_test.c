/* src/bands.c with this PC's own threads: every row of every picture once, never one of an older picture, and nobody at them once it has returned */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
typedef uint32_t u32;
#define LOGE(...) printf(__VA_ARGS__)
#define touch_stack(n) (void)(n)
static DWORD (*body)(void *);
static DWORD WINAPI enter(void *a) { return body(a); }
static int refuse;
static HANDLE life;
static HANDLE thread_start(const char *n, DWORD (*fn)(void *), void *arg, DWORD stack, int prio) { (void)n; (void)stack; (void)prio; if (refuse) return 0; body = fn; return life = CreateThread(0, 0, enter, arg, 0, 0); }
#include "bands_under_test.c"

enum { ROWS = 480 };
static volatile LONG hits[ROWS], inside, bad;
static volatile u32 picture;
static volatile int slow;                              /* 1: the helper dawdles, 2: the caller does */
static int per[2];
static void rows_of(int who, int from, int to)
{
  u32 now = picture;
  InterlockedIncrement(&inside);
  if (from < 0 || to > rows || from >= to) InterlockedIncrement(&bad);
  for (int r = from; r < to; r++) InterlockedIncrement(&hits[r]);
  for (volatile int i = 0; i < 300; i++);
  if (slow == 3 && who) { InterlockedDecrement(&inside); ExitThread(1); }      /* as a unit may do with a thread that has crashed */
  if ((slow == 1 && who) || (slow == 2 && !who)) Sleep(1);
  per[who] += to - from;
  if (now != picture) InterlockedIncrement(&bad);
  InterlockedDecrement(&inside);
}
static int run(int pictures, int n)
{
  int wrong = 0;
  for (int k = 0; k < pictures; k++) {
    for (int i = 0; i < ROWS; i++) hits[i] = 0;
    picture++;
    u32 before = (u32)per[1], helped = bands_paint(rows_of, n);
    if (inside) wrong++;
    for (int i = 0; i < ROWS; i++) wrong += hits[i] != (i < n);
    if (helped != ((u32)per[1] - before + 15) / 16) wrong++;
    if (k % 7 == 0) SwitchToThread();
  }
  return wrong + bad;
}
static int failed;
static void check(const char *what, int ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); failed += !ok; }
int main(void)
{
  setvbuf(stdout, 0, _IONBF, 0);
  refuse = 1; check("no helper can be had: it is said", !bands_open()); check("and one paints all of it", !run(200, 480) && !per[1]);
  refuse = 0; tried = 0; check("a helper", bands_open());
  check("30000 pictures: each row once, nobody left at them", !run(30000, 480)); check("both have painted", per[0] > 0 && per[1] > 0);
  printf("      rows: %d and %d\n", per[0], per[1]);
  slow = 1; check("a helper that dawdles is waited for", !run(20, 480)); slow = 2; per[0] = per[1] = 0; check("a caller that dawdles gets help", !run(15, 480) && per[1] > per[0]); slow = 0;
  check("a last stripe that is not whole", !run(20000, 471)); check("fewer rows than a stripe", !run(20000, 5));
  slow = 3; picture++; for (int k = 0; k < 2000 && WaitForSingleObject(life, 0) == WAIT_TIMEOUT; k++) { Sleep(1); bands_paint(rows_of, 480); }
  check("a helper that dies at its rows does not hold the other up", WaitForSingleObject(life, 1000) == 0);
  slow = 0; bad = 0; per[1] = 0; check("and from then on one paints all of it", !run(200, 480) && !per[1]);
  return failed != 0;
}

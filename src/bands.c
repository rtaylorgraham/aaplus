/* bands.c - the rows of one picture painted by two threads. The display's memory takes a little at a time and lets the processor wait for it: two
 * processors wait side by side. The one who asks paints as well, and takes all of the rows when the helper does not get to run, so
 * nothing is ever slower than it was, and nothing depends on the helper. See cluster.h. */
#include "cluster.h"

enum { NONE, OFFERED, TAKEN, STRIPE = 16 };
static volatile int offer, at;                         /* at: the next row that nobody has */
static int rows;
static void (*work)(int who, int from, int to);
static HANDLE go, done, second;
static int tried;
static u32 (*meanwhile)(void);                         /* what the one who asks does while it waits for the helper: it says in how many ms anew, 0 to 100 */
void bands_meanwhile(u32 (*fn)(void)) { meanwhile = fn; }

static u32 stripes(int who)
{
  u32 n = 0;
  for (int from; (from = __sync_fetch_and_add(&at, STRIPE)) < rows; n++) work(who, from, from + STRIPE < rows ? from + STRIPE : rows);
  return n;
}
static DWORD helper(void *unused)
{
  (void)unused;
  touch_stack(4);
  for (;;) {
    WaitForSingleObject(go, INFINITE);
    if (!__sync_bool_compare_and_swap(&offer, OFFERED, TAKEN)) continue;      /* that picture was finished without it */
    stripes(1);
    __sync_synchronize();
    SetEvent(done);
  }
  return 0;
}

int bands_open(void)                                   /* once, and never closed: it sleeps when there is nothing to paint */
{
  if (tried) return go != 0;
  tried = 1;
  go = CreateEventW(0, 0, 0, 0); done = CreateEventW(0, 0, 0, 0);
  if (go && done && (second = thread_start("map's second painter", helper, 0, 64 * 1024, 252))) return 1;      /* as the one it helps */
  LOGE("[bands] no second painter: one paints all of it");
  if (go) CloseHandle(go);
  if (done) CloseHandle(done);
  go = done = 0;
  return 0;
}

u32 bands_paint(void (*fn)(int who, int from, int to), int n)      /* one asks at a time. It returns when every row is painted and nobody is at them any more; the stripes the helper did */
{
  u32 mine;
  work = fn; rows = n; at = 0;
  __sync_synchronize();
  if (go) { offer = OFFERED; __sync_synchronize(); SetEvent(go); }
  mine = stripes(0);
  if (go && !__sync_bool_compare_and_swap(&offer, OFFERED, NONE)) {
    while (WaitForSingleObject(done, meanwhile ? meanwhile() : 100)) {           /* it is at its last rows, which must not be let go under it: no way out before. Only if it has died: it touches nothing any more */
      if (WaitForSingleObject(second, 0)) continue;
      LOGE("[bands] the second painter has died: one paints all of it from now on");
      go = 0;
      break;
    }
    offer = NONE;
  }
  __sync_synchronize();
  return (u32)((n + STRIPE - 1) / STRIPE) - mine;
}

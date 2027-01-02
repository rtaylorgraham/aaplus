/* plane.c - the live map: draws the phone's second picture on the plane that the unit's own navigation uses for the driver display.
 *
 * It has run in a car in this form (2.4.0-beta, an IHU 3.2). All of it was read in the unit's code (IHU 3.2): "surface 1" of GraphicsLib.dll is a plane of 640x480
 * on the second display output. It has two buffers, and the navigation draws into them whenever it likes. A map drawn into the same two
 * flickers, as a car has shown: every picture of the navigation brings its own map back.
 *
 * So the live map has memory of its own. The display reads the plane from two addresses, which are set when the unit starts; showing the
 * other buffer only changes which of the two is read. Here both are pointed at a buffer of ours. The navigation goes on with its own two,
 * which nobody sees meanwhile, and at the end the two addresses are put back. Nothing is flipped, so no lock of the plane is waited for.
 *
 *   open:  which addresses the car uses (GraphicsLib) -> the display must hold exactly these, or hands off -> two buffers of our own
 *   draw:  the picture into the buffer that is not shown -> both addresses to it
 *   close: the car's two addresses -> only then our memory is given back
 *
 * The addresses stay as they are when a program dies. So the file plane.own says what is ours and what was the car's for as long as it lasts:
 * the crash handler puts them back at once, and if that did not happen either, the next start does.
 * The driver is spoken to directly: GraphicsLib's own class for it ends the program when a call fails.
 *
 * An IHU 3.0 flickers for the same reason (seen in a car) and gets the same cure, asked for by cluster.c. Its library and driver have not been
 * read, so there nothing is taken for granted: the two buffers are asked for by name, the registers are looked for if they are not where a
 * 3.2 has them, and only two neighbours that hold exactly the car's two addresses are ever written. Else clusterout.c draws as before.
 *
 * On an IHU 3.0 there are three buffers: one is shown, one may still be read by the display until its next
 * picture, and the third can be painted at once. The third is in a note of its own, plane.own3: the versions before know plane.own with two only.
 *
 * There the painter does not sleep until a painted picture may be shown: that one stays pending, and the next is painted meanwhile into the third
 * buffer, which left the display when the one that is on it now came. Between two rows the painter looks whether the time has come (meanwhile). At most
 * one is pending. The change is show()'s alone, on the same thread, and never gives anything up by itself: the other painter may be at our memory just then.
 *
 * All on one thread, map.c's (on an IHU 3.0 the one of cluster.c's that paints), but for plane_check, plane_repair, plane_dare and plane_crash. */
#include "unit.h"
#include "strip.h"
#include "cluster.h"

enum { W = 640, H = 480, BYTES = W * H * 4 };
enum { MOST = 3 };                                     /* buffers of our own; two, but for a smoother map */
enum { ORDER = 0x27D, PLACE = 0xF0, OURS = 0x20 };      /* the driver's numbers: the planes of the second output, four bits each */
enum { WHICH = (int)0x80000018u, READ = (int)0x8000000Cu, WRITE = (int)0x80000008u, VERSION = 0x12090003 };
enum { OBJECT = 0x400, TAKEN_MOST = 10, TAKEN_SPAN = 60000, REST = 20 };   /* so often in a row, less than a minute apart, may the car take the display back; the largest object is known to have 0xD4 bytes; REST: a picture of the display takes 17 ms */
#define GUARD 0x5AFE0B1Du

typedef struct { u32 body[OBJECT / 4], guard[4]; } object;
typedef struct { void *base, *first; u32 first_protect, size, state, protect, type; } region;     /* MEMORY_BASIC_INFORMATION */
typedef struct { int w, h, zero; u32 shown, back, more; } surface;

static struct {
  void (*make)(void *); void (*end)(void *);
  int (*open)(void *, int, int);
  void (*show)(void *, int);
  int (*width)(void *); int (*height)(void *);
  u32 (*front)(void *); u32 (*back)(void *);
  void *(*reserve)(int, int, surface *); int (*release)(void *);
  void (*info)(int, unsigned, surface *);
  void (*view_make)(void *); void (*view_end)(void *);
  int (*view)(void *, u32, u32, u32 *); int (*view_close)(void *);
  DWORD (*query)(const void *, region *, DWORD);
} f;

static HANDLE driver;
static u32 FIRST = 0x1B6, SECOND = 0x1B7;                /* the driver's numbers for the two addresses of plane 2 */
static int no_order;                                   /* an IHU 3.0 whose ORDER does not say what a 3.2's does */
static object window[MOST] __attribute__((aligned(64)));
static int view_built[MOST], view_open[MOST];
static void *piece[MOST];
static u8 *mem[MOST];
static u32 *copy[MOST];                                   /* what is in mem, in memory that is quick to read. 0: there was none left, all is written every time */
static int filled[MOST];                                  /* copy says what is there */
static struct { u32 n, waited, helped, ms, cpu, held; } cost;    /* since the last line in the log: pictures, ms before the buffer was free, stripes of rows by the second painter, ms of painting, ms the processor worked at it, and ms held back by the pacer */
static struct { u32 line[W] __attribute__((aligned(64))), wide[1936] __attribute__((aligned(64))); u32 put, left, near; } desk[2];      /* one for each who paints; the memory is slow to write in small pieces */
static int way, many = 2;                              /* WAY_PLAIN and so on, and how many buffers there are */
static int shown_last;                                 /* the buffer that is on the display, -1: none yet */
static u32 left_at[MOST];                              /* when each was taken off the display */
static struct { u32 n, ms; } timed[2];                 /* of pictures written four points at a time, and sixteen */
static int quicker;                                    /* 1: four, 2: sixteen, 0: not known yet; for this run */
static u32 share, share_sum, share_n;                  /* how much of a picture is written, in percent: of late, by sixteens, and since plane_wrote */
static u32 moves;                                      /* how much of a picture is written, of the last eight, in eighths of a percent */
static int lively;                                     /* it is much: from LIVELY on until it is under CALM, or no picture came for PAUSED ms */
static int steady, dear;                               /* the map stands: from less than STILL on until it is CALM; dear: so many pictures not to be painted exactly */
static u32 exact_n;                                    /* for the log: pictures painted exactly */
static u32 phys[MOST], cars[2];                           /* ours, and the car's */
static volatile int ours;                              /* the display may be reading our memory */
static volatile int changing;                          /* between the last look at `stop` and the end of the write */
static volatile int stop;                              /* the program ends or has crashed: nothing of ours goes on the display any more in this run */
static int state;                                      /* 0 closed, 1 open, -1 it cannot be done on this unit or did not work */
static int next, uncovered;                            /* uncovered: the navigation had hidden the plane and it was shown for us */
static u32 frames, taken, slowest, last_at, paints;       /* paints: buffers painted; with two buffers the same as frames */
static int pending = -1;                               /* the buffer that is painted and waits for its time, -1: none */
static u32 pending_at;
static const char *failed; static u32 failed_a, failed_b;      /* why show() could not, until give_up */
static struct { u32 n, late, most; } ahead;            /* for the log: pictures that were pending, and how much later than it was to be one was shown, in ms */
static int tell;                                       /* it is time for the lines in the log, as soon as nobody paints */
static u32 taken_row, taken_at;                        /* how many times in a row, and when last */
static volatile int hold;                              /* the last run ended while this was starting */
static int marked;
static int looked_ok;                                  /* the unit's library has all that is needed */

/* ---- as video.c does with the decoder: a mark on the disk while it starts, so that nothing fails again and again ---- */
static int keep(const wchar_t *w, const void *what, DWORD n)      /* 1: all of it is on the disk */
{
  DWORD put = 0;
  HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | 0x80000000u, 0);     /* FILE_FLAG_WRITE_THROUGH */
  if (h == INVALID_HANDLE_VALUE) return 0;
  int ok = WriteFile(h, what, n, &put, 0) && put == n;
  ok = FlushFileBuffers(h) && ok;
  CloseHandle(h);
  return ok;
}
static int on_30(void) { static int known; if (!known) known = ihu30() && old_unit() ? 1 : 2; return known == 1; }      /* what a 3.2 does stays as it was */
static void marker(wchar_t *w) { wsprintfW(w, L"%splane.try", g_data); }
static void mark(int on)
{
  wchar_t w[320];
  if (on == marked) return;
  marked = on;
  marker(w);
  if (!on) { DeleteFileW(w); return; }
  log_flush();
  keep(w, "1", 1);
}
void plane_check(void)
{
  wchar_t w[320];
  marker(w);
  if (!ihu_file_exists(w)) return;
  hold = marked = 1;
  LOGE("[plane] the last run ended while the live map was starting: it is left alone until \"Live\" is chosen anew");
}
void plane_dare(void) { if (hold) { mark(0); hold = 0; } }      /* the mark first: held, the map's thread does not touch it */

int plane_held(void) { return hold; }

/* ---- the display's registers ---- */
static int read_register(u32 number, u32 *value) { DWORD got = 0; return DeviceIoControl(driver, READ, &number, 4, value, 4, &got, 0) && got == 4; }
static int write_both(u32 first, u32 second)           /* in one call, with the driver's own lock around the two */
{
  u32 a[7] = { 2, FIRST, first, 0xFFFFFFFFu, SECOND, second, 0xFFFFFFFFu }, none[4];
  DWORD got = 0;
  return DeviceIoControl(driver, WRITE, a, sizeof a, none, sizeof none, &got, 0) != 0;
}
/* GraphicsLib.dll as it lies in memory: on an IHU 3.0 it is in the ROM, where its file cannot be read */
static const u8 *library(u32 *n)
{
  region m;
  u32 at = (u32)(size_t)f.open & ~0xFFFu, base = 0, end = 0;
  memset(&m, 0, sizeof m);
  if (!at || !f.query((void *)(size_t)at, &m, sizeof m)) return 0;
  base = (u32)(size_t)m.first ? (u32)(size_t)m.first : (u32)(size_t)m.base;
  for (end = base; end - base < 0x200000; end += m.size) {      /* as far as it can be read in one go */
    if (!f.query((void *)(size_t)end, &m, sizeof m) || !m.size || m.state != 0x1000 || (m.protect & 0x101) || (m.first && (u32)(size_t)m.first != base)) break;
  }
  if (at < base || at >= end) return 0;
  *n = end - base < 0x200000 ? end - base : 0x200000;
  return (const u8 *)(size_t)base;
}
static int version_of_library(int nth, wchar_t *to)    /* the driver's version, "11.103" on a 3.2, that the unit's own library asks for */
{
  u32 n = 0;
  const wchar_t *w = (const wchar_t *)(const void *)library(&n);
  for (u32 i = 1; w && i + 7 < n / 2; i++) {
    int k = 0;
    if (w[i - 1] || w[i] != '1' || w[i + 2] != '.') continue;
    while (k < 6 && (k == 2 || (w[i + k] >= '0' && w[i + k] <= '9'))) k++;
    if (k < 5 || w[i + k] || nth--) continue;
    memcpy(to, w + i, (size_t)(k + 1) * sizeof *w);
    return k + 1;
  }
  return 0;
}
static void keep_library(void)                         /* once, for whoever has to find out why it did not work */
{
  wchar_t w[320];
  u32 n = 0;
  const u8 *p;
  wsprintfW(w, L"%sgraphicslib.mem", g_data);
  if (ihu_file_exists(w) || !(p = library(&n))) return;
  LOG("[plane] the unit's library, %u bytes at %x, is kept for reading: %d", n, (u32)(size_t)p, keep(w, p, n));
}
static int says_version(HANDLE h, const wchar_t *v, u32 bytes) { DWORD got = 0; return DeviceIoControl(h, VERSION, (void *)(size_t)v, bytes, 0, 0, &got, 0) != 0; }

static int driver_open(void)
{
  static const wchar_t version[] = L"11.103";
  if (driver) return 1;
  HANDLE h = CreateFileW(L"DTD1:", GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) { LOGE("[plane] the display's driver cannot be opened, error %u", GetLastError()); return 0; }
  int right = says_version(h, version, sizeof version);
  for (int i = 0; !right && on_30() && i < 4; i++) {
    wchar_t v[8];
    int n = version_of_library(i, v);
    if (!n) break;
    right = says_version(h, v, (u32)n * sizeof *v);
    LOG("[plane] the unit's library knows the driver as %S: %s", v, right ? "that is it" : "refused");
  }
  if (!right) { LOGE("[plane] the display's driver is another version than 11.103"); CloseHandle(h); return 0; }
  __sync_synchronize();
  driver = h;
  return 1;
}

/* ---- the unit's library ---- */
static int look_up(void)
{
  static int done;
  if (done) return done > 0;
  done = -1;
  HANDLE g = dll_load("GraphicsLib.dll"), core = dll_load("coredll.dll");
  if (!g || !core) return 0;
  f.make = dll_function(g, "??0NPrimarySurface@@QAA@XZ");
  f.end = dll_function(g, "??1NPrimarySurface@@UAA@XZ");
  f.open = dll_function(g, "?Open@NPrimarySurface@@QAAHHH@Z");
  f.show = dll_function(g, "?Show@NPrimarySurface@@QAAXH@Z");
  f.width = dll_function(g, "?GetWidth@NSurface@@QAAHXZ");
  f.height = dll_function(g, "?GetHeight@NSurface@@QAAHXZ");
  f.front = dll_function(g, "?GetCurrentDisplayingAddress@NSurface@@QAAKXZ");
  f.back = dll_function(g, "?GetCurrent3DRenderAddress@NSurface@@QAAKXZ");
  f.reserve = dll_function(g, "NGFX_CreatePixmapSurface");
  f.release = dll_function(g, "NGFX_DeletePixmapSurface");
  f.info = dll_function(g, "NGFX_GetSurfaceInfo");
  f.view_make = dll_function(g, "??0NUGMAccess@@QAA@XZ");
  f.view_end = dll_function(g, "??1NUGMAccess@@UAA@XZ");
  f.view = dll_function(g, "?Open@NUGMAccess@@QAAHKKPAK@Z");
  f.view_close = dll_function(g, "?Close@NUGMAccess@@QAAHXZ");
  f.query = dll_function(core, "VirtualQuery");
  if (!f.make || !f.end || !f.open || !f.show || !f.width || !f.height || !f.front || !f.back || !f.reserve || !f.release || !f.info
      || !f.view_make || !f.view_end || !f.view || !f.view_close || !f.query) return 0;
  done = looked_ok = 1;
  return 1;
}

static void fresh(object *o) { memset(o, 0, sizeof *o); for (int i = 0; i < 4; i++) o->guard[i] = GUARD; }
static int whole(const object *o) { for (int i = 0; i < 4; i++) if (o->guard[i] != GUARD) return 0; return 1; }
static int apart(u32 a, u32 b) { return a && b && !((a | b) & 15) && a <= 0xFFFFFFFFu - BYTES && b <= 0xFFFFFFFFu - BYTES && (a < b ? b - a : a - b) >= BYTES; }

/* the addresses that the car's own programs draw to, from the memory they share, in the order of the two registers: swapped, the navigation
 * would paint what is on show. show: the plane is put among those of the second output */
static int cars_by_name(const object *s, u32 *a, u32 *b)      /* an IHU 3.0, whose object may look different inside. Their order: as the registers had it */
{
  for (int i = 0; i < 10; i++) {                       /* the navigation may flip between the two questions */
    *a = f.front((void *)(size_t)s->body); *b = f.back((void *)(size_t)s->body);
    if (*a == *b) *b = f.front((void *)(size_t)s->body);      /* it did: then this is the other one */
    if (apart(*a, *b)) {
      if (*a == cars[1] && *b == cars[0]) { *a = cars[0]; *b = cars[1]; }
      return 1;
    }
    Sleep(1);
  }
  return 0;
}
static int cars_own(u32 *a, u32 *b, int show)
{
  static object s __attribute__((aligned(64)));
  fresh(&s);
  f.make(s.body);
  int old = on_30(), ok = f.open(s.body, 1, old) == 1 && whole(&s) && (old || s.body[2] == 2) && f.width(s.body) == W && f.height(s.body) == H;      /* word 2: the number of its plane */
  if (ok && old) ok = cars_by_name(&s, a, b);
  else if (ok) {
    u32 shown = f.front(s.body);                       /* only this one: the navigation may flip before a second question */
    *a = s.body[8]; *b = s.body[9];
    ok = apart(*a, *b) && (shown == *a || shown == *b);
  }
  else LOGE("[plane] surface 1 is not as we know it: plane %u", s.body[2]);
  if (ok && show) f.show(s.body, old ? 0 : -1);                  /* at once, without a flip */
  f.end(s.body);
  return ok;
}
static int is_ours(u32 a) { return a && (a == phys[0] || a == phys[1] || a == phys[2]); }

static int writable(const u8 *p)                       /* all of a buffer is there, and may be written */
{
  region m;
  memset(&m, 0, sizeof m);
  if (!p || ((u32)(size_t)p & 3) || !f.query(p, &m, sizeof m)) return 0;
  if (m.state != 0x1000 || (m.protect & 0x101) || !(m.protect & 0x44)) return 0;     /* committed; not closed, no guard; read and write */
  u32 at = (u32)(p - (const u8 *)m.base);
  return at < m.size && BYTES <= m.size - at;
}

/* ---- what is left behind if the program dies ---- */
static void own_file(wchar_t *w) { wsprintfW(w, L"%splane.own", g_data); }
static void own3_file(wchar_t *w) { wsprintfW(w, L"%splane.own3", g_data); }
static u32 third;                                      /* plane_repair: the third buffer of the run that died */
void plane_stop(void) { stop = 1; __sync_synchronize(); }
int plane_stopped(void) { return stop; }
int plane_busy(void) { return ours || changing; }
void plane_crash(void)                                 /* from the crash handler, on any thread; the others go on meanwhile */
{
  u32 a = 0, b = 0;
  plane_stop();
  for (int i = 0; i < 50 && changing; i++) Sleep(2);   /* not for ever: the crash may be in there */
  __sync_synchronize();
  if (!ours || !driver) return;
  u32 c0 = cars[0], c1 = cars[1];
  if (!apart(c0, c1)) return;
  int known = read_register(FIRST, &a) && read_register(SECOND, &b);
  if (!known || is_ours(a) || is_ours(b)) write_both(c0, c1);      /* `ours` stays: if the program lives on, let_go does the rest */
}
/* an IHU 3.0: where are the two addresses? Only looked at, in the part that a 3.2 is known to have. A run that died has left its own there */
static int holds(u32 number, u32 a, u32 b) { u32 v = 0; return read_register(number, &v) && v && (v == a || v == b); }
static int holds_old(u32 number, u32 a, u32 b) { return holds(number, a, b) || (third && holds(number, third, third)); }
static int find_registers(u32 oa, u32 ob, u32 a, u32 b)
{
  int pairs = 0;
  if (!on_30() || (holds(FIRST, a, b) && holds(SECOND, a, b)) || (holds_old(FIRST, oa, ob) && holds_old(SECOND, oa, ob))) return 1;
  for (u32 r = 0x100; r < ORDER; r++) {
    u32 v = 0, w = 0;
    if (!read_register(r, &v) || !v) continue;
    int old = oa && ob && (v == oa || v == ob || (third && v == third));       /* what a run that died has left there: its own, the same in both while it drew */
    if (v != a && v != b && !old) continue;
    LOG("[plane] register %x holds %x", r, v);
    if (read_register(r + 1, &w) && w && (old ? w == oa || w == ob || (third && w == third) : w != v && (w == a || w == b))) { if (!pairs++) { FIRST = r; SECOND = r + 1; } }
  }
  LOG("[plane] the car's %x and %x are in %d pairs of registers, the first is %x", a, b, pairs, FIRST);
  return pairs == 1;
}
void plane_repair(void)                                /* at the start, once Qt is up */
{
  wchar_t w[320], tries[320], own3[320];
  DWORD n = 0;
  u32 a, b, now[2], *was;
  own_file(w);
  if (!ihu_file_exists(w)) return;
  /* a repair that ends the program must not do so at every start */
  wsprintfW(tries, L"%splane.fix", g_data);
  u8 *t = ihu_file_exists(tries) ? ihu_read_file(tries, &n) : 0, count = t && n ? t[0] : 0;
  if (t) ihu_free(t);
  if (count >= 2) {
    LOGE("[plane] putting the car's map back has ended the program twice: it is left alone. A restart of the unit does it");
    DeleteFileW(w); DeleteFileW(tries);
    return;
  }
  count++;
  keep(tries, &count, 1);
  n = 0;
  was = ihu_read_file(w, &n);
  int done = was && n != 8 && n != 16;                 /* shorter: the run ended before anything was changed */
  if (was && n == 16) { cars[0] = was[2]; cars[1] = was[3]; }
  third = 0;
  own3_file(own3);
  if (was && !done && ihu_file_exists(own3)) {         /* only if it is of the same run */
    u32 *more = ihu_read_file(own3, &n);
    if (more && n == 12 && more[0] == was[0] && more[1] == was[1]) third = more[2];
    if (more) ihu_free(more);
  }
  if (was && !done && look_up() && driver_open() && cars_own(&a, &b, 0) && find_registers(was[0], was[1], a, b) && read_register(FIRST, &now[0]) && read_register(SECOND, &now[1])) {
    int left = apart(was[0], was[1]) && (now[0] == was[0] || now[0] == was[1] || now[1] == was[0] || now[1] == was[1] || (third && (now[0] == third || now[1] == third))) && !(now[0] == a && now[1] == b);
    done = !left || write_both(a, b);
    if (left) LOGE("[plane] the last run ended with its map on the driver display: the car's own is put back: %s", done ? "done" : "refused");
    else LOG("[plane] the last run ended with its map on the driver display; the car has its own back already");
  } else if (!done) LOGE("[plane] the last run ended with its map on the driver display, and it cannot be looked at: again at the next start");
  if (was) ihu_free(was);
  if (done) { DeleteFileW(w); DeleteFileW(own3); }
  third = 0;
  DeleteFileW(tries);
}

/* ---- */
static void drop(int i)                                /* a buffer that the display does not read */
{
  if (view_open[i]) f.view_close(window[i].body);
  if (view_built[i]) f.view_end(window[i].body);
  if (piece[i]) f.release(piece[i]);
  view_open[i] = view_built[i] = 0; piece[i] = 0; mem[i] = 0; phys[i] = 0;
  if (copy[i]) ihu_free(copy[i]);
  copy[i] = 0; filled[i] = 0;
}
static void let_go(void)                               /* never while the second painter is at a picture. the car's addresses first, our memory after that. Refused: all stays, `ours` too, and plane_close or plane_forget tries again */
{
  wchar_t w[320];
  pending = -1;
  if (ours) {
    u32 a = 0, b = 0;
    int known = read_register(FIRST, &a) && read_register(SECOND, &b);
    if (!known || is_ours(a) || is_ours(b)) {          /* another's addresses are not touched */
      u32 na = 0, nb = 0;
      int fresh_cars = cars_own(&na, &nb, 0);
      surface s;
      memset(&s, 0, sizeof s);
      if (uncovered) f.info(0, 1, &s);                 /* the navigation had nothing to show: no old map of its own comes back */
      int own_buf = 0;
      for (int i = 0; i < MOST; i++) own_buf |= mem[i] && (s.shown == (u32)(size_t)mem[i] || s.back == (u32)(size_t)mem[i]);
      if (uncovered && !own_buf && s.w == W && s.h == H && writable((u8 *)(size_t)s.shown) && writable((u8 *)(size_t)s.back)) { memset((void *)(size_t)s.shown, 0, BYTES); memset((void *)(size_t)s.back, 0, BYTES); }
      changing = 1;
      __sync_synchronize();
      if (fresh_cars) { cars[0] = na; cars[1] = nb; }
      int ok = write_both(cars[0], cars[1]);
      __sync_synchronize();
      changing = 0;
      if (!ok) { LOGE("[plane] the car's addresses cannot be put back"); return; }
    }
    Sleep(3 * REST);                                   /* the display still reads the old one until its next picture */
    own_file(w);
    DeleteFileW(w);
    own3_file(w);
    DeleteFileW(w);
    __sync_synchronize();
    ours = 0;                                          /* last: map_end waits for it */
  } else { own_file(w); DeleteFileW(w); own3_file(w); DeleteFileW(w); }              /* the note of a start that never put our memory on the display */
  for (int i = MOST - 1; i >= 0; i--) drop(i);
  many = 2; uncovered = 0;
}

/* The plane is in a fixed table, so a unit with the 8-inch display has it too, where nobody would see it. The unit's own navigation draws its
 * map there only if this says 2, or nothing at all: APS_SystemSetting is made and asked as the night setting is in car.c. */
static int other_display(void)
{
  static u32 setting[64];                              /* an APS_SystemSetting has 108 bytes */
  HANDLE as = dll_load("AppSettingLib.dll");
  void *(*make)(void *) = dll_function(as, "??0APS_SystemSetting@@QAA@XZ");
  unsigned char (*kind)(void *) = dll_function(as, "?GetCombinedInstrument@APS_SharedMemoryCarConfigGetter@@QAAEXZ");
  void (*drop)(void *) = dll_function(as, "??1APS_SystemSetting@@UAA@XZ");
  static int silent;                                   /* the unit did not say it in 3 s once: no second wait in this run */
  if (!make || !kind || !drop) return 0;
  make(setting);
  int k = kind(setting) & 0xFF;
  if (!k && silent) { drop(setting); return 0; }
  if (!k) mark(0);                                     /* the app may be closed meanwhile: that is no crash */
  for (int i = 0; !k && i < 300 && !stop; i++) { Sleep(10); k = kind(setting) & 0xFF; }      /* not known yet: the navigation asks for 3 s too, then takes it for 2 */
  drop(setting);
  if (stop) return 0;
  if (!k) silent = 1;
  mark(1);
  LOG("[plane] the unit says its driver display is of kind %d", k);
  return k && k != 2;
}

static int refuse(const char *why, u32 a, u32 b) { LOGE("[plane] %s (%x, %x)", why, a, b); let_go(); return 0; }

static const char *reserve(int i, u32 *x, u32 *y)      /* a buffer of our own. 0: it is there, else why not */
{
  surface s;
  memset(&s, 0, sizeof s);
  *x = (u32)i; *y = 0;
  piece[i] = f.reserve(W, H, &s);
  if (!piece[i]) return "no video memory for a buffer";
  phys[i] = f.back(piece[i]);
  fresh(&window[i]);
  f.view_make(window[i].body); view_built[i] = 1;
  view_open[i] = f.view(window[i].body, phys[i], BYTES, y) == 1;
  if (!whole(&window[i])) return "the memory object is larger than expected";
  *x = phys[i];
  if (!view_open[i] || !writable((u8 *)(size_t)*y)) return "a buffer is not all there";
  mem[i] = (u8 *)(size_t)*y;
  copy[i] = ihu_alloc(BYTES); filled[i] = 0;
  for (int k = 0; k < i; k++) if (!apart(phys[i], phys[k])) return "our memory is not our own";
  return apart(phys[i], cars[0]) && apart(phys[i], cars[1]) ? 0 : "our memory is not our own";
}

static int open_it(void)
{
  u32 a = 0, b = 0;
  wchar_t w[320];
  if (!look_up()) return 0;
  mark(1);
  if (!on_30() && other_display()) { LOGE("[plane] only the 12.3-inch driver display (kind 2) shows a map"); return 0; }
  if (stop || !driver_open()) return 0;
  if (!cars_own(&cars[0], &cars[1], 0)) return refuse("that is not the driver display's plane as we know it", cars[0], cars[1]);
  if (!find_registers(0, 0, cars[0], cars[1])) return refuse("the car's buffers are not found among the display's registers", cars[0], cars[1]);
  if (on_30() && read_register(FIRST, &a) && a == cars[1]) { cars[1] = cars[0]; cars[0] = a; }      /* asked by name, they come in any order */
  /* the one check that the numbers of the registers are right: they hold what the car's library says. Anything else: hands off */
  if (!read_register(FIRST, &a) || !read_register(SECOND, &b) || a != cars[0] || b != cars[1]) return refuse("the display reads other addresses than the car's", a, b);
  LOG("[plane] the car's buffers are %x and %x", a, b);
  for (int i = 0; i < 2; i++) { const char *why = reserve(i, &a, &b); if (why) return refuse(why, a, b); }
  many = 2;
  if (on_30() && way == WAY_SMOOTH) {                           /* the third is only for a smoother map: without it, the map goes on with two */
    LOG("[plane] a third buffer is asked for"); log_flush();
    const char *why = reserve(2, &a, &b);
    if (!whole(&window[2]) && view_built[2]) return refuse(why, a, b);
    if (!why) {                                        /* its note first: before that, the display never reads it */
      u32 all[3] = { phys[0], phys[1], phys[2] };
      own3_file(w);
      if (!keep(w, all, sizeof all)) { why = "no note of it can be kept on the disk"; DeleteFileW(w); }
    }
    if (why) { LOGE("[plane] no third buffer: %s (%x, %x). On with two", why, a, b); drop(2); } else many = 3;
  }
  LOG("[plane] ours are %x and %x, %x", phys[0], phys[1], phys[2]);
  own_file(w);
  u32 both[4] = { phys[0], phys[1], cars[0], cars[1] };
  if (!keep(w, both, on_30() ? 16 : 8)) { DeleteFileW(w); return refuse("no note of it can be kept on the disk", 0, 0); }
  frames = taken = slowest = taken_row = paints = 0; next = 0; pending = -1; failed = 0; tell = 0; shown_last = -1; last_at = GetTickCount() - REST; for (int i = 0; i < MOST; i++) left_at[i] = last_at;
  pace_reset(); share = share_sum = share_n = moves = 0; lively = 0; steady = 1; dear = 0; exact_n = 0; memset(&cost, 0, sizeof cost);
  for (int i = 0; i < 2; i++) desk[i].put = desk[i].left = desk[i].near = 0;
  if (on_30()) bands_open();
  return 1;
}

/* ---- the picture ----
 * The display's memory is slow to write, and most of a map is one colour: only the groups of 16 points that are not in this buffer yet are
 * written. A few rows are written in any case, others each time, so that nothing wrong could stay. */
enum { GROUPS = W / 16, ANYWAY = 32 };
/* On an IHU 3.0 the car's frame lies over rows 0 to 43 and from 411 on (session.c, from photographs). With a smoother map the outer ones of these, well away
 * from the edge, are only painted every eighth time, in turns: a fifth of the work for something nobody sees. Not with a larger opening chosen in the app, and
 * only while the map moves much: its three buffers then hold rows of different age there, and an owner saw something like stitches flicker while the car
 * stood. A calm map leaves time enough for all rows, so each buffer gets them the next time it is painted */
enum { FRAME_TOP = 32, FRAME_BELOW = 416, NOW_AND_THEN = 8, LIVELY = 16 * 8, CALM = 10 * 8, PAUSED = 250,
       STILL = 6 * 8, MOST_SMALL = 50, NO_MORE = 300 };
/* A map that stands trembles by a step or two, which row_moved and row_put leave as it is. Then each buffer holds other small errors, and the display, which
 * shows them in turns, flickers: an owner saw stitches while the car stood. So with less than STILL percent of real change all is written that is not the very
 * same, and the buffers are equal. If that is half of the picture or more, it would cost too much: not for the next NO_MORE pictures */
u32 worked_ms(void)                             /* how long this thread has had a processor, other than how long it took; 0: the unit does not say */
{
  static int (*times)(HANDLE, u64 *, u64 *, u64 *, u64 *), asked;
  u64 made, ended, kernel = 0, user = 0;
  if (!asked) { asked = 1; times = dll_function(dll_load("coredll.dll"), "GetThreadTimes"); }
  if (!times || !times((HANDLE)0x41 /* GetCurrentThread() */, &made, &ended, &kernel, &user)) return 0;
  return ((u32)((kernel + user) >> 4)) / 625;          /* from 100 ns, without a division of 64 bits; only differences are used */
}
static struct {                                        /* one picture on its way into a buffer: made by paint, only read by those who paint its rows */
  const cluster_picture *p;
  u8 *to; u32 *was, *copy;                             /* the buffer; what is in it, 0: not known; where that is kept, 0: nowhere */
  int turn, sized, still, timed, exact, fine, framed, left, top, ph, ox, oy, dw, dh, n, odd;
  u32 frame;
} job;
static u32 meanwhile(void);
static u16 from_x[W];                                  /* which of its points each point of the plane shows */
static void paint_rows(int who, int first, int end)
{
  const cluster_picture *p = job.p;
  u32 *line = desk[who].line, *wide = desk[who].wide, put = 0, near = 0;
  for (int r = first; r < end; r++) {
    if (!who && pending >= 0) meanwhile();
    u8 *to = job.to + r * W * 4;
    u32 *was = job.was ? job.was + r * W : 0;
    int anyway = (r + job.frame / 2) % ANYWAY == 0, hidden = job.framed && (r < FRAME_TOP || r >= FRAME_BELOW);
    if (hidden && (r + job.frame) % NOW_AND_THEN) { desk[who].left++; continue; }
    if (job.still && !hidden && !anyway && strip_solid(r) && (job.timed || !strip_timed(r))) { desk[who].left++; continue; }      /* the song: there already, so its rows need not be converted, painted over and compared each time */
    if (!job.sized) {
      int c = (job.top + r) / 2 * p->uv_row + job.left / 2;
      row_to_bgra(line, p->y + (job.top + r) * p->y_row + job.left, p->u + c, p->v + c, W);
    } else if (r < job.oy || r >= job.oy + job.dh) for (int i = 0; i < W; i++) line[i] = 0xFF000000u;
    else {
      int row = job.top + (r - job.oy) * job.ph / job.dh, c = row / 2 * p->uv_row + job.left / 2;
      row_to_bgra(wide, p->y + row * p->y_row + job.left, p->u + c, p->v + c, job.n);
      for (int i = 0; i < job.ox; i++) line[i] = line[W - 1 - i] = 0xFF000000u;
      for (int i = 0; i < job.dw; i++) line[job.ox + i] = wide[from_x[i] + job.odd < job.n ? from_x[i] + job.odd : job.n - 1];
    }
    if (job.turn) strip_row(r, line, 0, W);
    u32 any = 0;
    if ((job.fine || job.exact) && was && !anyway) { put += row_put(to, was, line, W, &near, job.exact); continue; }      /* `was` is where it is kept, too */
    u64 other = !was || anyway ? ~0ull : on_30() ? row_moved(was, line, W, &any) : row_differs(was, line, W);
    near += any * 4;
    for (int g = 0; g < GROUPS; g++) {
      int from = g;
      while (g < GROUPS && other >> g & 1) g++;
      if (g == from) continue;
      copy_fast(to + from * 64, line + from * 16, (size_t)(g - from) * 64);
      if (job.copy) copy_fast(job.copy + r * W + from * 16, line + from * 16, (size_t)(g - from) * 64);
      put += (u32)(g - from) * 4;
      if (any) near -= (u32)(g - from) * 4;
    }
  }
  __asm__ volatile("dsb" : : : "memory");              /* what this processor still holds back goes out before the display is turned to it */
  desk[who].put += put; desk[who].near += near;
}
static void paint(int k, const cluster_picture *p, int turn)       /* the W x H in the middle, point for point, or a picture of another size fitted in; turn: our card over it */
{
  static int fit_w, fit_h, fit_fill, fit_dw, fit_dh;
  int left = ((p->w - W) / 2) & ~1, top = ((p->h - H) / 2) & ~1;
  int pw, ph, sized = session_map_size(&pw, &ph), ox = 0, oy = 0, n = W, odd = 0;
  if (sized) {                                         /* the middle of what came, fitted into the plane in its own shape, black beside it. The nearest point is taken */
    if (pw > p->w) pw = p->w;
    if (ph > p->h) ph = p->h;
    if (pw > 1920) pw = 1920;
    left = (p->w - pw) / 2; top = (p->h - ph) / 2;     /* to the point, odd too: where the phone puts it */
    odd = left & 1; left -= odd;                       /* a row is converted from an even point on, two of them share their colour */
    if (pw != fit_w || ph != fit_h || fit_fill != g_set.live_fill) {
      fit_w = pw; fit_h = ph; fit_fill = g_set.live_fill; live_fit(pw, ph, fit_fill, &fit_dw, &fit_dh);
      for (int i = 0; i < fit_dw; i++) from_x[i] = (u16)(i * pw / fit_dw);
    }
    ox = (W - fit_dw) / 2; oy = (H - fit_dh) / 2;
    n = (pw + odd + 15) & ~15;                         /* rows are converted sixteen points at a time */
    if (left + n > p->w) n = (p->w - left) & ~15;
    if (n < 16) n = 16;                                /* plane_draw takes nothing narrower than 64 */
  }
  static int framed_in[MOST];                          /* and whether its hidden rows were left out: then what stands in them may be older */
  static int alone_in[MOST];                           /* and whether the song alone was in it. Its ground is of one colour from edge to edge, and of the hidden rows a bit is seen: an owner saw a line of the last song's below. So none is left out then, nor in the first of the map after it */
  static u32 look_in[MOST];                               /* how our own rows look in each buffer; 0: not known */
  static u32 time_in[MOST];
  u32 look = turn ? strip_look() : 0, time = strip_time_look();
  int alone = turn && strip_solid(0);
  job.copy = copy[k]; job.p = p; job.to = mem[k]; job.was = filled[k] ? copy[k] : 0; job.turn = turn; job.sized = sized; job.frame = paints;
  job.exact = way != WAY_PLAIN && on_30() && job.was && ((steady && !dear) || (alone && look_in[k] != look));      /* another ground of the song alone too: its rows are left alone from then on, so they have to be the same in all buffers */
  job.fine = way && (quicker ? quicker == 1 : !(paints >> 3 & 1));      /* in turns until it is known which is quicker */
  job.framed = lively && way == WAY_SMOOTH && many == 3 && on_30() && !sized && job.was && !alone && !alone_in[k] && g_set.live_area <= 0 && (g_set.live_edge_top < 0 || g_set.live_edge_top >= FRAME_TOP) && (g_set.live_edge_y < 0 || g_set.live_edge_y >= H - FRAME_BELOW);
  job.still = look && job.was && look_in[k] == look && framed_in[k] == job.framed; job.timed = time_in[k] == time;      /* timed: how far the song is stands there already as well */
  job.left = left; job.top = top; job.ph = ph; job.ox = ox; job.oy = oy; job.dw = fit_dw; job.dh = fit_dh; job.n = n; job.odd = odd;
  if (on_30()) cost.helped += bands_paint(paint_rows, H); else paint_rows(0, 0, H);
  paints++;
  filled[k] = copy[k] != 0; look_in[k] = look; time_in[k] = time; framed_in[k] = job.framed; alone_in[k] = alone;
}

static int give_up(const char *why, u32 a, u32 b)
{
  LOGE("[plane] after %u frames: %s (%x, %x). No live map in memory of its own any more", frames, why, a, b);
  failed = 0;
  let_go(); mark(0); state = -1;
  return 0;
}

/* Four points at a time write less, but the display's memory may take small pieces more slowly: that is not known, so both are timed on the same
 * moving map, and the quicker one stays. A pause in between (another program's turn) counts as 60 ms at most */
static void time_it(u32 ms, u32 wrote, u32 small)
{
  int k = job.fine ? 0 : 1;
  u32 s = wrote / (GROUPS * 4 * H / 100);
  share_sum += s; share_n++;
  if (job.was) moves = moves - moves / 8 + s;          /* the first into a buffer is written whole */
  if (moves >= LIVELY) lively = 1; else if (moves < CALM) lively = 0;
  if (moves >= CALM) steady = 0; else if (moves < STILL) steady = 1;
  if (job.exact) { exact_n++; if (small / (GROUPS * 4 * H / 100) >= MOST_SMALL) dear = NO_MORE; }
  else if (dear) dear--;
  if (job.exact) return;                               /* its time says nothing about a map that moves */
  if (!job.fine) share = (share * 7 + s * 8) / 8;      /* of eight pictures, in eighths. Only of these: fours write less of the same map */
  if (!way || quicker || !job.was || share < 80) return;      /* a tenth: a map that moves */
  timed[k].n++; timed[k].ms += ms < 60 ? ms : 60;
  if (timed[0].n < 200 || timed[1].n < 200) return;
  u32 four = timed[0].ms * 10 / timed[0].n, sixteen = timed[1].ms * 10 / timed[1].n;
  quicker = sixteen * 21 < four * 20 ? 2 : 1;
  LOG("[plane] four points at a time: %u.%u ms a picture, sixteen: %u.%u. On with %s", four / 10, four % 10, sixteen / 10, sixteen % 10, quicker == 1 ? "four" : "sixteen");
}
u32 plane_wrote(void) { u32 r = share_n ? share_sum / share_n : 0; share_sum = share_n = 0; return r; }
void plane_way(int to) { way = to; }

static void refresh_start(void);
static int fail(const char *why, u32 a, u32 b) { failed = why; failed_a = a; failed_b = b; return 0; }
static int show(int k, u32 t, u32 held)                /* a painted buffer goes on the display. t: when its making began; held: how long of this it only waited. 0: it does not work, and why is in `failed`: the caller gives up when nobody paints */
{
  u32 a = 0, b = 0, order = 0;
  /* only now, so that next to nothing can happen between this look and the change */
  if (!read_register(FIRST, &a) || !read_register(SECOND, &b) || !read_register(ORDER, &order)) return fail("the display's driver does not answer", GetLastError(), 0);
  if (ours && !(is_ours(a) && is_ours(b))) {           /* the unit has set up its display anew, or another program does what we do */
    u32 now[2] = { 0, 0 };
    if (!cars_own(&now[0], &now[1], 0) || a != now[0] || b != now[1]) return fail("another program has the driver display", a, b);
    if ((int)(t - taken_at) >= TAKEN_SPAN) taken_row = 0;     /* now and then on a long drive is not "again and again" */
    taken_at = t; taken++;
    if (++taken_row > TAKEN_MOST) return fail("the car takes the driver display back again and again", a, b);
    changing = 1;
    __sync_synchronize();
    cars[0] = a; cars[1] = b;
    __sync_synchronize();
    changing = 0;
    beat_forget();
    LOG("[plane] the car has set its own addresses again, %x and %x: ours once more", a, b);
  }
  if (!ours && (a != cars[0] || b != cars[1])) return fail("the display reads other addresses than the car's", a, b);
  changing = 1;
  __sync_synchronize();                                /* plane_stop writes and reads the two the other way round */
  if (stop) { changing = 0; return fail("the program ends, or something in it has crashed", 0, 0); }
  ours = 1;                                            /* before the call: a crash inside it is put right as well */
  int put = write_both(phys[k], phys[k]);
  __sync_synchronize();
  changing = 0;
  if (!put) return fail("the display does not take our address", phys[k], 0);
  last_at = GetTickCount();
  pace_shown(last_at);
  if (shown_last >= 0) left_at[shown_last] = last_at;
  shown_last = k;
  if (!no_order && (order & PLACE) != OURS) {                       /* the navigation hides the plane when it has nothing to draw. Only now: our picture is on it */
    if ((order & PLACE) && !on_30()) return fail("another plane has the map's place", order, 0);
    uncovered = 1;
    if (!cars_own(&a, &b, 1)) return fail("the plane cannot be shown", a, b);
    if (on_30() && read_register(ORDER, &a) && (a & PLACE) != OURS) { no_order = 1; uncovered = 0; LOG("[plane] the order of the planes reads %x, then %x: it is not looked at", order, a); }
  }
  t = last_at - t - held;
  if (t > slowest) slowest = t;
  if (!frames++) LOG("[plane] the first frame is given, after %u ms", t);
  if (frames == 30) mark(0);
  if (frames == 60 && way == WAY_SMOOTH && on_30()) refresh_start();
  if (frames % 900 == 30) tell = 1;
  if (way == WAY_SMOOTH) cluster_shown();
  return 1;
}
static void tell_log(void)
{
  if (!tell || !cost.n) return;
  tell = 0;
  u32 all = cost.n * (GROUPS * 4 * H / 100);
  LOG("[plane] %u frames, taken back %u times, the slowest took %u ms; %u of 100 points written, %u ms waited for each; %u of 100 rows left as they were", frames, taken, slowest, (desk[0].put + desk[1].put) / all, cost.waited / cost.n, (desk[0].left + desk[1].left) / (cost.n * H / 100));
  LOG("[plane] painting took %u ms for each, %u of them at work; %u of 100 rows by the second painter; %u of 100 points were others by so little that they were left, but in %u pictures of a map that stood", cost.ms / cost.n, cost.cpu / cost.n, cost.helped * 100 / (cost.n * (H / 16)), (desk[0].near + desk[1].near) / all, exact_n); exact_n = 0;
  if (way) LOG("[plane] smoother map, %d buffers: held back %u ms for each to keep the steps even; written %s points at a time", many, cost.held / cost.n, !quicker ? "four and sixteen" : quicker == 1 ? "four" : "sixteen");
  if (ahead.n) LOG("[plane] ahead: %u of %u were pending while the next was painted; shown %u.%u ms late on average, %u at most", ahead.n, cost.n, ahead.late / ahead.n, ahead.late * 10 / ahead.n % 10, ahead.most);
  memset(&cost, 0, sizeof cost); memset(&ahead, 0, sizeof ahead);
  for (int i = 0; i < 2; i++) desk[i].put = desk[i].left = desk[i].near = 0;
}
/* The painter, between two rows and while it waits for anything: is the pending one due, then it is shown. How many ms are left until the next look. After a
 * failure nothing more is shown; whoever called this paints or waits to its end, and then gives up */
static u32 meanwhile(void)
{
  if (pending < 0 || failed) return 100;
  int left = (int)(pending_at - GetTickCount());
  if (left > 0) return left < 100 ? (u32)left : 100;
  int k = pending;
  pending = -1;
  ahead.n++; ahead.late += (u32)-left; if ((u32)-left > ahead.most) ahead.most = (u32)-left;
  show(k, pending_at, 0);
  return 100;
}
static void wait_until(u32 at)                         /* and shows what is pending on the way */
{
  for (int left; (left = (int)(at - GetTickCount())) > 0; ) { u32 next_look = meanwhile(); if ((left = (int)(at - GetTickCount())) > 0) Sleep((u32)left < next_look ? (u32)left : next_look); }
  meanwhile();
}
int plane_due(void) { if (pending < 0) return -1; int left = (int)(pending_at - GetTickCount()); return left > 0 ? left : 0; }
int plane_flush(void)                                  /* the pending one, at its time. 0: it did not work, as plane_draw */
{
  if (pending >= 0) wait_until(pending_at);
  if (failed) return give_up(failed, failed_a, failed_b);
  if (state == 1) tell_log();
  return 1;
}
int plane_draw(const cluster_picture *p, int turn)     /* 0: it does not work, now and until plane_forget */
{
  u32 t = GetTickCount();
  if (hold || state < 0) return 0;
  if (stop) return ours ? give_up("the program ends, or something in it has crashed", 0, 0) : 0;
  if (!p || !p->y || !p->u || !p->v || p->w < 64 || p->h < 64 || p->y_row < p->w || p->uv_row < p->w / 2) return 0;      /* nothing that can be drawn, whatever size is asked for */
  { int pw, ph; if (!session_map_size(&pw, &ph) && (p->w < W || p->h < H)) return 0; }
  if (!state) {
    state = open_it() ? 1 : -1;
    if (state < 0) { mark(0); if (on_30() && looked_ok) keep_library(); LOGE("[plane] no live map in memory of its own, so as before"); return 0; }
    t = GetTickCount();
    beat_forget();                                     /* what was known of the display's refreshes */
    bands_meanwhile(on_30() ? meanwhile : 0);
  }
  if (pending >= 0 && (next == pending || next == shown_last || many < 3) && !plane_flush()) return 0;      /* cannot be; but what is shown or about to be is never painted */
  if (t - last_at > PAUSED && (int)(t - last_at) > 0) moves = 0, lively = 0, steady = 1;
  u32 off = many > 2 ? left_at[next] : last_at;        /* with three it is long since this one was shown, but for one that was pending */
  if (frames && t - off < REST) { cost.waited += REST - (t - off); wait_until(off + REST); }      /* the other buffer may be on the display still */
  if (failed) return give_up(failed, failed_a, failed_b);
  u32 begun = GetTickCount(), worked = worked_ms(), held = 0, wrote = desk[0].put + desk[1].put, small = desk[0].near + desk[1].near;
  paint(next, p, turn);
  if (failed) return give_up(failed, failed_a, failed_b);
  begun = GetTickCount() - begun; time_it(begun, desk[0].put + desk[1].put - wrote, desk[0].near + desk[1].near - small);
  cost.ms += begun; worked = worked_ms() - worked; if (worked < 10000) cost.cpu += worked; cost.n++;
  int k = next;
  if (++next >= many) next = 0;
  if (pending >= 0) {                                  /* the clock judges one after the other */
    pace_painted(GetTickCount());
    if (!plane_flush()) return 0;
    t = GetTickCount();                                /* what this one took is not known: it is not the slowest */
  }
  if (way == WAY_SMOOTH && (held = pace_wait(GetTickCount()))) {
    cost.held += held;
    if (many == 3 && on_30()) { pending = k; pending_at = GetTickCount() + held; tell_log(); return 1; }
    Sleep(held);
  }
  if (!show(k, t, held)) return give_up(failed, failed_a, failed_b);
  tell_log();
  return 1;
}

void plane_close(void)                                 /* the driver display is the navigation's again, with what it has drawn meanwhile */
{
  if (state < 0 && ours) let_go();                     /* it was refused before */
  if (state <= 0) return;
  let_go();
  mark(0);
  state = ours ? -1 : 0;
  LOG("[plane] closed after %u frames, taken back %u times", frames, taken);
}
void plane_forget(void) { if (state < 0 && !ours) state = 0; }  /* a new session may try again */

/* When does the driver display take a new picture? The driver says which of its two buffers each plane shows, one bit a plane, and it is asked just as
 * GraphicsLib's GetDisplayFrameNo asks it. The navigation goes on flipping its own two under our map, and in a car its bit changed on the display's refreshes.
 * So a thread looks closely for a fifth of a second now and then, and beat.c makes a grid of the changes, to which ring.c holds the pictures. The thread gives
 * way to the map's, which never wait for it or for an answer of the driver. The raw times are written down as well, in the counter's own, to be read on a PC: a
 * change came within `+` counts after the time before it.
 *
 * ring.c's clock is GetTickCount, in ms; the counter is finer. Each look reads both: the tick is a whole number that is never ahead of the true time, nor
 * behind it by a millisecond. A hundred looks leave a small room for what lies between the two clocks, anew each time, for the counter was seen to jump. Its
 * lower end is taken: a thread that slept is woken by a tick, so some look comes right after one. The room is in the log, "clocks within": the error is less. */
static int (*tick)(u64 *);                              /* QueryPerformanceCounter: looked up, so that a unit without it still runs the app */
static int which(u32 *shows, u32 *from, u32 *to)
{
  u32 nothing[4] = { 0, 0, 0, 0 }, says[3] = { 0, 0, 0 };
  u64 a = 0, b = 0;
  DWORD got = 0;
  tick(&a);
  int ok = DeviceIoControl(driver, WHICH, nothing, sizeof nothing, says, sizeof says, &got, 0) != 0;
  tick(&b);
  *shows = says[0]; *from = (u32)a; *to = (u32)b;
  return ok;
}
static int still_ours(void) { return *(volatile int *)&state == 1 && *(volatile int *)&ours; }
static DWORD refresh_thread(void *unused)
{
  enum { LINES = 60, SLOW_MOST = 8, QUICK = 120, SPAN = 200, MOST_SEEN = 16, MAP = 2, WILD = 200 };      /* MAP: plane 2's bit */
  wchar_t w[320];
  DWORD n = 0;
  u64 all = 0;
  u32 rate, scale = 0;                                 /* scale: us of a count, in 2^-28 */
  HANDLE core = dll_load("coredll.dll");
  int (*speed)(u64 *) = core ? dll_function(core, "QueryPerformanceFrequency") : 0;
  u32 is, was, from, to, before, looks = 0, bursts = 0, changes = 0, room = 0, told = GetTickCount(), worked = worked_ms();
  const char *why = 0;
  int known = 0, lines = 0, quick = 0, kept = 0, slow = 0;
  u32 known_at = 0, had = 0, begun = told;
  (void)unused;
  wsprintfW(w, L"%srefresh.try", g_data);
  u8 *t = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0, tries = t && n ? t[0] : 0;
  if (t) ihu_free(t);
  if (tries >= 2) { LOG("[refresh] not looked at: the program has ended over it twice"); return 0; }
  tries++;
  if (!keep(w, &tries, 1)) return 0;
  tick = core ? dll_function(core, "QueryPerformanceCounter") : 0;
  if (!speed || !tick || !speed(&all) || all >> 32 || (rate = (u32)all) < 100000) { DeleteFileW(w); LOG("[refresh] this unit has no fine clock"); return 0; }
  { u64 rest = 1000000 % rate; scale = 1000000 / rate; for (int i = 0; i < 28; i++) { rest *= 2; scale = scale << 1 | (rest >= rate); if (rest >= rate) rest -= rate; } }
  if (!which(&was, &before, &to)) { DeleteFileW(w); LOG("[refresh] the driver does not say which buffer is shown, error %u", GetLastError()); return 0; }
  LOG("[refresh] the counter goes %u a second; the planes show %x, answered in %u", rate, was, to - before);
  u32 dice = to;
  wchar_t mine[320];
  wsprintfW(mine, L"%srefresh.known", g_data);         /* the period, found in an earlier run: then a second or two of the navigation's flips are enough */
  t = ihu_file_exists(mine) ? ihu_read_file(mine, &n) : 0;
  if (t && n == 8 && ((u32 *)t)[1] == ~((u32 *)t)[0]) { had = ((u32 *)t)[0]; beat_know(had); LOG("[refresh] an earlier run found %u ns", (u32)((u64)had * 1000 >> 16)); }
  if (t) ihu_free(t);
#define US(count) ((u32)((u64)(count) * scale >> 28))
  for (int burst = 0;; burst++) {
    wchar_t line[480];
    int at = 0, seen = 0, asked = 0, least = 0, most = 0;      /* the counter's start lies between these two, in us after `start` */
    u32 start = GetTickCount(), base = 0, longest = 0, quickest = 0xFFFFFFFFu, change[MOST_SEEN][2];
    line[0] = 0;
    while (GetTickCount() - start < SPAN && !stop && still_ours()) {      /* closely, to see when */
      u32 ms = GetTickCount();
      if (!which(&is, &from, &to)) { why = "the driver does not answer"; goto out; }
      if (!asked) { base = from; was = is; }           /* what changed in the pause has no time */
      int low = (int)((ms - start) * 1000 - US(from - base)), high = (int)((GetTickCount() - start + 1) * 1000 - US(to - base));      /* the first tick was read before `from`, the second after `to` */
      if (!asked || low > least) least = low;
      if (!asked || high < most) most = high;
      asked++;
      if (to - from > longest) longest = to - from;
      if (to - from < quickest) quickest = to - from;
      if ((is ^ was) & MAP && seen < MOST_SEEN) { change[seen][0] = before - base; change[seen++][1] = to - base; at += wsprintfW(line + at, L" 2:%u+%u", before - base, to - before); }
      looks++; was = is; before = from;
      Sleep(1);
    }
    if (seen && lines++ < LINES) LOGD("[refresh] %u at %u: %d looks, %u to %u each; changed%S", start, base, asked, quickest, longest, seen ? line : L" nothing");
    if (!burst) DeleteFileW(w);
    /* Slow each time, not once: in a car this thread now and then got no processor for a whole look, and its two answers took a tenth of a second */
    slow = asked > 1 && quickest > rate / 500 ? slow + 1 : asked > 1 ? 0 : slow;
    if (slow >= SLOW_MOST) { why = "each answer takes more than two milliseconds"; goto out; }
    if (asked > 1 && most - least > -WILD) {           /* else the counter has jumped meanwhile */
      u32 zero = start * 1000 + (u32)least;
      if (most - least > (int)room) room = (u32)(most - least);
      for (int i = 0; i < seen; i++) beat_change(zero + US(change[i][0]), zero + US(change[i][1]));
    }
    bursts++; changes += (u32)seen;
    why = beat_judge(GetTickCount() * 1000);
    if (known != !why) { known = !why; LOG("[refresh] the display's refreshes are %s%s", known ? "known: each picture is held for whole ones" : "not known any more: ", known ? "" : why); if (known) { known_at = GetTickCount(); LOG("[refresh] found %u ms after the first look, with %u quick ones that saw a change", known_at - begun, quick); } quick = 0; }
    u32 crystal = beat_known();
    if (crystal && !kept) {
      u32 off = crystal > had ? crystal - had : had - crystal, note[2] = { crystal, ~crystal };
      kept = 1; if (off > 65536 / 2) keep(mine, note, sizeof note);      /* half a microsecond: it is found anew to about that */
    }
    /* The pauses differ: looks equally far apart fit more than one period. Short ones until it is known, a second while nothing changes, for the
     * navigation flips only when its own map moves; if so many did not help, long ones. Once known few are enough: a hundredth of a processor at most */
    dice = dice * 1103515245 + 12345 + from;
    u32 r = dice >> 16, pause = 4000 + r % 3000;
    if (why) { quick += seen > 0; pause = quick >= QUICK ? 2800 + r % 2000 : seen ? 300 + r % 300 : 900 + r % 300; }
    else if (GetTickCount() - known_at < 40000) pause = 1500 + r % 1000;
    while (GetTickCount() - start < pause || !still_ours()) { if (stop) return 0; Sleep(pause < 1000 && still_ours() ? 10 : 50); }
    if (GetTickCount() - told >= 30000) {
      u32 g[10], period, rests, far, work = worked_ms() - worked;
      ring_grid(g); beat_says(&period, &rests, &far);
      period = (u32)((u64)period * 1000 >> 16);        /* ns */
      LOG("[refresh] %u ms: %s; %u.%04u ms each, from %u changes, %u.%u ms beside it on average; %u of 100 pictures held; seen for 0 to 3 and more refreshes: %u %u %u %u %u; steps not as long as the phone's: %u of %u, unheld they would be %u; %u looks in %u bursts, %u changes, %u ms at work; clocks within %u us", GetTickCount() - told,
          why ? why : "known", period / 1000000, period / 100 % 10000, rests, far / 1000, far / 100 % 10, g[0] ? g[1] * 100 / g[0] : 0, g[2], g[3], g[4], g[5], g[6], g[8], g[7], g[9], looks, bursts, changes, work, room);
      looks = bursts = changes = room = 0; told = GetTickCount(); worked += work;
    }
  }
#undef US
out:
  beat_forget();
  DeleteFileW(w);
  LOG("[refresh] no more looks in this run: %s", why);
  return 0;
}
static void refresh_start(void)
{
  static int done;
  if (done || stop) return;
  done = 1;
  thread_start("a look at the refresh", refresh_thread, 0, 0, 253);
}

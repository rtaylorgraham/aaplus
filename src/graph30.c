/* graph30.c - the phone's picture on an IHU 3.0, made and shown by the unit's own parts.
 *
 *   pictures with start codes -> queue -> [graph thread] -> DecoderFilterH264 -> a gate of ours -> DTDVideoRenderer -> the video plane
 * Both filters are the unit's (DirectShow), joined as the unit's own players join them. The renderer draws on the video plane, so no
 * picture comes back to the program: the window is left see-through where it lies (qml/main.qml), and fingers are counted on its rows.
 *
 * What is known, and from where. Seen in a car, an IHU 3.0, in December 2026, with this chain inside a copy of the car's own
 * AndroidAuto.exe: 1280x720 at 30, the middle 640 columns shown as 748x840, sharp, for more than ten minutes without a lost picture;
 * the reversing camera came and went by itself. NOT seen in a car: this chain in a program of its own, as here. What that other
 * program had done before the chain began, and what is done about it here:
 *   COM              started on the graph thread, and ended there
 *   the filters      made by their class, or straight from the unit's files if they are not registered
 *   a window         none: the renderer is given no window, and the thread needs no messages (it had none there either)
 *   NDeviceLib       started once here, as the unit's FIM.exe starts it
 *   the decoder      the car's app asks the car for it ("resource 1, client 24") before it plays. Not asked here: that goes through
 *                    the car's HMI. Instead nothing is opened while the display's mode says that a picture of the car's is up, and a
 *                    decoder that does not answer as it should is let go in order (video.c tries once more, then says so)
 *   being in front   the car's HMI told that program when to show. Here the window's own place decides (shell.cpp), what the HMI tells the
 *                    car's own Android Auto is read along (graph30_car_says), and the display's mode is watched: when anything else
 *                    takes it, the camera for one, the picture steps aside
 *   priority         none of its own there, none here
 * Never used: video plane 4, the display's registers, the car's HMI.
 *
 * The decoder's picture is not the bytes but an address of them, rows of 2048: the gate adds `from` to it and tells the renderer a
 * picture `wide` wide, which cuts the phone's margins off. The renderer draws from the top left of its window, as wide as told and
 * width x rows / columns x (ay / ax) high, cut down to a multiple of 4 (read out of the unit's DTDVideoRenderer.dll). */
#include "unit.h"
#include "graph30.h"

typedef int hr;
enum { PLANE_MODE = 12, FILM_MODE = 6 };               /* the display's mode with a picture on the video plane; with the unit's own film player */
enum { CLOSE_MS = 1500, STUCK_MS = 3000, SLOW_MS = 10000 };     /* the longest wait for the end; in a filter longer than this is a hang; the same while joining */
enum { Q_MOST = 120, Q_BYTES = 4 << 20, CFG = 256 };
enum { E_PTR = (int)0x80004003, E_NOTIMP = (int)0x80004001, E_NOIF = (int)0x80004002, E_NOTCONN = (int)0x80040209, E_NOTIME = (int)0x80040249,
       E_NOALLOC = (int)0x8004020A, E_MEMORY = (int)0x8007000E };
#define FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define ADD(v, n) __atomic_add_fetch(&(v), (n), __ATOMIC_SEQ_CST)

/* The unit's code calls ARM code: a small ARM step in front of each function it gets. (On a PC, in the tests, the function itself.) */
#if defined(__arm__) || defined(_M_ARM)
#define DOOR(n) __asm__(".text\n.p2align 2\ndoor_" #n ":\n.word 0xE59FC004, 0xE38CC001, 0xE12FFF1C, " #n "\n"); extern void door_##n(void);
#define D(n) ((void *)((u32)door_##n & ~1u))
#else
#define DOOR(n)
#define D(n) ((void *)n)
#endif
#define OURS __attribute__((used)) static

static struct { int w, h, from, wide, dw, dh, ax, ay; } P;     /* the stream; the columns shown; the picture on the screen and the shape told for it */
static struct {
  unsigned kept, odd, overflow, key, pieces;           /* pictures: into the queue, unreadable, times the queue was full, whole ones, later parts of one */
  unsigned fed, decoded, drawn, fails;                 /* into the decoder, out of it, taken by the renderer, refused in a row */
  unsigned sw, sh, offered[4], bytes;                  /* the size in the stream itself; what the decoder offers; what one of its pictures holds */
} I;

/* ---- state ---- */
static volatile int state, gate, quit, on, lit, mode, started;     /* gate: decoded pictures may go on. lit: the plane is up, and only then do the filters start */
static volatile u32 busy;                              /* when the graph thread went into a filter; 0: it is not in one */
static volatile int need_key = 1, ended;
static volatile int want_x, want_y, want_w, want_h, rows;
static volatile int nowhere;                           /* the picture has no place: the app is a tile, or shows its own pages */
static int up_x, up_y, up_w, up_h, aside, waits = -2;  /* aside: something else took the display; the picture waits for the mode it knew */
/* Something covers the screen, the car has said: see graph30_car_says. covered: the number of that word; home: the display's mode before it, if
 * the picture was up; went: the display has changed since */
enum { CAR_LEAST = 1000, CAR_MOST = 2000, CAR_BACK = 500 };
static volatile int covered, words, uncovered, home, went, cover_word, cover_up;
static volatile u32 cover_at;
static u32 back_at;
static int vain[2];                                    /* how often in a row a word of 0, of 1, was not followed by anything on the display */
static volatile unsigned joins;
unsigned graph30_joins(void) { return joins; }
static volatile int inside;                            /* the decoder is giving us a picture */
static volatile int away;                              /* the filters are let go for as long as the car has the screen, see part */
static int cures;                                      /* so often because they refused, without a picture since */
static u32 cured_at;
static u32 shows, asks, up_at, up_fed, key_since, key_asked, key_asks;
static HANDLE thread, gone, qev, qm, pm, cm;
static char why[120];

static void fail(const char *t, hr r)
{
  if (state == G30_FAILED) return;
  if (r) fmt(why, sizeof why, "%s (%x)", t, (unsigned)r); else fmt(why, sizeof why, "%s", t);
  LOGE("[graph] %s", why);
  FENCE(); state = G30_FAILED; gate = 0;
}
static void enter(void) { u32 t = GetTickCount(); busy = t ? t : 1; }
static void leave(void) { busy = 0; }
int graph30_state(void)
{
  int s = state;
  u32 b = busy;
  if (b && s != G30_NONE && GetTickCount() - b > (u32)(s == G30_OPENING || !started ? SLOW_MS : STUCK_MS) && busy == b) return G30_HUNG;
  return s;
}
const char *graph30_error(void) { return graph30_state() == G30_HUNG ? "one of the unit's filters does not answer" : why; }
unsigned graph30_shown(void) { return I.drawn; }
int graph30_idle(void) { return !gate && !busy && (started || away); }     /* away: there are none that could do harm */
int graph30_rows(void) { return rows; }
static int ready(void)
{
  if (!qm) qm = CreateMutexW(0, 0, 0);
  if (!pm) pm = CreateMutexW(0, 0, 0);
  if (!cm) cm = CreateMutexW(0, 0, 0);
  if (!qev) qev = CreateEventW(0, 0, 0, 0);
  if (!gone) gone = CreateEventW(0, 1, 0, 0);
  return qm && pm && cm && qev && gone;
}
static int take(HANDLE m, u32 ms) { u32 r = WaitForSingleObject(m, ms); return r == 0 || r == 0x80; }

/* ---- the display: the only place that reads or sets its mode. An object is made and ended for each use, as FIM.exe does ----
 * Up: Show, RequestDisp(3), then the mode. Down: the mode back to what it was, RequestDisp(0), Hide(1). */
typedef unsigned object[0x100 / 4];
static struct {
  void *(*mon)(void *); void (*mon_end)(void *); int (*get)(void *); int (*set)(void *, int);
  void *(*srf)(void *); void (*srf_end)(void *); void (*show)(void *, int, int, int, int, int, int, int, int); void (*hide)(void *, int); void (*disp)(void *, int);
} f;
static volatile int plane_state;                       /* 0 not looked up, 1 all there, 2 only the reading, 3 nothing */
static object surface __attribute__((aligned(64)));
static int made;

static void plane_load(void)
{
  static object lib __attribute__((aligned(64)));
  static volatile int at_it;
  int st = 3;
  if (plane_state) return;
  while (__atomic_exchange_n(&at_it, 1, __ATOMIC_ACQUIRE)) Sleep(1);
  if (!plane_state) {
    HANDLE d = LoadLibraryW(L"NDeviceLib.dll"), g = LoadLibraryW(L"GraphicsLib.dll");
    void *(*make)(void *) = d ? GetProcAddressW(d, L"??0NDeviceLibInitializer@@QAA@XZ") : 0;
    void (*init)(void *) = d ? GetProcAddressW(d, L"?Initialize@NDeviceLibInitializer@@QAAXXZ") : 0;
    if (make && init) {
      make(lib); init(lib);
      f.mon = GetProcAddressW(d, L"??0NMonitorSystem@@QAA@XZ"); f.mon_end = GetProcAddressW(d, L"??1NMonitorSystem@@UAA@XZ");
      f.get = GetProcAddressW(d, L"?GetMonitorMode@NMonitorSystem@@QAAHXZ"); f.set = GetProcAddressW(d, L"?SetMonitorMode@NMonitorSystem@@QAAHH@Z");
      if (f.mon && f.mon_end && f.get) st = 2;
    }
    if (st == 2 && g) {
      f.srf = GetProcAddressW(g, L"??0NVideoSurface@@QAA@XZ"); f.srf_end = GetProcAddressW(g, L"??1NVideoSurface@@UAA@XZ");
      f.show = GetProcAddressW(g, L"?Show@NVideoSurface@@QAAXHHHHHHHH@Z"); f.hide = GetProcAddressW(g, L"?Hide@NVideoSurface@@QAAXH@Z");
      f.disp = GetProcAddressW(g, L"?RequestDisp@NVideoSurface@@AAAXH@Z");     /* may be missing */
      if (f.set && f.srf && f.srf_end && f.show && f.hide) st = 1;
    }
    LOG("[graph] the display's library: %s", st == 1 ? "all there" : st == 2 ? "only the mode can be read" : "not there");
    __atomic_store_n(&plane_state, st, __ATOMIC_RELEASE);
  }
  __atomic_store_n(&at_it, 0, __ATOMIC_RELEASE);
}
static int plane_mode(void)                            /* -1: it cannot be read */
{
  object o __attribute__((aligned(64)));
  plane_load();
  if (plane_state == 3) return -1;
  f.mon(o);
  int m = f.get(o);
  f.mon_end(o);
  return m;
}
static int mode_set(int m) { object o __attribute__((aligned(64))); f.mon(o); int r = f.set(o, m); f.mon_end(o); return r; }
/* the old mode back, but only over our own: a third one may be the camera's */
static int put_back(int old, int also)
{
  int m = plane_mode();
  if ((m == PLANE_MODE || (also && m == old)) && old >= 0 && old != PLANE_MODE) { mode_set(old); m = plane_mode(); }
  return m >= 0 && m != PLANE_MODE;
}
/* In another mode than ours and the old one the display is somebody else's, the reversing camera's for one, and there is only one video surface.
 * Hidden then, it is the camera's picture that goes: seen in a car, its buttons were there and the picture was black. So it is left as it is,
 * and hidden once the old mode is back (guard). */
static volatile int left_up;
static int plane_hide(int old)                         /* 1: the display has left the picture's mode */
{
  if (plane_state != 1) return 0;
  int now = plane_mode();
  if (now >= 0 && now != old && now != PLANE_MODE) { left_up = 1; return 1; }
  left_up = 0;
  put_back(old, 1);
  if (!made) { f.srf(surface); made = 1; }
  if (f.disp) f.disp(surface, 0);
  f.hide(surface, 1);
  f.srf_end(surface); made = 0;
  return put_back(old, 0);
}
static int plane_show(int old, int x, int y, int w, int h)     /* 0: it did not work, and what was done has been undone */
{
  if (plane_state != 1 || plane_mode() != old) return 0;     /* the camera may have come since: its surface is the same one */
  if (!made) { f.srf(surface); made = 1; }
  left_up = 0;
  f.show(surface, x, y, w, h, 0, 0, 0, 0);
  if (f.disp) f.disp(surface, 3);
  if (plane_mode() != old || !mode_set(PLANE_MODE)) { plane_hide(old); return 0; }     /* somebody took the display meanwhile: never over it */
  return 1;
}

/* The file that says "a program has the decoder open" (see vdp.c) is there for as long as the filters are joined. While the picture
 * is up it also holds the mode the display had before: a run that dies leaves the display in the picture's mode. */
enum { JOINED = -1, GONE = -2 };
static void note(int old)
{
  DWORD put;
  if (old == GONE) { DeleteFileW(LEFT_OPEN); return; }
  HANDLE h = CreateFileW(LEFT_OPEN, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) return;
  WriteFile(h, &old, 4, &put, 0);
  CloseHandle(h);
}
void graph30_check(void)
{
  DWORD n = 0;
  int *v = ihu_file_exists(LEFT_OPEN) ? ihu_read_file(LEFT_OPEN, &n) : 0;
  if (v && n == 4 && *v >= 0 && plane_mode() == PLANE_MODE) {
    LOGE("[graph] a run ended with its picture up: the display gets mode %d back", *v);
    LOG("[graph] the display %s", plane_hide(*v) ? "is as it was" : "does not leave the picture's mode");
    note(JOINED);
  }
  if (v) ihu_free(v);
}
/* The unit's decoder answers to events of this name: is one there, then it is at work in another program. Ours makes them too. */
static int own_events;
static int events_there(void)
{
  SetLastError(0);
  HANDLE e = CreateEventW(0, 0, 0, L"AVCDECResEvent");
  int there = e && GetLastError() == 183;
  if (e) CloseHandle(e);
  return there;
}

/* ---- a picture from the phone. It is also the sample the decoder gets, so it is copied once ---- */
typedef struct { u32 came, stamp, touch, fed; int known; } when;     /* came from the phone, made by the phone's clock, the finger it answers, given to the decoder; known: the phone's clock was told */
typedef struct frame { void **vt; volatile int refs; struct frame *next; u32 n, no; when w; u8 key, first, more; u8 d[]; } frame;
static void *frame_vt[19];
static frame *head, *tail;
static volatile u32 count, bytes, whole;               /* whole: count without later parts */
static u8 sps[CFG], pps[CFG];
static u32 nsps, npps, cfg_w, cfg_h, numbers;

static void drop(frame *x) { if (!ADD(x->refs, -1)) ihu_free(x); }
static void drop_list(frame *x) { while (x) { frame *n = x->next; drop(x); x = n; } }
static frame *take_all(void) { frame *x = head; head = tail = 0; count = bytes = whole = 0; return x; }     /* qm is held */

/* one piece after the other, between start codes of three or four bytes. 0 at the end, -1: this is not such a stream */
static int piece(const u8 *p, u32 n, u32 *at, const u8 **q, u32 *k)
{
  u32 i = *at, j;
  if (i >= n) return 0;
  while (i < n && !p[i]) i++;
  if (i < 2 + *at || i >= n || p[i] != 1) return i >= n && *at ? 0 : -1;
  i++;
  for (j = i; j + 2 < n && (p[j + 2] > 1 || p[j] || p[j + 1]); ) j += p[j + 2] > 1 ? 3 : 1;
  if (j + 2 >= n) j = n;
  *q = p + i; *at = j;
  while (j > i && !p[j - 1]) j--;
  *k = j - i;
  return *k && !(**q & 0x80) ? 1 : -1;
}

/* the picture's size, as the stream's own settings say it, in whole blocks of 16 */
typedef struct { const u8 *p; u32 n, i; int z, left; u32 b; } bit_reader;
static u32 bit(bit_reader *s)
{
  if (!s->left) {
    u32 v = 0;
    if (s->i < s->n) { v = s->p[s->i++]; if (s->z >= 2 && v == 3) { s->z = 0; v = s->i < s->n ? s->p[s->i++] : 0; } s->z = v ? 0 : s->z + 1; }
    s->b = v; s->left = 8;
  }
  return s->b >> --s->left & 1;
}
static u32 bits(bit_reader *s, int n) { u32 v = 0; while (n--) v = v << 1 | bit(s); return v; }
static u32 ue(bit_reader *s) { int n = 0; while (!bit(s) && n < 31) n++; return (1u << n) - 1 + bits(s, n); }
static int size_of(const u8 *p, u32 n, u32 *w, u32 *h)
{
  bit_reader s = { p, n, 1, 0, 0, 0 };
  u32 prof = bits(&s, 8), i, k, c;
  bits(&s, 16); ue(&s);
  if (prof == 100 || prof == 110 || prof == 122 || prof == 244 || prof == 44 || prof == 83 || prof == 86 || prof == 118 || prof == 128) {
    c = ue(&s); if (c == 3) bit(&s);
    ue(&s); ue(&s); bit(&s);
    if (bit(&s)) for (i = 0; i < (c == 3 ? 12u : 8u); i++) if (bit(&s)) {
      int last = 8, next = 8;
      for (k = 0; k < (i < 6 ? 16u : 64u); k++) { if (next) { u32 v = ue(&s); next = (last + (v & 1 ? (int)(v / 2) + 1 : -(int)(v / 2))) & 255; } if (next) last = next; }
    }
  }
  ue(&s); c = ue(&s);
  if (!c) ue(&s);
  else if (c == 1) { bit(&s); ue(&s); ue(&s); k = ue(&s); if (k > 255) return 0; while (k--) ue(&s); }
  ue(&s); bit(&s);
  *w = (ue(&s) + 1) * 16; *h = (ue(&s) + 1) * 16;
  if (!bit(&s)) *h *= 2;
  return s.i <= s.n && *w <= 4096 && *h <= 4096;
}
static int other_size(void) { return cfg_w && (cfg_w != (u32)((P.w + 15) & ~15) || cfg_h != (u32)((P.h + 15) & ~15)); }

static when next_when;
void graph30_when(u32 came, u32 stamp, u32 touch) { next_when.came = came; next_when.stamp = stamp; next_when.touch = touch; next_when.known = 1; }

/* The decoder gets each piece with its length in front, and the stream's settings inside every whole picture. */
void graph30_give(const u8 *p, u32 n)
{
  static struct { const u8 *p; u32 n; } part[128];
  const u8 *q;
  u32 k, at = 0, total = 0, w, h;
  int parts = 0, r, more = 0, idr = 0, pic = 0, had_s = 0, had_p = 0, full = 0, s = state;
  frame *x, *old = 0;
  if (s != G30_OPENING && s != G30_READY && s != G30_PICTURE) return;
  while (parts < 128 && (r = piece(p, n, &at, &part[parts].p, &part[parts].n)) > 0) parts++;
  if (r || !parts || parts == 128) { if (I.odd++ < 5) LOGE("[graph] a picture that cannot be read, %u bytes", n); need_key = 1; return; }
  for (int i = 0; i < parts; i++) {
    q = part[i].p; k = part[i].n;
    int t = *q & 31;
    if (t == 9 || t == 12) continue;                   /* marks and filling: the decoder gets on without them */
    if (t == 7 && k <= CFG && k > 3 && size_of(q, k, &w, &h)) {
      if (w != cfg_w || h != cfg_h) LOG("[graph] the stream itself says %ux%u", w, h);
      memcpy(sps, q, k); nsps = k; had_s = 1; I.sw = cfg_w = w; I.sh = cfg_h = h;
    }
    if (t == 8 && k <= CFG && k > 1) { memcpy(pps, q, k); npps = k; had_p = 1; }
    if (t == 5) idr = 1;
    if (t >= 1 && t <= 5) { if (!pic && t != 3 && t != 4 && k > 1 && !(q[1] & 0x80)) more = 1; pic = 1; }     /* not the picture's first block: the rest of one */
    total += 4 + k;
  }
  if (other_size()) { fail("the phone sends another size than was agreed", 0); return; }
  if (!pic) return;                                    /* only the settings: kept, and sent with the next whole picture */
  if (more) { I.pieces++; if (need_key) return; }
  else if (idr) { if (!nsps || !npps) { need_key = 1; return; } if (!had_s) total += 4 + nsps; if (!had_p) total += 4 + npps; I.key++; }
  else if (need_key) return;
  if (total > (u32)(P.w * P.h * 3)) { I.odd++; need_key = 1; return; }     /* more than the decoder was promised */
  if (!(x = ihu_alloc(sizeof *x + total))) { need_key = 1; I.overflow++; return; }
  if (next_when.known) x->w = next_when; else { memset(&x->w, 0, sizeof x->w); x->w.came = GetTickCount(); }
  next_when.known = 0;
  x->vt = frame_vt; x->refs = 1; x->n = total; x->key = (u8)(idr && !more); x->more = (u8)more;
  u8 *o = x->d;
#define PUT(a, m) do { o[0] = (u8)((m) >> 24); o[1] = (u8)((m) >> 16); o[2] = (u8)((m) >> 8); o[3] = (u8)(m); memcpy(o + 4, a, m); o += 4 + (m); } while (0)
  if (idr && !more && !had_s) PUT(sps, nsps);
  if (idr && !more && !had_p) PUT(pps, npps);
  for (int i = 0; i < parts; i++) { q = part[i].p; k = part[i].n; if ((*q & 31) != 9 && (*q & 31) != 12) PUT(q, k); }
  if (!take(qm, 100)) { ihu_free(x); need_key = 1; return; }
  if ((!idr || more) && need_key) { ReleaseMutex(qm); ihu_free(x); return; }     /* emptied meanwhile: what this one builds on is gone */
  if (idr && !more && (!gate || need_key)) old = take_all();                     /* nothing before a whole picture is needed, unless it is being shown */
  else if (count >= Q_MOST || bytes + total > Q_BYTES) { old = take_all(); I.overflow++; full = !idr || more; }
  if (full) need_key = 1;
  else {
    if (more) x->no = numbers - 1; else { x->no = numbers++; whole++; }
    if (idr && !more) { need_key = 0; key_asks = 0; }
    if (tail) tail->next = x; else head = x;
    tail = x; count++; bytes += total; I.kept++;
  }
  ReleaseMutex(qm);
  drop_list(old);
  if (full) { ihu_free(x); return; }
  SetEvent(qev);
}

/* ---- COM, only what is used ---- */
typedef struct { u32 a, b, c, d; } guid;
#define DS(x) { x, 0x11CE0AD4, 0x20003AB0, 0x70A70BAF }           /* 56a868xx-0ad4-11ce-b03a-0020af0ba770 */
#define FOURCC(x) { x, 0x00100000, 0xAA000080, 0x719B3800 }
static const guid IUNK = { 0, 0, 0xC0, 0x46000000 }, IPIN = DS(0x56A86891), IFILTER = DS(0x56A86895), ISAMPLE = DS(0x56A8689A), IMEMIN = DS(0x56A8689D),
  IGRAPH = DS(0x56A868A9), IWINDOW = DS(0x56A868B4), IBASICV = DS(0x56A868B5), IBAG = { 0x55272A00, 0x11CE42CB, 0xAA003581, 0x51B84B00 },
  IFACTORY = { 1, 0, 0xC0, 0x46000000 }, C_GRAPH = { 0xE436EBB3, 0x11CE524F, 0x2000539F, 0x70A70BAF },
  C_DEC = { 0xC0D6622F, 0x4F4BB27A, 0x1611BAAD, 0xCBCBFF7F }, C_REN = { 0xFF979EF3, 0x41B6921D, 0xB1468BB0, 0x7CC398BB },
  VIDS = FOURCC(0x73646976), H264 = FOURCC(0x34363248), NV2X = FOURCC(0x5832564E), VIDEO2 = { 0xF72A76A0, 0x11D0EB0A, 0x0000E4AC, 0xBA16CCC0 };
static int is(const guid *a, const guid *b) { return a->a == b->a && a->b == b->b && a->c == b->c && a->d == b->d; }
typedef struct { guid major, sub; u32 fixed, temporal, sample; guid format; void *unk; u32 n; void *p; } media_type;
typedef struct { u32 source[4], target[4], rate, errors, time[2], interlace, protect, ax, ay, control, spare; u32 size; int w, h; unsigned short planes, bits; u32 four, image, rest[4]; } video_info;
typedef char sizes_check[sizeof(media_type) == 0x48 && sizeof(video_info) == 0x70 ? 1 : -1];
typedef struct { void **vt; } com;
#define M(o, i, ...) ((hr (*)(void *, ##__VA_ARGS__))((com *)(o))->vt[i])
static hr ask(void *o, const guid *g, void *out) { *(void **)out = 0; return M(o, 0, const guid *, void *)(o, g, out); }
static void let_go(void *pp) { void **p = pp, *o = *p; *p = 0; if (o) M(o, 2)(o); }

/* Both types as the unit's own players give them. Into the decoder: the true size, three bytes a point. Out of it: rows in whole 32, a byte and a half a point. */
static media_type t_in, t_out;
static video_info v_in, v_out;
static void type(media_type *t, video_info *v, const guid *sub, u32 four, u32 image)
{
  memset(t, 0, sizeof *t); memset(v, 0, sizeof *v);
  t->major = VIDS; t->sub = *sub; t->temporal = 1; t->sample = image; t->format = VIDEO2; t->n = sizeof *v; t->p = v;
  v->time[0] = 333333; v->size = 40; v->w = P.w; v->h = P.h; v->planes = 1; v->bits = 12; v->four = four; v->image = image;
}

/* ---- the picture as a sample ---- */
OURS hr s_ask(frame *x, const guid *g, void **o) { if (!o) return E_PTR; *o = 0; if (!is(g, &IUNK) && !is(g, &ISAMPLE)) return E_NOIF; ADD(x->refs, 1); *o = x; return 0; }
OURS hr s_hold(frame *x) { return ADD(x->refs, 1); }
OURS hr s_drop(frame *x) { int r = ADD(x->refs, -1); if (!r) ihu_free(x); return r; }
OURS hr s_data(frame *x, u8 **o) { if (!o) return E_PTR; *o = x->d; return 0; }
OURS hr s_size(frame *x) { return (hr)x->n; }
OURS hr s_notime(frame *x) { (void)x; return E_NOTIME; }     /* no time on a live picture, so none is early or late */
OURS hr s_yes(frame *x) { (void)x; return 0; }
OURS hr s_no(frame *x) { (void)x; return 1; }
OURS hr s_key(frame *x) { return !x->key; }
OURS hr s_first(frame *x) { return !x->first; }
OURS hr s_type(frame *x, void **o) { (void)x; if (!o) return E_PTR; *o = 0; return 1; }
OURS hr s_number(frame *x, u32 *a, u32 *b) { if (!a || !b) return E_PTR; a[0] = x->no; a[1] = 0; b[0] = x->no + 1; b[1] = 0; return 0; }
DOOR(s_ask) DOOR(s_hold) DOOR(s_drop) DOOR(s_data) DOOR(s_size) DOOR(s_notime) DOOR(s_yes) DOOR(s_no) DOOR(s_key) DOOR(s_first) DOOR(s_type) DOOR(s_number)

/* ---- our end that feeds the decoder: a bare pin ---- */
static struct { void **vt; void *peer; } src;
static void *src_vt[18];
static void *(*co_alloc)(u32);
OURS hr o_ask(void *s, const guid *g, void **o) { if (!o) return E_PTR; *o = 0; if (!is(g, &IUNK) && !is(g, &IPIN)) return E_NOIF; *o = s; return 0; }
OURS hr o_one(void *s) { (void)s; return 1; }
OURS hr o_not(void *s) { (void)s; return E_NOTIMP; }
OURS hr o_ok(void *s) { (void)s; return 0; }
OURS hr o_part(void *s) { (void)s; if (!src.peer) return 1; let_go(&src.peer); return 0; }
OURS hr o_peer(void *s, void **o) { (void)s; if (!o) return E_PTR; *o = src.peer; if (!*o) return E_NOTCONN; M(*o, 1)(*o); return 0; }
OURS hr o_type(void *s, media_type *t)                /* the caller frees the format */
{
  (void)s;
  if (!t) return E_PTR;
  memcpy(t, &t_in, sizeof *t);
  if (!(t->p = co_alloc(sizeof v_in))) return E_MEMORY;
  memcpy(t->p, &v_in, sizeof v_in);
  return 0;
}
OURS hr o_info(void *s, u32 *i) { (void)s; if (!i) return E_PTR; memset(i, 0, 8 + 256); i[1] = 1; ((unsigned short *)(i + 2))[0] = 'U'; ((unsigned short *)(i + 2))[1] = 't'; return 0; }
OURS hr o_way(void *s, u32 *d) { (void)s; if (!d) return E_PTR; *d = 1; return 0; }
OURS hr o_name(void *s, unsigned short **o) { (void)s; if (!o) return E_PTR; if (!(*o = co_alloc(8))) return E_MEMORY; (*o)[0] = 'U'; (*o)[1] = 't'; (*o)[2] = 0; return 0; }
OURS hr o_takes(void *s, const media_type *t) { (void)s; return t && is(&t->major, &VIDS) && is(&t->sub, &H264) ? 0 : 1; }
DOOR(o_ask) DOOR(o_one) DOOR(o_not) DOOR(o_ok) DOOR(o_part) DOOR(o_peer) DOOR(o_type) DOOR(o_info) DOOR(o_way) DOOR(o_name) DOOR(o_takes)

/* ---- the gate between decoder and renderer: the decoder believes it talks to the renderer's pin, and every picture passes here ---- */
static struct { void **pin; void **mem; void *to, *to_mem; } mid;
static void *mid_vt[18], *mem_vt[9];
#define ON(i, ...) M(mid.to, i, ##__VA_ARGS__)(mid.to
OURS hr m_ask(void *s, const guid *g, void **o) { (void)s; if (!o) return E_PTR; *o = is(g, &IUNK) || is(g, &IPIN) ? (void *)&mid.pin : is(g, &IMEMIN) ? (void *)&mid.mem : 0; return *o ? 0 : E_NOIF; }
OURS hr m_join(void *s, void *from, const media_type *t)
{
  (void)s;
  if (!t) return E_PTR;
  I.offered[0] = t->sub.a;
  if (t->p && t->n >= sizeof(video_info) && is(&t->format, &VIDEO2)) { const video_info *v = t->p; I.offered[1] = (u32)v->w; I.offered[2] = (u32)v->h; I.offered[3] = v->image; }
  return ON(4, void *, const media_type *), from, &t_out);
}
OURS hr m_part(void *s) { (void)s; return ON(5)); }
OURS hr m_peer(void *s, void *a) { (void)s; return ON(6, void *), a); }
OURS hr m_type(void *s, void *a) { (void)s; return ON(7, void *), a); }
OURS hr m_info(void *s, void *a) { (void)s; return ON(8, void *), a); }
OURS hr m_way(void *s, void *a) { (void)s; return ON(9, void *), a); }
OURS hr m_name(void *s, void *a) { (void)s; return ON(10, void *), a); }
OURS hr m_takes(void *s, void *a) { (void)s; return ON(11, void *), a); }
OURS hr m_types(void *s, void *a) { (void)s; return ON(12, void *), a); }
OURS hr m_inside(void *s, void *a, void *b) { (void)s; return ON(13, void *, void *), a, b); }
OURS hr m_end(void *s) { (void)s; return ON(14)); }
OURS hr m_flush(void *s) { (void)s; return ON(15)); }
OURS hr m_flushed(void *s) { (void)s; return ON(16)); }
OURS hr m_noalloc(void *s, void **o) { (void)s; if (!o) return E_PTR; *o = 0; return E_NOALLOC; }
OURS hr m_alloc(void *s, void *a, u32 b) { (void)s; return M(mid.to_mem, 4, void *, u32)(mid.to_mem, a, b); }
OURS hr m_wants(void *s, void *a) { (void)s; return M(mid.to_mem, 5, void *)(mid.to_mem, a); }
/* ---- how even the pictures are on the way, and how long they take: only measured, nothing is held back or hurried ----
 * The filters give no time back with a picture, but they give one for each that goes in and in the same order (seen in a car: 2265 in, 2265 out),
 * so the pictures inside are counted. Two pictures that the phone made within 50 ms belong to one movement; how far apart those two came
 * and were shown is what the eye sees. A longer time between them is the phone's own: it sends nothing while nothing moves. */
enum { INSIDE = 32, PACE = 300, ONE_MOVE = 50 };
static when in_dec[INSIDE];
static volatile u32 dec_in, dec_out;                   /* the graph thread's; the decoder's */
static struct { u32 n, sum[4], most[4], moves, came, came_most, came_late, shown, shown_most, shown_late, shown_close, paused, left, by_finger, finger_ms, finger_left; } pace;
static when last_when;
static u32 last_shown;
static volatile int pace_lost;
/* What waits behind a picture that has come out of the decoder. The renderer takes one in 33 ms and the phone makes one in 33 ms, so a queue that
 * has once arisen never goes away by itself (seen in a car: five to seven inside the decoder for as long as the car was driven, 200 to 330 ms).
 * So one that is DECODED, which no other needs any more, is passed over now and then until at most BEHIND wait. The renderer takes the next
 * one in the same 33 ms: the picture does not stop. Never two within APART, none of the FIRST, never the newest one. */
enum { BEHIND = 1, APART = 8, FIRST = 3, VAIN = 24, QUICK = 400, QUICK_VAIN = 4 };
/* The one that waits is a picture of delay, 17 to 33 ms, which nobody sees until a finger moves the picture. So none waits while a finger is on the
 * screen, nor for QUICK ms after its last report: the first costs one picture, and later each that the phone sends late. */
static volatile u32 finger_at;                         /* the last report. 0: none */
void graph30_finger(void) { finger_at = GetTickCount() | 1; }
static int lately(void) { u32 at = finger_at; return at && (int)(GetTickCount() - at) < QUICK; }      /* set by another thread, perhaps just now */
static struct { u32 taken, apart, vain, quick; } line;        /* since the filters started; since the last one passed over; passed over since the queue was last short */
static int passed_over(int known)                      /* the decoder's thread; this picture is counted out already */
{
  int late = whole > 3;                                /* far behind, whatever is inside */
  line.apart++;
  if (!lately()) line.quick = 0;
  if (line.taken < FIRST) return 0;
  if (known) {
    int behind = (int)(dec_in - dec_out + whole), quick = lately() && behind == BEHIND;      /* below 0 for a moment, when pace_idle puts the count right just as one comes out */
    if (behind < BEHIND) line.quick = 0;
    if (behind <= BEHIND) line.vain = 0;
    if (quick) { if (!late && line.apart >= APART && line.quick < QUICK_VAIN) { line.quick++; late = 1; } }      /* so many in vain, and it is the count that is wrong by one, or the decoder that keeps one: no more in this touch */
    else if (behind <= BEHIND) ;
    else if (!late && line.apart >= APART) {
      if (line.vain++ < VAIN) late = 1;
      else { pace_lost = 1; LOG("[pace] %u passed over and still %d seem to wait: the count is not believed until the next pause", VAIN, behind); }
    }
  }
  if (late) line.apart = 0;
  return late;
}
static void pace_anew(void) { pace_lost = 0; dec_in = dec_out = 0; memset(&line, 0, sizeof line); memset(&pace, 0, sizeof pace); last_when.known = 0; }      /* nothing is inside the filters */
static void pace_in(const when *w) { when *to = &in_dec[dec_in % INSIDE]; *to = *w; to->fed = GetTickCount(); FENCE(); dec_in++; }
static void pace_idle(void)                            /* the graph thread, with nothing to give: half a second without one going in or coming out, and none is inside */
{
  static u32 in, out, since;
  u32 t = GetTickCount();
  if (in != I.fed || out != I.decoded || inside || !since) { in = I.fed; out = I.decoded; since = t ? t : 1; return; }
  if (t - since >= 500 && (pace_lost || dec_in != dec_out)) { dec_out = dec_in; line.vain = 0; FENCE(); pace_lost = 0; }
}
static void pace_say(void)
{
  u32 n = pace.n, m = pace.moves ? pace.moves : 1;
  if (!n) return;
  LOG("[pace] %u pictures, ms on average/at most: to the decoder %u/%u, in it %u/%u, the renderer %u/%u, all of it %u/%u. %u of them followed one that the phone made within %d ms: came %u/%u, %u over 50; shown %u/%u, %u over 50, %u under 17. The phone itself paused %u times; not shown %u. While touched: %u, all of it %u ms, not shown %u",
      n, pace.sum[0] / n, pace.most[0], pace.sum[1] / n, pace.most[1], pace.sum[2] / n, pace.most[2], pace.sum[3] / n, pace.most[3], pace.moves, ONE_MOVE,
      pace.came / m, pace.came_most, pace.came_late, pace.shown / m, pace.shown_most, pace.shown_late, pace.shown_close, pace.paused, pace.left, pace.by_finger, pace.by_finger ? pace.finger_ms / pace.by_finger : 0, pace.finger_left);
  memset(&pace, 0, sizeof pace);
}
static void pace_out(const when *w, u32 out, u32 done)  /* the renderer has it since `done` */
{
  static u32 lines;
  u32 step[4] = { w->fed - w->came, out - w->fed, done - out, done - w->came };
  for (int i = 0; i < 4; i++) { if ((int)step[i] < 0) step[i] = 0; pace.sum[i] += step[i]; if (step[i] > pace.most[i]) pace.most[i] = step[i]; }
  if (lately()) { pace.by_finger++; pace.finger_ms += step[3]; }
  if (w->known && last_when.known) {
    u32 made = w->stamp - last_when.stamp, came = w->came - last_when.came, shown = done - last_shown;
    if (made > ONE_MOVE) pace.paused++;
    else {
      pace.moves++; pace.came += came; pace.shown += shown;
      if (came > pace.came_most) pace.came_most = came;
      if (shown > pace.shown_most) pace.shown_most = shown;
      pace.came_late += came > 50; pace.shown_late += shown > 50; pace.shown_close += shown < 17;
    }
  }
  last_when = *w; last_shown = done;
  if (w->touch && (lines++ < 40 || lines % 10 == 0)) LOG("[pace] a finger on a still picture: the phone's next picture came %u ms later, and the renderer had it %u ms after that", w->came - (w->touch & ~1u), done - w->came);
  if (++pace.n >= PACE) pace_say();
}

static hr give_on(void *sample);
OURS hr m_picture(void *s, void *sample)
{
  (void)s;
  ADD(inside, 1);
  hr r = give_on(sample);
  ADD(inside, -1);
  return r;
}
static hr give_on(void *sample)
{
  int moved = P.wide != P.w;
  u8 *d = 0;
  if (!sample) return E_PTR;
  I.decoded++;
  when w; int known = !pace_lost && dec_out != dec_in; u32 out = GetTickCount();
  if (known) { FENCE(); w = in_dec[dec_out % INSIDE]; dec_out++; }
  if (!I.bytes) { I.bytes = (u32)M(sample, 11)(sample); LOG("[graph] the first picture has come out of the decoder: it holds %u bytes", I.bytes); }
  if (!gate) return 0;
  if (moved && (I.bytes != 4 || M(sample, 3, u8 **)(sample, &d) < 0 || !d || ((u32)d & 3))) { fail("the decoder's picture is not an address", 0); return 0; }
  if (passed_over(known)) {
    pace.left++; pace.finger_left += (u32)lately();
    if (known && w.known && last_when.known && w.stamp - last_when.stamp <= ONE_MOVE) { last_when.stamp = w.stamp; last_when.came = w.came; }     /* not a pause of the phone's */
    return 0;
  }
  if (moved) *(u32 *)d += (u32)P.from;
  hr r = M(mid.to_mem, 6, void *)(mid.to_mem, sample);
  if (moved) *(u32 *)d -= (u32)P.from;
  if (!r && known) pace_out(&w, out, GetTickCount());
  if (!r) line.taken++;
  if (!r) { if (!I.drawn++) LOG("[graph] the renderer has taken the first picture"); I.fails = 0; if (gate && state == G30_READY) state = G30_PICTURE; }
  else { if (!I.fails) LOGE("[graph] the renderer refuses a picture: %x, %u ms after it was put up for time %u, the mode is %d", (unsigned)r, GetTickCount() - up_at, shows, plane_mode()); if (ADD(I.fails, 1) >= 30) fail("the renderer does not take the pictures", r); }
  return r;
}
OURS hr m_pictures(void *s, void **a, int n, int *done) { if (!a || !done) return E_PTR; *done = 0; for (int i = 0; i < n; i++) { hr r = m_picture(s, a[i]); if (r) return r; ++*done; } return 0; }
DOOR(m_ask) DOOR(m_join) DOOR(m_part) DOOR(m_peer) DOOR(m_type) DOOR(m_info) DOOR(m_way) DOOR(m_name) DOOR(m_takes) DOOR(m_types) DOOR(m_inside)
DOOR(m_end) DOOR(m_flush) DOOR(m_flushed) DOOR(m_noalloc) DOOR(m_alloc) DOOR(m_wants) DOOR(m_picture) DOOR(m_pictures)

static void tables(void)
{
  void *a[19] = { D(s_ask), D(s_hold), D(s_drop), D(s_data), D(s_size), D(s_notime), D(s_yes), D(s_key), D(s_yes), D(s_no), D(s_yes), D(s_size), D(s_yes), D(s_type), D(s_yes), D(s_first), D(s_yes), D(s_number), D(s_yes) };
  void *b[18] = { D(o_ask), D(o_one), D(o_one), D(o_not), D(o_not), D(o_part), D(o_peer), D(o_type), D(o_info), D(o_way), D(o_name), D(o_takes), D(o_not), D(o_not), D(o_ok), D(o_ok), D(o_ok), D(o_ok) };
  void *c[18] = { D(m_ask), D(o_one), D(o_one), D(o_not), D(m_join), D(m_part), D(m_peer), D(m_type), D(m_info), D(m_way), D(m_name), D(m_takes), D(m_types), D(m_inside), D(m_end), D(m_flush), D(m_flushed), D(o_ok) };
  void *d[9] = { D(m_ask), D(o_one), D(o_one), D(m_noalloc), D(m_alloc), D(m_wants), D(m_picture), D(m_pictures), D(o_ok) };
  memcpy(frame_vt, a, sizeof a); memcpy(src_vt, b, sizeof b); memcpy(mid_vt, c, sizeof c); memcpy(mem_vt, d, sizeof d);
  src.vt = src_vt; mid.pin = mid_vt; mid.mem = mem_vt;
}

/* ---- joining and letting go, on the graph thread ---- */
static hr (*co_init)(void *, u32);
static void (*co_end)(void);
static hr (*co_make)(const guid *, void *, u32, const guid *, void *);
static struct { int com; HANDLE dll[2]; void *graph, *dec, *ren, *din, *dout, *rin, *dmem; } G;

/* as it is registered; otherwise straight from the unit's own file, and nothing is written in the registry */
static int make(const guid *c, const wchar_t *file, int i, void **out)
{
  hr (*get)(const guid *, const guid *, void *);
  void *fac = 0;
  *out = 0;
  hr r = co_make(c, 0, 1, &IFILTER, out);
  if (r >= 0 && *out) return 1;
  LOG("[graph] %S is not registered (%x): taken from the file", file, (unsigned)r);
  *out = 0;
  if (!(G.dll[i] = LoadLibraryW(file)) || !(get = GetProcAddressW(G.dll[i], L"DllGetClassObject"))) return 0;
  r = get(c, &IFACTORY, &fac);
  if (r < 0 || !fac) return 0;
  r = M(fac, 3, void *, const guid *, void *)(fac, 0, &IFILTER, out);
  let_go(&fac);
  return r >= 0 && *out;
}
static void *pin(void *filter, u32 way)
{
  void *e = 0, *p;
  u32 n, d;
  if (M(filter, 10, void *)(filter, &e) < 0 || !e) return 0;
  for (int i = 0; i < 8; i++) {
    p = 0; n = 0;
    if (M(e, 3, u32, void *, u32 *)(e, 1, &p, &n) || !p) break;
    d = 9;
    if (M(p, 9, u32 *)(p, &d) >= 0 && d == way) { let_go(&e); return p; }
    let_go(&p);
  }
  let_go(&e);
  return 0;
}
#define TRY(t, x) do { hr r_ = (x); if (r_ < 0) { fail(t, r_); return 0; } } while (0)
#define HAVE(t, x) do { if (!(x)) { fail(t, 0); return 0; } } while (0)
static int build(void)
{
  HANDLE o = LoadLibraryW(L"ole32.dll");
  u32 lines = (u32)(P.h + 31) & ~31u;
  void *x;
  HAVE("ole32.dll is missing", o);
  co_init = GetProcAddressW(o, L"CoInitializeEx"); co_end = GetProcAddressW(o, L"CoUninitialize");
  co_make = GetProcAddressW(o, L"CoCreateInstance"); co_alloc = GetProcAddressW(o, L"CoTaskMemAlloc");
  HAVE("COM is missing", co_init && co_end && co_make && co_alloc);
  hr r = co_init(0, 0);
  LOG("[graph] COM on this thread: %x", (unsigned)r);
  if (r >= 0) G.com = 1; else if (r != (hr)0x80010106) TRY("COM does not start", r);
  r = co_make(&C_GRAPH, 0, 1, &IGRAPH, &G.graph);
  if (r >= 0 && !G.graph) r = (hr)0x80004005;
  TRY("no filter graph can be made", r);
  HAVE("the unit's decoder is not found", make(&C_DEC, L"\\Windows\\DecoderFilterH264.dll", 0, &G.dec));
  if (ask(G.dec, &IBAG, &x) >= 0 && x) {               /* the number is pointed at */
    u32 one = 1, v[4] = { 0, 0, 0, 0 };
    v[2] = (u32)&one;
    r = M(x, 4, const wchar_t *, void *)(x, L"DecMode", v);
    let_go(&x);
    LOG("[graph] the decoder's mode is set: %x", (unsigned)r);
  }
  HAVE("the unit's renderer is not found", make(&C_REN, L"\\Windows\\DTDVideoRenderer.dll", 1, &G.ren));
  TRY("the decoder does not go into the graph", M(G.graph, 3, void *, const wchar_t *)(G.graph, G.dec, L"AA+ H264"));
  TRY("the renderer does not go into the graph", M(G.graph, 3, void *, const wchar_t *)(G.graph, G.ren, L"AA+ picture"));
  HAVE("the decoder has no way in", G.din = pin(G.dec, 0));
  type(&t_in, &v_in, &H264, 0x31637661, (u32)(P.w * P.h * 3));     /* 'avc1' */
  v_in.target[2] = v_in.source[2] = (u32)P.w; v_in.target[3] = v_in.source[3] = (u32)P.h;
  type(&t_out, &v_out, &NV2X, 0x3158324E, (u32)P.wide * lines * 3 / 2);     /* 'N2X1' */
  v_out.w = P.wide; v_out.ax = (u32)P.ax; v_out.ay = (u32)P.ay;
  TRY("the decoder does not take the stream", M(G.din, 4, void *, const media_type *)(G.din, &src, &t_in));
  src.peer = G.din; M(G.din, 1)(G.din);
  LOG("[graph] the decoder takes a stream of %dx%d", P.w, P.h);
  HAVE("the decoder has no way out", G.dout = pin(G.dec, 1));
  HAVE("the renderer has no way in", G.rin = pin(G.ren, 0));
  mid.to = G.rin;
  TRY("the renderer takes no pictures from memory", ask(G.rin, &IMEMIN, &mid.to_mem));
  r = M(G.dout, 3, void *, const media_type *)(G.dout, &mid.pin, 0);
  if (r < 0) { LOG("[graph] joining without a type: %x; now with ours", (unsigned)r); r = M(G.dout, 3, void *, const media_type *)(G.dout, &mid.pin, &t_out); }
  LOG("[graph] the decoder offers %ux%u, %u bytes a picture, type %x; joined to the renderer: %x", I.offered[1], I.offered[2], I.offered[3], I.offered[0], (unsigned)r);
  TRY("decoder and renderer do not join", r);
  /* seen in a car when another program had just been ended with its picture up: half the width, and no joining */
  HAVE("the decoder offers another size than the stream's", !I.offered[1] || (I.offered[1] == (u32)P.w && I.offered[2] >= (u32)P.h && I.offered[2] <= lines));
  TRY("the decoder takes no pictures from memory", ask(G.din, &IMEMIN, &G.dmem));
  return 1;
}
/* All that may touch the display waits until the plane is up: place, way of drawing, and the start. Until then the filters are only joined. */
static int begin(void)
{
  void *x;
  hr r, q;
  if (ask(G.ren, &IBASICV, &x) >= 0 && x) {
    r = M(x, 31, int, int, int, int)(x, 0, 0, P.dw, P.dh);     /* left, top, width, height */
    let_go(&x);
    LOG("[graph] the picture's place 0,0 %dx%d, shape %d:%d: %x", P.dw, P.dh, P.ax, P.ay, (unsigned)r);
    TRY("the renderer refuses the picture's place", r);
  }
  if (ask(G.ren, &IWINDOW, &x) >= 0 && x) {            /* 0, then 5, as the unit's players set it */
    int got = -1;
    r = M(x, 9, int)(x, 0); q = M(x, 9, int)(x, 5);
    M(x, 10, int *)(x, &got);
    let_go(&x);
    LOG("[graph] the way of drawing: %x %x, now %d", (unsigned)r, (unsigned)q, got);
  }
  TRY("the decoder does not get ready", M(G.dec, 5)(G.dec));     /* each filter by itself: the graph's own start stood still on such a unit */
  TRY("the renderer does not get ready", M(G.ren, 5)(G.ren));
  TRY("the decoder does not run", M(G.dec, 6, u32, u32, u32)(G.dec, 0, 0, 0));
  TRY("the renderer does not run", M(G.ren, 6, u32, u32, u32)(G.ren, 0, 0, 0));
  return 1;
}
static void down(void)                                 /* the renderer first: it lets go of a decoder that waits in it */
{
  gate = 0;
  if (G.ren) M(G.ren, 4)(G.ren);
  if (G.dec) M(G.dec, 4)(G.dec);
  for (int i = 0; inside && i < 100; i++) Sleep(5);
  if (inside) {                                        /* never seen. What it is using is not given back then */
    fail("a picture is still on its way through the renderer", 0);
    G.ren = G.rin = 0; mid.to_mem = 0; G.dll[1] = 0;
    return;
  }
  if (G.graph) { if (G.rin) M(G.graph, 9, void *)(G.graph, G.rin); if (G.dout) M(G.graph, 9, void *)(G.graph, G.dout); if (G.din) M(G.graph, 9, void *)(G.graph, G.din); }
  let_go(&src.peer);
  if (G.graph && G.ren) M(G.graph, 4, void *)(G.graph, G.ren);
  if (G.graph && G.dec) M(G.graph, 4, void *)(G.graph, G.dec);
  let_go(&mid.to_mem); let_go(&G.dmem); let_go(&G.rin); mid.to = 0; let_go(&G.dout); let_go(&G.din); let_go(&G.ren); let_go(&G.dec); let_go(&G.graph);
  if (G.com) co_end();
  G.com = 0;
  for (int i = 0; i < 2; i++) { if (G.dll[i]) FreeLibrary(G.dll[i]); G.dll[i] = 0; }
}

/* ---- on the screen and off it ---- */
static int hide(void)                                  /* any thread. The gate first, then the plane. 1: the display has left the picture's mode */
{
  frame *old = 0;
  int was = gate || lit || on;                         /* what waits for its place is kept: the phone is often faster than the window */
  gate = 0; lit = 0; FENCE();
  if (state == G30_PICTURE) state = G30_READY;
  if (on) {
    int mine = take(pm, 150);                          /* a thread that is stuck in show is not waited for */
    if (on) { on = !plane_hide(mode); LOG("[graph] the picture is taken off the screen: the display %s", on ? "does NOT leave its mode yet" : "is as it was"); if (!on) note(JOINED); }
    if (mine) ReleaseMutex(pm);
  }
  if (was && qm && take(qm, 50)) { old = take_all(); need_key = 1; ReleaseMutex(qm); drop_list(old); }
  return !on;
}
static int show(int old)
{
  int ok = 0;
  if (!take(pm, 150)) return 0;
  if (!on && gate) {
    mode = old; on = 1; FENCE();
    up_x = want_x; up_y = want_y; up_w = want_w; up_h = want_h;
    note(old);
    ok = plane_show(old, up_x, up_y, up_w, up_h);
    LOG("[graph] the picture is put on the screen at %d,%d %dx%d, the mode was %d: %s", up_x, up_y, up_w, up_h, old, ok ? "up" : "refused, and undone");
    if (!ok || !gate) { on = !plane_hide(old); if (!on) note(JOINED); ok = 0; }     /* a hide that came meanwhile wins */
  }
  if (ok) { shows++; LOG("[graph] up for time %u; %u pictures went in before, a whole one was asked for %u times", shows, I.fed, asks); asks = 0; lit = 1; up_at = GetTickCount(); up_fed = I.fed; }
  ReleaseMutex(pm);
  return ok;
}
/* What the car tells its own Android Auto about the screen: 0 and 1, something covers it, 2 to 4, nothing does. Seen in a car: 0 when R is
 * chosen, the camera's mode on the display 0.5 to 0.7 s later (five times of five), the old mode when R is over, and often no word after that,
 * nor a second 0 when R is chosen once more. So a word only takes the picture away sooner, and the display's mode decides when it may come back
 * and is watched as before. Without a change of the display, the parking sensors for one, it holds for
 * two seconds at most: the camera came 549 to 754 ms after the word, nine times of nine, and one that comes later takes the picture away by the
 * display's mode. It was five seconds, and in a car that was a black screen when driving off. It is followed however often that happens. */
void graph30_car_says(int s)
{
  u32 t = GetTickCount();
  int was = on, m;
  if (s == 0 || s == 1) {
    m = was ? mode : -1;
    covered = 0; uncovered = 0; went = 0; home = m; cover_up = was; cover_word = s; cover_at = t; FENCE();
    covered = ++words; FENCE();
    hide();
    LOG("[graph] the car says %d, something covers the screen: the picture %s, %u ms after the word was read", s, !was ? "was not up" : on ? "does NOT go away" : "is away", GetTickCount() - t);
  } else {
    if (covered && s >= 2 && s <= 4) uncovered = 1;
    LOG("[graph] the car says %d", s);
  }
}
static int still_covered(int no, int m)                /* graph thread, ten times a second */
{
  u32 t = GetTickCount(), age = t - cover_at;
  int there = m < 0 || (home >= 0 ? m == home : m != PLANE_MODE && m != FILM_MODE);
  if (m == PLANE_MODE && !went && age >= CAR_MOST) there = 1;     /* it does not leave our mode, whatever we do */
  if (!there && m != PLANE_MODE && !went && covered == no) { went = 1; LOG("[graph] the display went to mode %d, %u ms after the car's word", m, age); }
  if (!there) { back_at = 0; return 1; }
  if (!back_at) back_at = t ? t : 1;
  if (went ? t - back_at < CAR_BACK : uncovered ? age < CAR_LEAST : age < CAR_MOST) return 1;
  LOG("[graph] nothing covers the screen any more, %u ms after the car's word: %s", age, went ? "the display is back in its mode" : uncovered ? "the car says so" : "the display never changed");
  if (went || uncovered) vain[cover_word] = 0;
  else if (cover_up && ++vain[cover_word]) LOG("[graph] the car's word %d has meant nothing %d times in a row", cover_word, vain[cover_word]);
  back_at = 0;
  return !__atomic_compare_exchange_n(&covered, &no, 0, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);     /* not a word that has just come */
}

/* While the car has something else on the screen, the camera or the parking sensors, or the app is a tile or shows its own pages, the filters
 * are gone, and they are made anew before the picture is put up again. Seen in a car: kept, the renderer refused the pictures afterwards, eight
 * times of eighteen, and new ones took them each time, eleven of eleven; an older program of ours that did it this
 * way got its picture back every time, and the camera was there at once. */
static void part(void)                                 /* graph thread, only with the picture off the screen */
{
  if (away || on) return;
  enter(); down(); leave();
  if (!inside) pace_say();
  started = 0; away = 1;
  note(GONE);
  LOG("[graph] the filters are let go while %s", nowhere ? "the picture has no place" : "the car has the screen");
}
static int join(void)                                  /* graph thread. 0: they could not be made, which has been said */
{
  u32 t = GetTickCount();
  if (!away) return 1;
  away = 0;
  video_mark();                                        /* on the disk first: should this end the unit, the next start leaves the decoder alone */
  joins++;
  note(JOINED);
  enter();
  int ok = build();
  leave();
  if (ok) LOG("[graph] the filters are there again, after %u ms", GetTickCount() - t);
  return ok;
}
static int cure(const char *who, hr r)                 /* graph thread: they refuse. 1: they will be made anew, on the next whole picture */
{
  if (cures && I.drawn - cured_at >= 300) cures = 0;
  if (cures >= 2 || state == G30_FAILED) return 0;
  cures++; cured_at = I.drawn;
  LOGE("[graph] %s refuses the pictures (%x): new filters, for time %d", who, (unsigned)r, cures);
  hide(); part(); I.fails = 0;
  return 1;
}

/* each round of the graph thread: is the picture wanted, may it be up, and is the display still ours */
static void guard(void)
{
  static u32 looked;
  u32 t = GetTickCount();
  int s = state, m, no = covered;
  if (left_up && !on && t - looked >= 100 && plane_mode() == mode && take(pm, 150)) {
    if (left_up && !on) { plane_hide(mode); LOG("[graph] the display is in its old mode again: what was left of the picture is taken away"); }
    ReleaseMutex(pm);
  }
  if (no) {
    if (on || gate) hide();
    part();
    if (t - looked < 100) return;
    looked = t;
    if (still_covered(no, plane_mode())) return;
  }
  if (!want_w) { if (on || gate) hide(); if (nowhere && started) part(); return; }
  if (on && (want_x != up_x || want_y != up_y || want_w != up_w || want_h != up_h)) hide();
  if (t - looked < 100) return;
  looked = t;
  m = plane_mode();
  if (on) {
    if (m != PLANE_MODE) { LOG("[graph] the display went to mode %d: the picture steps aside", m); aside = 1; hide(); part(); }
    else if (started && s == G30_READY && I.fed - up_fed >= 10 && t - up_at > 6000) fail("pictures go into the decoder and none comes out", 0);
    return;
  }
  if (s != G30_READY && s != G30_PICTURE) return;
  if (m < 0 || m == PLANE_MODE || m == FILM_MODE || (aside && m != mode)) {
    if (waits != m) { waits = m; LOG("[graph] the display is in mode %d, which is another's: the picture waits", m); }
    return;
  }
  waits = -2; aside = 0;
  if (need_key) return;                                /* and the gate stays closed: nothing may reach the renderer before its plane is up */
  if (!join()) return;
  if (quit || state == G30_FAILED || !want_w || covered || need_key) return;     /* that took a while: R may have been chosen again */
  if (shows && plane_mode() != m) { mode = m; aside = 1; part(); return; }
  gate = 1; FENCE();
  show(m);
  if (!want_w || covered) hide();                      /* said while it came up */
}
int graph30_wants_key(void)
{
  u32 t = GetTickCount();
  int s = state;
  if (!want_w || covered || !need_key || waits != -2 || (s != G30_READY && s != G30_PICTURE)) { key_since = 0; return 0; }
  if (!key_since) { key_since = t ? t : 1; return 0; }
  if (t - key_since < (away ? 250u : 1000u) || (key_asked && t - key_asked < 3000)) return 0;
  asks++;
  if (++key_asks > 5) { fail("the phone sends no whole picture", 0); return 0; }
  key_asked = t ? t : 1;
  return 1;
}
void graph30_place(int x, int y, int w, int h)
{
  nowhere = w <= 0 || h <= 0;
  if (nowhere) { want_w = 0; aside = 0; if (went) home = -1; hide(); return; }
  want_w = 0; want_x = x; want_y = y; want_h = h; want_w = w;
  if (qev) SetEvent(qev);
}

static DWORD run(void *unused)
{
  frame *x;
  int fresh = 1;
  u32 bad = 0;
  (void)unused;
  note(JOINED);
  enter();
  if (build()) { leave(); if (state == G30_OPENING) state = G30_READY; LOG("[graph] joined; nothing is started and the display is untouched"); } else leave();
  while (!quit && state != G30_FAILED) {
    guard();
    if (!gate || !lit) { fresh = 1; WaitForSingleObject(qev, 100); continue; }
    if (!started) { pace_anew(); enter(); int k = begin(); leave(); if (!k) break; started = 1; LOG("[graph] the filters run"); continue; }
    if (!take(qm, 1000)) continue;
    if ((x = head)) { head = x->next; if (!head) tail = 0; count--; whole -= !x->more; bytes -= x->n; x->next = 0; }
    ReleaseMutex(qm);
    if (!x) { pace_idle(); WaitForSingleObject(qev, 100); continue; }
    if (fresh && !x->key) { drop(x); need_key = 1; continue; }
    x->first = (u8)fresh; fresh = 0;
    if (!x->more) pace_in(&x->w);                      /* it may come out before the call is over */
    enter(); hr r = M(G.dmem, 6, void *)(G.dmem, x); leave();
    if (r) pace_lost = 1;                              /* one less may come out: which is which is not known any more, until the filters start anew */
    drop(x); I.fed++;
    if (r) bad++; else bad = 0;
    if (r && bad == 1) LOGE("[graph] the decoder refuses a picture: %x", (unsigned)r);
    if ((bad >= 3 && cure("the decoder", r)) || (I.fails >= 3 && cure("the renderer", 0))) { bad = 0; continue; }
    if (bad >= 10) fail("the decoder does not take the pictures", r);
  }
  hide();
  if (left_up && !on && take(pm, 150)) {               /* the phone goes while the camera is up: hidden now if it is over, else left as it is */
    int m = plane_mode();
    if (m >= 0 && m != FILM_MODE && m != PLANE_MODE) plane_hide(m);
    LOG("[graph] the display is in mode %d at the end: what was left of the picture %s", m, left_up ? "stays, the camera has it" : "is taken away");
    ReleaseMutex(pm);
  }
  enter(); down(); leave();
  if (!inside) pace_say();
  if (!on) note(GONE);
  LOG("[graph] the filters are let go: %u pictures went in, %u came out, %u were taken by the renderer; %u whole ones, %u unreadable, queue full %u times, %u in parts",
      I.fed, I.decoded, I.drawn, I.key, I.odd, I.overflow, I.pieces);
  SetEvent(gone);
  return 0;
}

static int close_thread(void)
{
  if (!thread) return 1;
  quit = 1; SetEvent(qev);
  if (WaitForSingleObject(gone, CLOSE_MS)) { fail("one of the unit's filters does not answer", 0); return 0; }
  CloseHandle(thread); thread = 0;
  if (state != G30_FAILED) state = G30_NONE;
  if (!own_events && events_there()) { own_events = 1; LOG("[graph] the decoder's events stay behind in this program: they say nothing from now on"); }
  return 1;
}
static int gcd(int a, int b) { while (b) { int c = a % b; a = b; b = c; } return a; }

int graph30_open(int w, int h, int from, int wide, int pw, int ph)
{
  static int told;
  frame *old;
  int m, g;
  if (ended || !ready() || !take(cm, 200)) return 0;
  hide();
  if ((thread && !close_thread()) || on) { ReleaseMutex(cm); LOGE("[graph] the last try has not let go yet"); return 0; }
  why[0] = 0; state = G30_NONE;
  m = plane_mode();
  LOG("[graph] %dx%d, columns %d to %d, for a place of %dx%d; the display's mode is %d", w, h, from, from + wide, pw, ph, m);
  if (m == PLANE_MODE || m == FILM_MODE) { ReleaseMutex(cm); LOG("[graph] so the car itself has a picture up: its decoder is left alone"); return -1; }
  if (ihu_file_exists(LEFT_OPEN)) { ReleaseMutex(cm); if (!(told & 1)) LOGE("[graph] a program has ended with the decoder open: it is left alone until the unit has restarted"); told |= 1; return -1; }
  if (!own_events && events_there()) { ReleaseMutex(cm); if (!(told & 2)) LOGE("[graph] the decoder's events are there and the car shows no picture: its decoder is at work, or has left them behind. It is left alone while they are there"); told |= 2; return -1; }
  told &= ~2;
  if (plane_state != 1) { fail("the display's library is not as expected", 0); ReleaseMutex(cm); return 0; }
  if (w < 16 || h < 16 || w > 1920 || h > 1088 || from < 0 || wide < 16 || from + wide > w || ((from | wide) & 1) || pw < 16 || ph < 16 || pw > 768 || ph > 1024) {
    fail("a size that cannot be", 0); ReleaseMutex(cm); return 0;
  }
  P.w = w; P.h = h; P.from = from; P.wide = wide;
  P.dw = pw & ~3; P.dh = (P.dw * h / wide) & ~3;       /* as large as fits, in the picture's own shape; the renderer wants multiples of 4 */
  if (P.dh > (ph & ~3)) { P.dh = ph & ~3; P.dw = (P.dh * wide / h) & ~3; }
  g = gcd(P.dw * h, P.dh * wide); P.ax = P.dw * h / g; P.ay = P.dh * wide / g;
  memset(&I, 0, sizeof I); I.sw = cfg_w; I.sh = cfg_h;
  tables();
  gate = lit = quit = started = 0; busy = 0; away = cures = 0; aside = 0; waits = -2; key_since = key_asked = key_asks = 0;
  if (!take(qm, 100)) { fail("the queue is held", 0); ReleaseMutex(cm); return 0; }
  old = take_all(); need_key = 1;
  state = G30_OPENING; FENCE();
  ReleaseMutex(qm);
  drop_list(old);
  rows = P.dh;
  ResetEvent(gone);
  if (!(thread = thread_start("graph", run, 0, 128 * 1024, 251))) { fail("no thread", 0); ReleaseMutex(cm); return 0; }
  for (u32 t = GetTickCount(); state == G30_OPENING && GetTickCount() - t < SLOW_MS; ) Sleep(10);
  m = graph30_state();
  ReleaseMutex(cm);
  if (m == G30_OPENING) fail("the unit's filters do not answer while they are joined", 0);
  return m == G30_READY || m == G30_PICTURE;
}

int graph30_close(void)
{
  int r;
  hide();
  if (!cm) return 1;
  if (!take(cm, 200)) return 0;
  r = close_thread();
  if (r) rows = 0;
  ReleaseMutex(cm);
  return r && hide();
}

void graph30_end(void) { ended = 1; want_w = 0; graph30_close(); }

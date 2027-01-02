/* hud.c - the next turn on the windscreen's head-up display, and beside it in the driver display as the car's own navigation shows it there.
 *
 * Only a file inside the car's DIMManager.exe can do that: hud/helper.c, which says how. Here is all that comes before: the setting, which is
 * off as it comes; whether the car has a head-up display at all; mapping the helper into DIMManager and starting it there, the first time
 * that a phone guides (load_it, and the manual mapper and vtable redirect it uses); and then what is to be seen, in the car's own numbers,
 * in a piece of memory that both see. A car without a head-up display is only asked for it, and nothing else happens.
 *
 * As with guide.c, nothing here can be tried on a PC. So a mark is kept from before the helper is mapped until something has been on the
 * displays for a few seconds (hud.try): after a run that ended in between, and after a fault in the helper or an end of DIMManager, all of
 * this is left alone until the setting is chosen anew. */
#include "unit.h"
#include "round.h"
#include "../hud/wire.h"
#include "../hud/cars.h"

static volatile int hold, closing, state;                     /* state 0: not begun, 1: the thread runs, 2: it has given up in this run */
static hud_share *share;

static void marker(wchar_t *w) { wsprintfW(w, L"%shud.try", g_data); }
static void mark(int on)
{
  wchar_t w[320];
  marker(w);
  if (!on) { DeleteFileW(w); return; }
  log_flush();
  HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | 0x80000000u, 0);      /* written through, as in guide.c */
  if (f != INVALID_HANDLE_VALUE) { FlushFileBuffers(f); CloseHandle(f); }
}
void hud_check(void)                                   /* at the start, as guide_check */
{
  wchar_t w[320];
  marker(w);
  if (!ihu_file_exists(w)) return;
  hold = 1;
  LOGE("[hud] the last run ended badly with the head-up display: it is left alone until the setting is chosen anew");
}
void hud_dare(void) { if (hold) { mark(0); hold = 0; } }

/* ---- a turn in the car's numbers: what DIMManager's own tables make of them is an arrow of the car's. 0: there is no arrow, only words ---- */
static int hud_sign(hud_turn *t, int sign, int angle)
{
  int right = 0;
  t->symbol = 1; t->direction = t->keep_left = 0; t->link = 19; t->plot = 1; t->route = 0;
  switch (sign) {
  case AA_SIGN_STRAIGHT: break;
  case AA_SIGN_SLIGHT_LEFT: t->direction = 7; break;
  case AA_SIGN_SLIGHT_RIGHT: t->direction = 1; break;
  case AA_SIGN_LEFT: t->direction = 6; break;
  case AA_SIGN_RIGHT: t->direction = 2; break;
  case AA_SIGN_SHARP_LEFT: t->direction = 5; break;
  case AA_SIGN_SHARP_RIGHT: t->direction = 3; break;
  case AA_SIGN_U_RIGHT: right = 1; /* fall through */
  case AA_SIGN_U_LEFT: t->symbol = 2; t->keep_left = right; return 1;
  case AA_SIGN_FORK_LEFT: t->symbol = 4; t->plot = 20; t->direction = 7; break;
  case AA_SIGN_FORK_RIGHT: t->symbol = 4; t->plot = 20; t->direction = 1; break;
  case AA_SIGN_FERRY: t->symbol = 256; break;
  case AA_SIGN_THERE: t->symbol = 64; t->link = 1; break;
  case AA_SIGN_ROUND_LEFT: case AA_SIGN_ROUND_RIGHT: {
    int b = round_bearing(sign == AA_SIGN_ROUND_LEFT, angle);      /* clockwise from straight on */
    if (b < 0) return 0;
    t->symbol = 16; t->plot = 12; t->keep_left = sign == AA_SIGN_ROUND_LEFT;
    t->direction = (2 * b + 45) / 90 % 8; t->route = (b + 15) / 30 % 12;
    return 1; }
  default: return 0;                                   /* the phone does not say which: a wrong arrow is worse than none */
  }
  t->route = t->direction * 2;
  return 1;
}

/* The lanes, see AA_EV_LANES. None at all if one of them is not understood, or if there may be more than came */
static int read_lanes(hud_turn *t, const char *s)      /* 0: not lanes that the car can draw */
{
  static const u8 bit[10] = { 0, 1, 128, 2, 64, 4, 32, 8, 16, 16 };      /* of LaneShape: straight on, slight left and right, left, right, sharp left, right, back to the left, to the right */
  int n = 0, back = 0;
  if (!*s) return 0;
  for (; ; s++) {
    if (!*s || *s == ' ') {
      if (!t->open[n] || t->take[n] & (t->take[n] - 1)) return 0;      /* no arrow, or two to follow */
      n++;
      if (!*s) break;
      if (n >= HUD_LANES - 1) return 0;
      continue;
    }
    int follow = *s >= 'A', shape = follow ? *s - 'A' : *s - '0';
    if (shape < 1 || shape > 9) return 0;
    t->open[n] |= bit[shape];
    if (follow) { t->take[n] |= bit[shape]; t->best[n] = 1; }
    if (shape >= 8) back |= shape - 7;
  }
  if (back == 3) return 0;
  t->lanes_left = back == 2;
  t->lanes = n;
  return 1;
}

static void no_lanes(hud_turn *t)
{
  t->lanes = t->lanes_left = 0;
  memset(t->open, 0, sizeof t->open); memset(t->take, 0, sizeof t->take); memset(t->best, 0, sizeof t->best);
}

static void hud_lanes(hud_turn *t, const char *s)
{
  no_lanes(t);
  if (!read_lanes(t, s)) no_lanes(t);
}

static void wide(wchar_t *to, int cap, const char *s)
{
  static wchar_t w[400];
  int n = MultiByteToWideChar(65001, 0, s, -1, w, 400), i = 0;
  if (n > 0) for (; w[i] && i < cap - 1; i++) to[i] = w[i];
  for (; i < cap; i++) to[i] = 0;
}

static void turn_of(hud_turn *t, const ui_state *u)
{
  static hud_turn was;
  static u32 number;
  static char s[400];
  memset(t, 0, sizeof *t);
  t->active = g_set.hud_guidance && !closing && u->stage == AA_RUNNING && u->guiding;
  if (!t->active) return;
  t->arrow = hud_sign(t, u->sign, u->exit_angle);
  if (!t->arrow) t->symbol = t->direction = t->keep_left = t->link = t->plot = t->route = 0;
  hud_lanes(t, t->arrow ? u->lanes : "");
  t->turn = number;
  const char *word = u->sign == AA_SIGN_ROUND_LEFT || u->sign == AA_SIGN_ROUND_RIGHT ? "Roundabout" : u->sign == AA_SIGN_MERGE ? "Merge" : "";
  int w = fmt(s, sizeof s, "%s", word[0] ? tr(word) : "");
  if (word[0] && u->exit > 0) { w += fmt(s + w, (int)sizeof s - w, ", "); fmt(s + w, (int)sizeof s - w, tr("exit %d"), u->exit); }
  wide(t->label, 32, s);
  wide(t->far, 32, u->distance);
  wide(t->road, 64, u->turn);
  int o = (int)strlen(s);
  fmt(s + o, (int)sizeof s - o, "%s%s%s%s", o && u->distance[0] ? " " : "", u->distance, (o || u->distance[0]) && u->turn[0] ? " " : "", u->turn);
  wide(t->line, 128, s);
  if (!number || memcmp(&t->arrow, &was.arrow, offsetof(hud_turn, label) - offsetof(hud_turn, arrow))) { number++; t->turn = number; memcpy(&was, t, sizeof was); }
}

static void tell(const hud_turn *t)
{
  static hud_turn told;
  if (memcmp(&told, t, sizeof told)) {
    u32 q = share->seq | 1;
    __atomic_store_n(&share->seq, q, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    memcpy(&share->turn, t, sizeof *t);
    __atomic_store_n(&share->seq, q + 1, __ATOMIC_RELEASE);
    memcpy(&told, t, sizeof told);
  }
  __atomic_store_n(&share->app_beat, share->app_beat + 1, __ATOMIC_RELEASE);
}

/* ---- the car ---- */
static int fitted(void)                                /* what the car's settings say, as DIMManager asks them: 2, 4 and 5 are head-up displays, 0 none, or not known yet */
{
  static u32 room[64];                                 /* an APS_SystemSetting has 108 bytes */
  static void *(*make)(void *);
  static unsigned char (*ask)(void *);
  static void (*drop)(void *);
  static int looked;
  if (!looked) {
    looked = 1;
    HANDLE as = dll_load("AppSettingLib.dll");
    make = dll_function(as, "??0APS_SystemSetting@@QAA@XZ");
    ask = dll_function(as, "?GetHeadUpDisplay@APS_SharedMemoryCarConfigGetter@@QAAEXZ");
    drop = dll_function(as, "??1APS_SystemSetting@@UAA@XZ");
  }
  if (!make || !ask || !drop) return 0;
  make(room); int k = ask(room) & 0xFF; drop(room);
  return k;
}

static int alive(void)                                 /* 1: a helper runs in DIMManager */
{
  u32 b = share->beat;
  if (!b) return 0;
  for (int i = 0; i < 10; i++) { Sleep(200); if (share->beat != b) return 1; }
  return 0;
}

/* ================= the DIMManager injector: manual-map the helper + redirect a vtable pointer =================
 * The shipping way, CeLoadLibraryInProcess, maps the DLL but never runs its DllMain on this car, so the
 * helper's code never started. DIMManager's code is read-only (XIP), so it cannot be patched either. What
 * works, and is proven on the road, is this: manually map the helper into DIMManager (VirtualAllocEx + copy
 * + relocate + bind its coredll imports), then build a verbatim copy of a live heap object's vtable with
 * every code slot replaced by a small ARM trampoline into the helper's kick(), and swap the object's vtable
 * POINTER - a writable heap word - to the copy. DIMManager calls that object's virtual methods constantly,
 * so the next call runs kick once (which starts the worker) and then tail-calls the real method. All writes
 * land in fresh memory or that one pointer; DIMManager's own code is never touched. coredll is a shared DLL
 * at the same address in every process, so the helper's imports (coredll only) bind via our own resolver. */
typedef HANDLE (*fn_open)(DWORD, BOOL, DWORD);
typedef BOOL (*fn_rpm)(HANDLE, void *, void *, u32, u32 *);
typedef BOOL (*fn_wpm)(HANDLE, void *, const void *, u32, u32 *);
typedef BOOL (*fn_fic)(HANDLE, const void *, u32);
typedef void *(*fn_vax)(HANDLE, void *, u32, u32, u32);

static u32 rd32(const u8 *p, u32 o) { u32 v; memcpy(&v, p + o, 4); return v; }
static u16 rd16(const u8 *p, u32 o) { u16 v; memcpy(&v, p + o, 2); return v; }
static void wr32(u8 *p, u32 o, u32 v) { memcpy(p + o, &v, 4); }

/* which build is DIMManager? NOT by its PE header - the header page (0x10000..0x11000) is not readable even
 * across the process on this CE, only its code and data above it are. So we tell the builds apart the way the
 * research tile proved works: walk each build's service -> window object -> its vtable, and see whose known
 * window vtable it is. Those addresses sit well above the header and read fine cross-process. -1: neither. */
static int identify_car(fn_rpm rpm, HANDLE proc)
{
  for (int ci = 0; ci < 2; ci++) {
    const program *c = &programs[ci];
    u32 service = 0, window = 0, wvt = 0, got = 0;
    if (!rpm(proc, (void *)(size_t)c->service, &service, 4, &got) || got != 4 || !service || (service & 3)) continue;
    if (!rpm(proc, (void *)(size_t)(service + HUD_WINDOW_OFF), &window, 4, &got) || got != 4 || !window || (window & 3)) continue;
    if (!rpm(proc, (void *)(size_t)window, &wvt, 4, &got) || got != 4) continue;
    if (wvt == c->window_table) return ci;
  }
  LOGE("[hud] DIMManager is neither of the two builds that were read (no known window vtable): nothing is shown");
  return -1;
}

/* The addresses are only right in the very two programs that were read, and a window's table at the same place does not say that the rest is.
 * So their whole code is summed, from outside, as inside DIMManager the reading itself ended it. 0: it is another program. What cannot be read
 * is no answer: then the tables have to do. */
static int same_code(fn_rpm rpm, HANDLE proc, const program *c)
{
  static u32 table[256], some[1024];
  if (!table[1]) for (u32 i = 0; i < 256; i++) { u32 v = i; for (int k = 0; k < 8; k++) v = v & 1 ? v >> 1 ^ 0xEDB88320u : v >> 1; table[i] = v; }
  u32 s = 0xFFFFFFFFu;
  for (u32 at = 0; at < c->code_size; ) {
    u32 n = c->code_size - at < sizeof some ? c->code_size - at : (u32)sizeof some, got = 0;
    if (!rpm(proc, (void *)(size_t)(HUD_CODE_LO + at), some, n, &got) || got != n) { LOG("[hud] DIMManager's code cannot be read at %x: only its tables are known to be right", HUD_CODE_LO + at); return 1; }
    for (u32 i = 0; i < n; i++) s = s >> 8 ^ table[(s ^ ((const u8 *)some)[i]) & 255];
    at += n;
  }
  if (~s != c->code_sum) { LOGE("[hud] DIMManager's code is not what was read (%x): nothing is touched", ~s); return 0; }
  return 1;
}

static int coredll_shared(fn_rpm rpm, HANDLE proc)     /* is coredll at the same address in `proc` as in us? */
{
  const u8 *ref = dll_function(dll_load("coredll.dll"), "ReadProcessMemory");
  if (!ref) return 0;
  u8 mine[16], theirs[16]; u32 got = 0;
  memcpy(mine, ref, 16);
  if (!rpm(proc, (void *)ref, theirs, 16, &got) || got != 16) return 0;
  for (int i = 0; i < 16; i++) if (mine[i] != theirs[i]) return 0;
  return 1;
}

/* manually map file image `f` (len n) into `proc`; returns kick's absolute address (Thumb bit set) or 0.
 * Writes ONLY to freshly allocated memory in the target. */
static u32 manual_map(HANDLE proc, const u8 *f, u32 n, u32 *base_out)
{
  HANDLE core = dll_load("coredll.dll");
  fn_vax vax = dll_function(core, "VirtualAllocEx");
  fn_wpm wpm = dll_function(core, "WriteProcessMemory");
  fn_fic fic = dll_function(core, "FlushInstructionCache");
  void *(*lalloc)(u32, u32) = dll_function(core, "LocalAlloc");
  void *(*lfree)(void *) = dll_function(core, "LocalFree");
  if (!vax || !wpm || !fic || !lalloc) { LOGE("[hud] coredll lacks VirtualAllocEx/WriteProcessMemory/FlushInstructionCache/LocalAlloc"); return 0; }
  if (n < 0x40) return 0;
  u32 nt = rd32(f, 0x3c);
  if (nt + 0x100 > n || rd32(f, nt) != 0x00004550u) { LOGE("[hud] the helper is not a PE"); return 0; }
  u16 nsec = rd16(f, nt + 6), opt = rd16(f, nt + 0x14);
  u32 oh = nt + 0x18;
  u32 imgBase = rd32(f, oh + 0x1c), sizeImg = rd32(f, oh + 0x38), sizeHdr = rd32(f, oh + 0x3c);
  u32 entryRVA = rd32(f, oh + 0x10), impVA = rd32(f, oh + 0x68);     /* kick is the entry point (no export table) */
  u32 relVA = rd32(f, oh + 0x60 + 5 * 8), relSz = rd32(f, oh + 0x60 + 5 * 8 + 4);
  if (!sizeImg || sizeImg > 0x400000) { LOGE("[hud] the helper has an implausible SizeOfImage %x", sizeImg); return 0; }
  u8 *img = lalloc(0x40 /* LPTR */, sizeImg);
  if (!img) return 0;
  memset(img, 0, sizeImg);
  memcpy(img, f, sizeHdr <= n ? sizeHdr : n);
  u32 sh = oh + opt;
  for (u16 i = 0; i < nsec; i++) { u32 s = sh + i * 0x28, va = rd32(f, s + 0xc), rs = rd32(f, s + 0x10), po = rd32(f, s + 0x14); if (va + rs <= sizeImg && po + rs <= n) memcpy(img + va, f + po, rs); }

  void *B = vax(proc, (void *)(size_t)imgBase, sizeImg, 0x3000 /* COMMIT|RESERVE */, 0x40 /* RWX */);
  u32 base = (u32)(size_t)B;
  if (!base) { B = vax(proc, 0, sizeImg, 0x3000, 0x40); base = (u32)(size_t)B; }
  if (!base) { if (lfree) lfree(img); LOGE("[hud] VirtualAllocEx in DIMManager failed, error %u", GetLastError()); return 0; }
  u32 delta = base - imgBase;

  if (delta && relVA && relSz) {                       /* apply base relocations on our copy before it is written */
    u32 p = relVA, end = relVA + relSz;
    while (p + 8 <= end && p + 8 <= sizeImg) {
      u32 pageRVA = rd32(img, p), blk = rd32(img, p + 4);
      if (blk < 8 || p + blk > end) break;
      u32 cnt = (blk - 8) / 2;
      for (u32 j = 0; j < cnt; j++) { u16 e = rd16(img, p + 8 + j * 2); if ((e >> 12) == 3) { u32 ra = pageRVA + (e & 0xfff); if (ra + 4 <= sizeImg) wr32(img, ra, rd32(img, ra) + delta); } }
      p += blk;
    }
  }
  int unbound = 0;
  if (impVA) {                                         /* bind the import table (coredll, shared) */
    u32 d = impVA;
    while (d + 0x14 <= sizeImg) {
      u32 oft = rd32(img, d), nameRVA = rd32(img, d + 0xc), ft = rd32(img, d + 0x10);
      if (!nameRVA && !ft && !oft) break;
      HANDLE h = dll_load((const char *)(img + nameRVA));
      u32 thunks = oft ? oft : ft;
      for (u32 k = 0; thunks + k + 4 <= sizeImg; k += 4) {
        u32 t = rd32(img, thunks + k); if (!t) break;
        void *fn = (t & 0x80000000u) ? 0 : dll_function(h, (const char *)(img + (t & 0x7fffffff) + 2));
        if (!fn) unbound++;                            /* a call to nowhere would end DIMManager */
        if (ft + k + 4 <= sizeImg) wr32(img, ft + k, (u32)(size_t)fn);
      }
      d += 0x14;
    }
  }
  /* kick's address is the entry stub's literal word (hud_arm_entry's `.word kick`, at entry+0x14), now
   * relocated in our copy to kick's absolute address with the Thumb bit. Read it before the copy is freed. */
  u32 kaddr = entryRVA ? (rd32(img, (entryRVA & ~1u) + 0x14) | 1u) : 0;
  u32 got = 0;
  if (unbound) { if (lfree) lfree(img); LOGE("[hud] %d of the helper's functions are not in this unit's coredll: nothing is changed", unbound); return 0; }
  int ok = wpm(proc, B, img, sizeImg, &got) && got == sizeImg;
  if (ok) fic(proc, B, sizeImg);
  if (lfree) lfree(img);
  if (!ok) { LOGE("[hud] writing the helper into DIMManager failed, error %u (%u/%u)", GetLastError(), got, sizeImg); return 0; }
  if (base_out) *base_out = base;
  return kaddr;
}

/* build a verbatim copy of the EventHandler's vtable with every code slot a trampoline into kick, and swap
 * the object's vtable pointer to it. Gated throughout: if an anchor is wrong, abort writing nothing. */
static int route1_vswap(HANDLE proc, const u8 *filebuf, u32 filelen, int ci)
{
  HANDLE core = dll_load("coredll.dll");
  fn_rpm rpm = dll_function(core, "ReadProcessMemory");
  fn_wpm wpm = dll_function(core, "WriteProcessMemory");
  fn_fic fic = dll_function(core, "FlushInstructionCache");
  fn_vax vax = dll_function(core, "VirtualAllocEx");
  void *(*lalloc)(u32, u32) = dll_function(core, "LocalAlloc");
  void *(*lfree)(void *) = dll_function(core, "LocalFree");
  if (!rpm || !wpm || !fic || !vax || !lalloc) { LOGE("[hud] coredll lacks a cross-process call needed to redirect"); return 0; }
  if (!coredll_shared(rpm, proc)) { LOGE("[hud] coredll is not shared at the same address: the import bind would be unsafe, nothing written"); return 0; }

  const program *car = &programs[ci];
  u32 code_lo = HUD_CODE_LO, code_hi = HUD_CODE_LO + car->code_size;

  u32 service = 0, window = 0, wvt = 0, h = 0, hvt = 0, got = 0;    /* walk service -> window -> EventHandler */
  if (!rpm(proc, (void *)(size_t)car->service, &service, 4, &got) || got != 4 || !service || (service & 3)) { LOGE("[hud] the service object looks wrong (%x), nothing written", service); return 0; }
  rpm(proc, (void *)(size_t)(service + HUD_WINDOW_OFF), &window, 4, &got);
  if (!window || (window & 3)) { LOGE("[hud] the window object looks wrong (%x), nothing written", window); return 0; }
  rpm(proc, (void *)(size_t)window, &wvt, 4, &got);
  if (wvt != car->window_table) { LOGE("[hud] the window vtable is %x, not this build's %x: wrong car or base, nothing written", wvt, car->window_table); return 0; }
  rpm(proc, (void *)(size_t)(window + HUD_HANDLER_OFF), &h, 4, &got);
  if (!h || (h & 3)) { LOGE("[hud] the EventHandler object looks wrong (%x), nothing written", h); return 0; }
  rpm(proc, (void *)(size_t)h, &hvt, 4, &got);           /* the window vtable above is the anchor; here just reject a plainly broken pointer (hvt is this build's table when fresh, or our own copy if already hooked) */
  if (!hvt || (hvt & 3)) { LOGE("[hud] the EventHandler's vtable pointer looks wrong (%x), nothing written", hvt); return 0; }

  u32 real[128], nslot = 0;                            /* read the real vtable until its 0xffffffff terminator */
  for (; nslot < 128; nslot++) {
    if (!rpm(proc, (void *)(size_t)(car->handler_table + nslot * 4), &real[nslot], 4, &got) || got != 4) { LOGE("[hud] could not read the EventHandler vtable, nothing written"); return 0; }
    if (real[nslot] == 0xFFFFFFFFu) break;
  }
  if (nslot == 0 || nslot >= 128) { LOGE("[hud] the EventHandler vtable has no end in 128 slots, nothing written"); return 0; }
  /* another table than the known one is only ours from before, whose helper never came to life: all that is not code is the same in it. Any
   * other object would have its calls sent to the wrong functions */
  if (hvt != car->handler_table) for (u32 i = 0; i < nslot; i++) {
    u32 v = 0;
    if ((real[i] < code_lo || real[i] >= code_hi) && (!rpm(proc, (void *)(size_t)(hvt + i * 4), &v, 4, &got) || got != 4 || v != real[i])) { LOGE("[hud] the EventHandler's vtable is %x, neither this build's nor a copy of it: nothing written", hvt); return 0; }
  }

  u32 base = 0, kaddr = manual_map(proc, filebuf, filelen, &base);
  if (kaddr < 0x10000 || (kaddr >> 16) == 0 || kaddr >= 0x80000000u || !(kaddr & 1u)) { LOGE("[hud] kick was not mapped or resolved (%x), nothing written", kaddr); return 0; }

  u32 rtti = 0; rpm(proc, (void *)(size_t)(car->handler_table - 4), &rtti, 4, &got);

  u32 tbase = 4 + nslot * 4, ncode = 0;
  for (u32 i = 0; i < nslot; i++) if (real[i] >= code_lo && real[i] < code_hi) ncode++;
  u32 rsize = tbase + ncode * 0x20, region = (rsize + 0xfffu) & ~0xfffu;
  void *RB = vax(proc, 0, region, 0x3000, 0x40);
  u32 rbase = (u32)(size_t)RB;
  if (!rbase) { LOGE("[hud] VirtualAllocEx for the vtable copy failed, error %u", GetLastError()); return 0; }
  u8 *reg = lalloc(0x40, region);
  if (!reg) { LOGE("[hud] LocalAlloc for the vtable copy failed"); return 0; }
  memset(reg, 0, region);
  wr32(reg, 0, rtti);                                  /* reg[0] = vtable[-1]; the fake vtable pointer is rbase+4 */
  u32 tcount = 0;
  for (u32 i = 0; i < nslot; i++) {
    u32 v = real[i];
    if (v >= code_lo && v < code_hi) {
      u32 trva = tbase + tcount * 0x20, tabs = rbase + trva;
      wr32(reg, trva + 0x00, 0xe92d400fu);             /* push {r0-r3,lr}            */
      wr32(reg, trva + 0x04, 0xe59fc00cu);             /* ldr  r12,[pc,#0x0c] (kick) */
      wr32(reg, trva + 0x08, 0xe12fff3cu);             /* blx  r12                   */
      wr32(reg, trva + 0x0c, 0xe8bd400fu);             /* pop  {r0-r3,lr}            */
      wr32(reg, trva + 0x10, 0xe59fc004u);             /* ldr  r12,[pc,#0x04] (orig) */
      wr32(reg, trva + 0x14, 0xe12fff1cu);             /* bx   r12 (tail-call)       */
      wr32(reg, trva + 0x18, kaddr);                   /* literal: kick | 1 (Thumb)  */
      wr32(reg, trva + 0x1c, v);                       /* literal: original method   */
      wr32(reg, 4 + i * 4, tabs);                      /* fake slot -> trampoline (ARM, even) */
      tcount++;
    } else {
      wr32(reg, 4 + i * 4, v);                         /* verbatim: null / data slots */
    }
  }
  got = 0;
  int ok = wpm(proc, RB, reg, rsize, &got) && got == rsize;
  if (ok) fic(proc, RB, rsize);
  if (lfree) lfree(reg);
  if (!ok) { LOGE("[hud] writing the vtable copy failed, error %u (%u/%u): the handler was NOT swapped", GetLastError(), got, rsize); return 0; }

  u32 fake = rbase + 4;                                /* tell the worker to accept the hooked vtable, THEN swap the pointer (writable heap) */
  share->fake_vt = fake;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  got = 0;
  if (!wpm(proc, (void *)(size_t)h, &fake, 4, &got) || got != 4) { LOGE("[hud] swapping the EventHandler vtable pointer at %x failed, error %u: nothing took effect", h, GetLastError()); share->fake_vt = 0; return 0; }
  share->hooked_at = h;
  share->route1 = 2;
  LOG("[hud] the helper is at %x (kick %x); the EventHandler %x runs through our %u-slot vtable copy, %u trampolines", base, kaddr, h, nslot, tcount);
  return 1;
}

/* Firing kick the first time: once the vtable pointer is swapped, kick runs when DIMManager next calls a
 * virtual method on the hooked EventHandler. It does so constantly once something drives the DIM, but on a
 * quiet cold start it may not within the ten seconds the app waits - so we nudge it ourselves, exactly as the
 * research tile did: write one turn record into DIMManager's own HMI queue (UI_FUNCDB_QUEUE_FUNCTION_14) and
 * fire its wake event. DIMManager's server thread then dispatches it, calls the EventHandler, hits a
 * trampoline and runs kick - on its own thread, as intended. The handshake is a good citizen: mutex-guarded,
 * written only when the queue is idle (syncWord 0), and the syncWord is restored if the server never consumes
 * it. The record is the tile's canned "Calculating..." area; the worker, once started, draws the real turn
 * over it within a moment. */
static const wchar_t HUD_Q_NAME[] = L"UI_FUNCDB_QUEUE_FUNCTION_14";
static const wchar_t HUD_Q_SYNC[] = L"UI_FUNCDB_QUEUE_SYNC_FUNCTION_14";
static const wchar_t HUD_Q_WAIT[] = L"UI_FUNCDB_SERVER_FUNCWAIT_14";
static const wchar_t *const HUD_Q_WAKE[] = { L"EVHANDLER_EVNAME_DIMMANAGER.EXE", L"EVHANDLER_EVNAME_DIMManager.exe", L"EVHANDLER_EVNAME_DIMManager" };
#define HUD_NQWAKE (int)(sizeof HUD_Q_WAKE / sizeof HUD_Q_WAKE[0])
static const u32 hud_tbt_replay[] = {
  0x000E0004, 0x16A416F0, 0x00000001, 0x00000001, 0x0000000A, 0x16A45A00, 0x00000001, 0x00000002,
  0x00000003, 0x00000004, 0x00000005, 0x00000006, 0x00000007, 0x00000008, 0x00000009, 0x0000000A,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000001,
  0x00000001, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000000, 0x00000000,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
  0x00000000, 0x00000001, 0x00000001, 0x00000001, 0x00000001, 0x00000001, 0x00000001, 0x00000001,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000001,
  0x00000001, 0x00000001, 0x00000001, 0x00000001, 0x00000001, 0x00000001, 0x00000001, 0x00000001,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000C,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x0000000C,
  0x00610043, 0x0063006C, 0x006C0075, 0x00740061, 0x006E0069, 0x20260067, 0x00000000, 0x00000000,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
  0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0xFFFFFFFF,
  0x00000000,
};
#define HUD_TBT_WORDS (u32)(sizeof hud_tbt_replay / sizeof hud_tbt_replay[0])
static u32 qrd(volatile u8 *b, u32 o) { return *(volatile u32 *)(b + o); }
static void qwr(volatile u8 *b, u32 o, u32 v) { *(volatile u32 *)(b + o) = v; }

static int have(HANDLE mutex) { DWORD r = WaitForSingleObject(mutex, 2000); return r == 0 || r == 0x80; }      /* 0x80: who had it has ended; it is ours all the same, and must be given back */
static int trig_once(void)                             /* 1 if DIMManager dispatched it (kick ran) */
{
  HANDLE hmap = CreateFileMappingW((HANDLE)(size_t)-1, 0, 4 /* PAGE_READWRITE */, 0, 0x10410, HUD_Q_NAME);
  DWORD e = GetLastError();
  if (!hmap || e != 183 /* ERROR_ALREADY_EXISTS */) { LOGE("[hud] DIMManager's turn queue is not there (error %u): kick was not nudged, it will start on the car's own next event", e); if (hmap) CloseHandle(hmap); return 0; }
  volatile u8 *b = (volatile u8 *)MapViewOfFile(hmap, 6 /* read and write */, 0, 0, 0x10410);
  if (!b) { LOGE("[hud] cannot map DIMManager's turn queue, error %u", GetLastError()); CloseHandle(hmap); return 0; }
  HANDLE mtx = CreateMutexW(0, 0, HUD_Q_SYNC), fw = CreateEventW(0, 0, 0, HUD_Q_WAIT), wake[HUD_NQWAKE];
  int ex[HUD_NQWAKE], nex = 0, consumed = 0;
  for (int i = 0; i < HUD_NQWAKE; i++) { wake[i] = CreateEventW(0, 0, 0, HUD_Q_WAKE[i]); ex[i] = (wake[i] && GetLastError() == 183) ? 1 : 0; if (ex[i]) nex++; }
  if (!mtx || !fw) LOGE("[hud] the turn queue's mutex/flip event did not open, error %u", GetLastError());
  else if (!nex) LOGE("[hud] DIMManager's wake event does not exist; it would not pick up a turn");
  else if (!have(mtx)) LOGE("[hud] could not take the turn-queue mutex in 2 s");
  else {
    u32 sw = qrd(b, 0x10);
    if (sw != 0) { LOG("[hud] a turn is already pending in the queue (sync %u); leaving it, kick will fire on it", sw); ReleaseMutex(mtx); consumed = 1; }
    else {
      for (u32 i = 0; i < HUD_TBT_WORDS; i++) qwr(b, 0x14 + i * 4, hud_tbt_replay[i]);
      qwr(b, 0x08, HUD_TBT_WORDS * 4); qwr(b, 0x0C, 0); qwr(b, 0x10, 1);
      int fired = 0; for (int i = 0; i < HUD_NQWAKE; i++) if (ex[i] && wake[i]) { SetEvent(wake[i]); fired++; }
      ReleaseMutex(mtx);
      int released = 0, first2 = -1;
      for (int i = 0; i < 1000; i++) {
        sw = qrd(b, 0x10);
        if (sw == 0) { consumed = 1; break; }            /* server dispatched it: kick ran on its thread */
        if (sw == 4 && !released) { if (have(mtx)) { if (qrd(b, 0x10) == 4) qwr(b, 0x10, 0); ReleaseMutex(mtx); } if (fw) SetEvent(fw); released = 1; consumed = 1; }
        else if (sw == 2) { if (first2 < 0) first2 = i; else if (i - first2 > 200 && !released) { if (have(mtx)) { if (qrd(b, 0x10) != 0) qwr(b, 0x10, 0); ReleaseMutex(mtx); } if (fw) SetEvent(fw); released = 1; consumed = 1; } }
        else if (sw == 1 && i >= 200) { if (have(mtx)) { if (qrd(b, 0x10) == 1) qwr(b, 0x10, 0); ReleaseMutex(mtx); } break; }
        Sleep(5);
      }
      if (!consumed && qrd(b, 0x10) != 0) { if (have(mtx)) { qwr(b, 0x10, 0); ReleaseMutex(mtx); } }
      LOG("[hud] nudged DIMManager's turn queue to start the helper (fired %d, %s)", fired, consumed ? "dispatched" : "not confirmed in 5 s");
    }
  }
  for (int i = 0; i < HUD_NQWAKE; i++) if (wake[i]) CloseHandle(wake[i]);
  if (fw) CloseHandle(fw);
  if (mtx) CloseHandle(mtx);
  UnmapViewOfFile((void *)b);
  CloseHandle(hmap);
  return consumed;
}

static int load_it(void)
{
  DWORD n = 0;
  HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, 4 /* PAGE_READWRITE */, 0, HUD_SHARE_SIZE, HUD_SHARE);
  share = map ? MapViewOfFile(map, 6 /* read and write */, 0, 0, 0) : 0;
  if (!share) { LOGE("[hud] no memory to share, error %u", GetLastError()); return 0; }
  if (share->magic == HUD_MAGIC && alive()) {          /* from an earlier run of the app */
    if (share->helper != HUD_HELPER) { LOGE("[hud] the helper of another version (%u) is in the car's DIMManager until the unit restarts: nothing is shown before that", share->helper); return 0; }
    LOG("[hud] the helper is there already, state %u", share->state);
    return 1;
  }
  u32 id = car_process_id("DIMManager.exe");
  if (!id) { LOG("[hud] the car's DIMManager is not found: nothing is shown"); return 0; }
  HANDLE core = dll_load("coredll.dll");
  fn_open open = dll_function(core, "OpenProcess");
  fn_rpm rpm = dll_function(core, "ReadProcessMemory");
  if (!open || !rpm) return 0;
  wchar_t from[320];
  wsprintfW(from, L"%sAAProdigyHud.dll", g_app);        /* mapped straight from the app's own copy, no file left in \Temp */
  u8 *a = ihu_read_file(from, &n);
  if (!a) { LOGE("[hud] the helper AAProdigyHud.dll is not there"); return 0; }
  HANDLE process = open(0x1F0FFF /* PROCESS_ALL_ACCESS */, 0, id);
  if (!process) { LOGE("[hud] DIMManager cannot be opened, error %u", GetLastError()); ihu_free(a); return 0; }
  int ci = identify_car(rpm, process);
  if (ci < 0 || !same_code(rpm, process, &programs[ci])) { CloseHandle(process); ihu_free(a); return 0; }
  memset(share, 0, sizeof *share);
  share->helper = HUD_HELPER;
  share->car_index = (u32)ci;
  __atomic_store_n(&share->magic, HUD_MAGIC, __ATOMIC_RELEASE);
  LOG("[hud] DIMManager (%x) is an IHU %s; mapping the helper and redirecting its EventHandler", id, ci == 0 ? "3.2" : "3.0");
  mark(1);
  int ok = route1_vswap(process, a, n, ci);
  CloseHandle(process);
  ihu_free(a);
  if (!ok) { mark(0); return 0; }
  if (ci == 0) trig_once();                            /* fire kick now rather than wait for the car's own next event. The record is one of a 3.2: a 3.0's queue has not been read, so there it waits */
  return 1;
}

static void leave(int badly)                           /* badly: not again before the setting is chosen anew */
{
  static hud_turn none;
  if (share) tell(&none);
  mark(badly);
  if (badly) hold = 1;
  __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
}

static DWORD hud_thread(void *unused)
{
  static const char *const whys[] = { "?", "that is another DIMManager than the two that were read", "its code is not what was read", "the car's libraries are not all there", "a fault could not be caught", "its objects are not as they were read", "its events do not come through" };
  static ui_state u;
  static hud_turn t;
  int kind = -1, loaded = 0;
  u32 before = 0, beat = 0, still = 0, since = 0, shown = 0, good = 0;
  (void)unused;
  for (u32 i = 0; ; i++, Sleep(200)) {
    session_ui(&u);
    if (!loaded) {
      if (!g_set.hud_guidance || u.stage != AA_RUNNING || !u.guiding || i % 10) continue;
      int k = fitted();
      if (k != kind) { kind = k; LOG("[hud] the car says head-up display %d%s", k, k == 2 || k == 4 || k == 5 ? "" : ": it has none, and nothing is touched"); }
      if (k != 2 && k != 4 && k != 5) continue;
      if (!load_it()) { leave(0); return 0; }
      loaded = 1; since = GetTickCount(); beat = share->beat;
    }
    turn_of(&t, &u);
    tell(&t);
    u32 s = share->state, now = GetTickCount();
    if (s != before) {
      before = s;
      if (s == HUD_READY) LOG("[hud] the helper works, on DIMManager's own thread");
    }
    if (s == HUD_REFUSED) { LOG("[hud] the helper leaves it alone: %s", whys[share->why < sizeof whys / sizeof *whys ? share->why : 0]); leave(0); return 0; }
    if (s == HUD_FAULT) { LOGE("[hud] a fault in the helper, caught: %x at %x. It does nothing more", share->fault, share->fault_at); leave(1); return 0; }
    if (share->beat != beat) { beat = share->beat; still = 0; }
    else if (++still >= 50) { LOGE("[hud] nothing is heard of the helper for 10 s: DIMManager has ended or hangs"); leave(1); return 0; }
    if (s < HUD_READY && now - since > 30000) { LOG("[hud] DIMManager was not ready for it in 30 s"); leave(0); return 0; }
    if (share->shown != shown) { shown = share->shown; LOG("[hud] on the displays: %s (kind %u, driver display %u, %u signs drawn)", shown == 2 ? "the turn with its arrow" : shown ? "the turn in words" : "nothing of ours", share->hud, share->dim, share->pictures); }
    if (shown && !good) good = now | 1;
    if (good > 1 && now - good > 5000) { good = 1; mark(0); }      /* it has been there for a while, and all goes on */
  }
}

void hud_start(void)                                   /* only if the setting asks for it */
{
  int none = 0;
  if (!g_set.hud_guidance || hold) return;
  if (!__atomic_compare_exchange_n(&state, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
  if (!thread_start("head-up display", hud_thread, 0, 0, 252)) __atomic_store_n(&state, 0, __ATOMIC_RELEASE);
}

void hud_end(void)                                     /* the app closes: what is shown is taken away. Without this the helper does it by itself after three seconds */
{
  if (!share || share->magic != HUD_MAGIC || __atomic_load_n(&state, __ATOMIC_ACQUIRE) != 1) return;
  closing = 1;                                         /* the thread tells the helper with its next round */
  for (int i = 0; i < 6 && share->shown; i++) Sleep(100);
  if (share->state == HUD_READY) mark(0);              /* closed in the first seconds: that is no crash */
}

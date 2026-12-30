/* shell.cpp - the app's dealings with the unit's HMI: where on the screen it may draw, and when. Also what goes
 * between the QML and the rest: fingers, buttons, settings, and what the page says.
 *
 * From Homebrew (SPAppstore), view/shell.cpp, where it runs on a car. The sequence follows sls13n's sensus-sdk.
 *
 * Built with ihu/toolchain.py and no Qt headers, so the object that receives Qt signals has its
 * meta-object written out by hand below (what moc would generate for a class with seven slots). */
#include "view.h"
#include "graph30.h"
extern "C" int clusterout_held(void);
extern "C" void words_beat(void);                       /* words.c */
extern "C" void clusterout_dare(void);                  /* clusterout.c */

/* ---- meta-object of AutoShell ------------------------------------------------ */

static const struct {
  QByteArrayData data[9];
  char chars[65];
} shell_strings = {
  { /* offset = where the text starts, counted from its own entry */
    { -1, 9, 0, 9 * 16 - 0 * 16 + 0 },      /* 0 "AutoShell" */
    { -1, 6, 0, 9 * 16 - 1 * 16 + 10 },      /* 1 "onWill" */
    { -1, 0, 0, 9 * 16 - 2 * 16 + 17 },      /* 2 "" */
    { -1, 5, 0, 9 * 16 - 3 * 16 + 18 },      /* 3 "onDid" */
    { -1, 7, 0, 9 * 16 - 4 * 16 + 24 },      /* 4 "onFrame" */
    { -1, 6, 0, 9 * 16 - 5 * 16 + 32 },      /* 5 "onFull" */
    { -1, 9, 0, 9 * 16 - 6 * 16 + 39 },      /* 6 "onCommand" */
    { -1, 7, 0, 9 * 16 - 7 * 16 + 49 },      /* 7 "onTouch" */
    { -1, 6, 0, 9 * 16 - 8 * 16 + 57 },      /* 8 "onDraw" */
  },
  "AutoShell\0onWill\0\0onDid\0onFrame\0onFull\0onCommand\0onTouch\0onDraw\0"
};

static const unsigned shell_data[] = {
  7,        /* revision */
  0,        /* class name */
  0, 0,     /* class info */
  7, 14,    /* methods: count, offset */
  0, 0,     /* properties */
  0, 0,     /* enums */
  0, 0,     /* constructors */
  0,        /* flags */
  0,        /* signal count */
  /* slots: name, argc, parameters, tag, flags (public slot) */
  1, 0, 49, 2, 0x0a,
  3, 0, 50, 2, 0x0a,
  4, 0, 51, 2, 0x0a,
  5, 0, 52, 2, 0x0a,
  6, 0, 53, 2, 0x0a,
  7, 0, 54, 2, 0x0a,
  8, 0, 55, 2, 0x0a,
  /* parameters: return type only (QMetaType::Void) */
  43, 43, 43, 43, 43, 43, 43,
  0
};

class AutoShell;
static void shell_static_metacall(QObject *o, QMetaObject::Call c, int id, void **a);
static QMetaObject shell_meta = { { 0 /* QObject's, set at start */, &shell_strings, shell_data, shell_static_metacall, 0, 0 } };

/* ---- the collapsed tile ----------------------------------------------------------- */

/* What the home screen shows while the app's tile is collapsed, or another app is in it, is what the app itself
 * registers: a name and a picture (QIVIBuiltInSystemUI::registerAppDescriptions). The manifest's icons are for the
 * menu. The unit draws the last description over the open app too, so there it has to be empty. (As in sls13n's
 * sensus-capture, MIT licence, whose tile shows both on a car.)
 * The three strings are passed as addresses, and the function called destroys them. Each text has room for 63 bytes. */
typedef void (*register_fn)(void *ui, void *name, void *spoken, void *picture, int slider, unsigned, unsigned, unsigned, int);
static register_fn register_app;
static wchar_t tile_picture[320];

static void put_text(void *at, const wchar_t *s) { new (at) QString(QString::fromWCharArray((const ushort_t *)s, (int)ihu_wcslen(s))); }

static void describe(QIVIBuiltInSystemUI *ui, bool collapsed)
{
  void *text[3];
  if (!register_app) return;
  put_text(&text[0], collapsed ? L"Android Auto+" : L"");
  put_text(&text[1], L"");
  put_text(&text[2], collapsed ? tile_picture : L"");
  register_app(ui, &text[0], &text[1], &text[2], 0, 0, 0, 0, 0);
  LOG("[view] tile: %s", collapsed ? "name and picture given" : "cleared, the app is open");
}

/* ---- the buttons beside the knob ------------------------------------------------ */

/* The unit's Qt gives the app that has the sound three buttons as keys (qwindows.dll, QVICIFUserInterfaceEventCallback). */
static int button(int qt_key)
{
  switch (qt_key) {
  case 0x01000080: case 0x01000085: case 0x01000086: return AA_KEY_PLAY_PAUSE;     /* Qt::Key_MediaPlay, Pause, TogglePlayPause */
  case 0x01000083: return AA_KEY_NEXT;
  case 0x01000082: return AA_KEY_PREVIOUS;
  }
  return 0;
}

static bool same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

/* ---- the handshake --------------------------------------------------------------- */

class AutoShell : public QObject {
public:
  QQuickView *const view;

  AutoShell(QQuickView *v, QIVIBuiltInSystemUI *ui)
    : QObject(0), view(v), sysui(ui), timer(0), ticks(0), changing(false), allowed(false), loaded(false), frames(0), blank(0), beat(0), quick(0), beats(0), seen(0),
      described(0), told_keys(0), logs_seen(~0u), pressed(0), touches(false), mouse_only(-1), shown(-1), told_size(0), told_taken(0), plane_rows(0), pages(0), top(0), smaller(false), last(), said(),
      by_car(false), done(false), opened(false), at(0), at_since(0), since(0), last_ask(0), asked_closed(0), asked_open(0), born(GetTickCount()), tick(born), clock(wall()), focus(-1), sound_said(-1), told_window(0), told_again(0), told_sound(0), again_at(0) { }

  const QMetaObject *metaObject() const override { return &shell_meta; }
  void *qt_metacast(const char *name) override { return name && same(name, "AutoShell") ? this : QObject::qt_metacast(name); }
  int qt_metacall(QMetaObject::Call c, int id, void **a) override
  {
    id = QObject::qt_metacall(c, id, a);
    if (id < 0) return id;
    if (c == QMetaObject::InvokeMetaMethod) {
      if (id < 7) shell_static_metacall(this, c, id, a);
      id -= 7;
    }
    return id;
  }

  QObject *root() { return reinterpret_cast<QObject *>(view->rootObject()); }
  void set(const char *name, int v) { if (root()) root()->setProperty(name, QVariant(v)); }
  void set(const char *name, const char *utf8)
  {
    static wchar_t w[4096];
    if (!root()) return;
    int n = MultiByteToWideChar(65001, 0, utf8, -1, w, 4096);
    if (n <= 0) for (n = 0; n < 4095 && (w[n] = (wchar_t)(unsigned char)utf8[n]); n++) ;
    else n--;
    root()->setProperty(name, QVariant(QString::fromWCharArray((const ushort_t *)w, n)));
  }

  /* The HMI is about to change this app's place, or the user has begun to swipe to another pane: say "go
   * ahead" and stay on the screen, as Volvo's own apps do. onDid says how it ended. */
  void onWill()
  {
    LOG("[view] notifyWillSetWidgetState");
    changing = true;
    plane();
    described = 0;                                     /* given anew after every change, as the unit may have shown another app */
    watch();
    sysui->reportWillSetWidgetStateCompleted(QIVIBuiltInSystemUI::PausingResultNoCapture);
  }

  /* the change is done: take the new place and report at once */
  void onDid()
  {
    LOG("[view] notifyDidSetWidgetState");
    changing = false;
    applyLayout();
    plane();
    sysui->reportDidSetWidgetStateCompleted(QIVIBuiltInSystemUI::DrawingResultFirstDrawCompleted);
    watch();
  }

  void onFrame() { if (!frames++) LOG("[view] first frame drawn"); video_swapped(); }

  void onFull()
  {
    LOG("[view] full screen asked for");
    if (sysui) sysui->requestFullScreenView();
  }

  /* command(int what, int value) of main.qml */
  void onCommand(void **a)
  {
    if (!a || !a[1] || !a[2]) return;
    int what = *(int *)a[1], v = *(int *)a[2], mapped = g_set.map && g_set.display;
    LOG("[view] button %d, %d", what, v);
    if (last.layoutState == 3) done = true;
    switch (what) {
    case 1: usb_retry(); return;
    case 2: session_show(); return;
    case 3:                                            /* 1280: upright, 720 x 1280 */
      if (v == 1280 && ihu30()) return;
      g_set.portrait = v == 1280;
      g_set.resolution = v == 1280 ? 720 : v;
      break;
    case 4: g_set.fps = v; break;
    case 5: g_set.size = v; g_set.dpi = 0; break;
    case 6: g_set.night = v; break;
    case 7: g_set.mic = v; break;
    case 8: g_set.wireless = v; break;
    case 9: video_dare(); return;
    case 11: g_set.display = v; break;
    case 12: g_set.map = v; if (v == MAP_LIVE) { g_set.display = 2; plane_dare(); clusterout_dare(); } break;     /* the page's one switch: the turns and the live map */
    case 14: g_set.full = v; break;
    case 16: if (v < 0 || v > 100) return; g_set.card_transparency = v; break;
    case 26: g_set.map_song = v != 0; break;      /* at the next connection the phone draws its map higher, see session_open */
    case 27: g_set.song_alone = v != 0; if (old_unit()) session_map_again(); break;      /* at once: a whole picture is asked for, as the phone sends none of a map that stands still. Not on a 3.1 or 3.2, where that closes the display for a moment: there it is the next picture */
    case 17: if (v < 1 || v > 12) return; g_set.unacked = v; break;
    case 19: case 20: if (v < 0 || v > 3840) return; if (what == 19) g_set.live_w = v; else g_set.live_h = v; break;      /* the live map's picture in a size of one's own, as it is typed: used with both there and "Full" chosen */
    case 21: g_set.live_fill = v != 0; break;           /* a picture of a size of its own over all of the plane, or in its own shape. Not on the page: Full fills */
    case 25: g_set.map_card = v != 0; break;           /* the next turn on the live map: our card, or the one the phone draws into its map itself; at the next connection */
    case 28: g_set.car_position = v != 0; break;       /* where the car is, from the phone's own GPS or from the car's; at the next connection */
    case 29: g_set.hud_guidance = v != 0; hud_dare(); hud_start(); break;      /* the head-up display; chosen anew, a try that ended badly is forgotten */
    case 30: if (v < 60 || v > 170) return; g_set.live_dpi = 140 * v / 100; break;      /* the live map's zoom in percent, 84 to 238 dpi: Google Maps goes by the size in dp; at the next connection */
    case 31: session_map_pinch(v > 0); return;         /* the test with live_map_touch */
    case 24: g_set.turn_pictures = v != 0; break;      /* roundabouts with the navigation app's own picture; at the next connection */
    case 23: if (v < 50 || v > 300) return; g_set.voice_volume = v; break;      /* at once: the next sample is that loud */
    case 22: g_set.guidance_source = v != 0; guide_dare(); guide_start(); break;      /* speech on the car's own source for directions; chosen anew, a try that ended badly is forgotten */
    case 18: if (v < 0 || v > 3) return; g_set.live_area = v; g_set.live_edge_x = g_set.live_edge_top = g_set.live_edge_y = -1; break;      /* how much of the live map the driver display's theme leaves free; exact numbers from the file give way to it; at the next connection */      /* pictures the phone sends ahead over a cable; it takes hold at the next connection */
    case 15: if (v < 60 || v > 400) return; g_set.dpi = v; break;
    case 13: if (pages != (v != 0)) { pages = v != 0; LOG("[view] %s", pages ? "the pages, with the phone's picture put away" : "back to the phone's picture"); set("pages", pages); show(); } return;
    case 10: if (v == AA_KEY_PLAY_PAUSE || v == AA_KEY_NEXT || v == AA_KEY_PREVIOUS) LOG("[keys] a button of the page, %d: %s", v, session_key(v) ? "sent to the phone" : "NOT sent: no phone to send it to"); return;
    default: return;
    }
    if (mapped != (g_set.map && g_set.display)) session_map(!mapped);      /* only then: a stream that goes on must not lose its beginning */
    settings_save();
    showSettings();
  }

  /* finger(int kind, int id, int x, int y) of main.qml: see session_touch */
  void onTouch(void **a)
  {
    if (!a || !a[1] || !a[2] || !a[3] || !a[4]) return;
    if (last.layoutState == 3) done = true;
    if (!touches) { touches = true; LOG("[view] the first touch for the phone"); }
    session_touch(*(int *)a[1], *(int *)a[2], *(int *)a[3], *(int *)a[4]);
  }

  /* everything sent to the window comes past here first */
  bool eventFilter(QObject *, QEvent *e) override
  {
    int type = e->type();
    /* a finger comes as a touch, or, on a unit whose Qt does not know touches, as a mouse: only then does the page take the mouse */
    if (type == 194 /* TouchBegin */ && mouse_only != 0) { LOG("[view] fingers come as touches"); mouse_only = 0; set("mouseOnly", 0); }
    if (type == 2 /* MouseButtonPress */ && mouse_only < 0) { LOG("[view] fingers come as a mouse: one at a time"); mouse_only = 1; set("mouseOnly", 1); }
    /* The diagnostic version: what the window is told about itself (FocusIn 8, FocusOut 9, Show 17, Hide 18, WindowActivate 24, WindowDeactivate 25),
     * and every key with the state it came in. What is done with a key is as before; only the lines are new.
     * "sent" means handed to the connection; should it be dropped after that, the core writes a line of its own. */
    if (type == 8 || type == 9 || type == 17 || type == 18 || type == 24 || type == 25) {
      static const char *const told[] = { "has the focus", "has lost the focus", "is shown", "is hidden", "is the active one", "is no longer the active one" };
      if (type == 8) focus = 1; else if (type == 9) focus = 0;
      if (room(told_window, 3000, "the window")) LOG("[keys] the window %s, state %u", told[type == 8 ? 0 : type == 9 ? 1 : type == 17 ? 2 : type == 18 ? 3 : type == 24 ? 4 : 5], last.layoutState);
      return false;
    }
    if (type != QEvent::KeyPress && type != QEvent::KeyRelease) return false;
    QKeyEvent *k = reinterpret_cast<QKeyEvent *>(e);
    int key = button(k->key());
    bool down = type == QEvent::KeyPress, again = k->isAutoRepeat(), ours = true;
    const char *did;
    if (!key) { did = "not a button of ours, left alone"; ours = false; }
    else if (again) did = "told as a repeat, not sent";
    else if (down) { pressed = key; did = session_key(key) ? "sent to the phone" : "NOT sent: no phone to send it to"; }
    else {
      /* at times only the end of a press is told */
      if (pressed != key) did = session_key(key) ? "sent to the phone at its end" : "NOT sent at its end: no phone to send it to";
      else did = "the end of that press, nothing more to send";
      pressed = 0;
    }
    /* Repeats: 20 after each key that is none, then one a second. A press whose end got lost makes Qt call all later ones repeats, and that has to show. */
    bool tell = !again || told_again < 20 || GetTickCount() - again_at >= 1000;
    if (!again) told_again = 0; else if (tell) { told_again++; again_at = GetTickCount(); }
    if (tell && room(told_keys, 6000, "keys"))
      LOG("[keys] %x %s%s, state %u, window %s, focus %s, sound %s, phone %s, picture %s: %s", k->key(), down ? "down" : "up", again ? " again" : "", last.layoutState, allowed ? "shown" : "hidden",
          focus < 0 ? "not told" : focus ? "yes" : "no", sound_ours ? "ours" : "another's", said.stage == AA_RUNNING ? "connected" : "not connected", said.projecting ? "on" : "off", did);
    return ours;
  }

  /* the car has started the app, or woken it: see fullByItself */
  void startedByCar(const char *why)
  {
    LOG("[view] %s: full screen by itself is %s", why, g_set.full ? "on" : "off");
    by_car = true; done = opened = false; asked_closed = asked_open = 0;
    since = at_since = beats;
  }

  /* the QML is there: show the window if the unit already gave the app its place */
  void start()
  {
    loaded = true;
    showSettings();
    beat = startTimer(20, Qt::CoarseTimer);
    if (!sysui) {                                      /* no way to ask the unit: just show it */
      last.x = 10; last.y = 56; last.width = 748; last.height = 856; last.layoutState = 4;
      place(last);
      render(true);
      return;
    }
    applyLayout();
    watch();
  }

  /* The window covers the whole screen and stays there; the app moves inside it (qml/main.qml). */
  void applyLayout()
  {
    if (!sysui) return;
    SystemUI_LayoutInfo l = sysui->getWidgetAttribute();
    int now = l.layoutState == 2 ? 1 : 2;
    if (described != now) { described = now; describe(sysui, now == 1); }
    if (changing && l.layoutState != 3 && l.layoutState != 4) return;      /* on its way out: as it is until onDid */
    if (l.x != last.x || l.y != last.y || l.width != last.width || l.height != last.height || l.secondaryY != last.secondaryY || l.layoutState != last.layoutState) {
      if (last.layoutState == 4 && l.layoutState != 4 && pages) { pages = 0; set("pages", 0); }      /* next time it opens with the phone's picture again */
      last = l;
      LOG("[view] layout x=%d y=%d w=%d h=%d free from %d,%d state=%u", l.x, l.y, l.width, l.height, l.secondaryX, l.secondaryY, l.layoutState);
      place(l);
    }
    render(l.layoutState == 3 || l.layoutState == 4);    /* on the home screen, full screen */
  }

  void place(const SystemUI_LayoutInfo &l)
  {
    top = l.layoutState == 3 && l.secondaryY > l.y && l.secondaryY < l.y + l.height - 100 ? l.secondaryY : l.y;     /* a banner of the unit covers what is above */
    set("safeX", l.x); set("safeY", l.y); set("safeWidth", l.width); set("safeHeight", l.height); set("freeY", top); set("layoutState", (int)l.layoutState);
    if (l.layoutState == 4 && l.width >= 300 && l.height >= 300 && (l.width != g_set.full_w || l.height != g_set.full_h)) {
      LOG("[view] the full screen is %dx%d here, not %dx%d: the next session fits it", l.width, l.height, g_set.full_w, g_set.full_h);
      g_set.full_w = l.width; g_set.full_h = l.height;
      settings_save();
    }
    show();
  }

  /* The phone's picture: in full screen, all of the place. In the small view all that is free there, at the same scale: the upper part of
   * the picture, into which the phone is asked to fit itself (session_part), and two buttons of the page on it, at the top right.
   * Otherwise the phone is told that the screen is not its own. An IHU 3.0 draws the picture on its video plane, and that only in full screen so far. */
  void show()
  {
    bool small = last.layoutState == 3, open = ((small && !video_plane()) || last.layoutState == 4) && !pages;
    int on = open && said.projecting && !said.video_bad, x = last.x, y = last.y, w = last.width, h = last.height, part = 10000;
    const int knob = 76, edge = 12;
    if (small) {
      y = top; h = last.y + last.height - top;
      if (w < 300 || h < 150) on = 0;                  /* no room */
      else {
        part = g_set.full_w * h * 100 / g_set.full_h * 100 / w;
        if (part > 10000) { part = 10000; h = w * g_set.full_h / g_set.full_w; }
      }
    }
    set("viewX", x); set("viewY", y); set("viewWidth", w); set("viewHeight", h);
    int ky = y + edge, fx = x + w - edge - knob, gx = fx - edge - knob;
    set("knobSize", knob); set("knobY", ky); set("fullX", fx); set("gearX", gx);
    if (open) session_part(part);
    session_screen(open);
    if (small && on) screen_holes(gx + knob / 2, ky + knob / 2, fx + knob / 2, ky + knob / 2, knob / 2 - 1); else screen_holes(0, 0, 0, 0, 0);
    if (on) screen_place(x, y, w, h, part); else screen_place(0, 0, 0, 0, 10000);
    if (small != smaller) { smaller = small; if (on) { LOG("[view] the phone's picture is now %dx%d at %d,%d", w, h, x, y); view->quickWindow()->update(); } }
    if (on != shown) { shown = on; LOG("[view] the phone's picture is %s", on ? "on the screen" : "not shown"); view->quickWindow()->update(); }
    plane();
  }

  /* An IHU 3.0: the picture lies on the unit's own video plane, under this window. It is taken away before the HMI changes anything,
   * and put back when the place is the app's again. On other units this only notes the place. */
  void plane()
  {
    bool on = shown == 1 && !changing && allowed;
    graph30_place(last.x, last.y, on ? last.width : 0, on ? last.height : 0);
    if (graph30_rows() != plane_rows) set("planeRows", plane_rows = graph30_rows());
  }

protected:
  /* right after a change the unit may not have settled the place yet: ask again for six seconds */
  void timerEvent(QTimerEvent *e) override
  {
    if (e->timerId() == quick) { onPicture(); return; }
    if (e->timerId() == beat) { onBeat(); return; }
    applyLayout();
    /* shown for two seconds and nothing drawn: the window is hidden and shown again, which brought the first frame of Homebrew's early versions */
    if (allowed && !frames && ++blank % 8 == 0) {
      LOG("[view] no frame drawn yet: the window is shown again");
      view->window()->hide();
      view->window()->show();
      view->window()->requestActivate();
      if (blank < 40) ticks = 24;
    }
    if (--ticks <= 0 && timer) { killTimer(timer); timer = 0; LOG("[view] settled: state %u, %u frames drawn", last.layoutState, frames); }
  }

private:
  /* fifty times a second: a new picture of the phone is reason to draw the window again */
  /* while the phone's picture is shown, two hundred times a second and to the millisecond: a picture waits 5 ms for the window at most, not 20,
   * and sixty of them a second can be shown. The beat of 20 ms, a coarse one, let through fifty at best */
  void onPicture()
  {
    if (allowed && shown == 1 && seen != video_pictures) { seen = video_pictures; view->quickWindow()->update(); }
  }
  void onBeat()
  {
    bool fast = allowed && shown == 1;
    if (fast && !quick) quick = startTimer(5, Qt::PreciseTimer);
    else if (!fast && quick) { killTimer(quick); quick = 0; }
    onPicture();
    session_touch_tick();
    words_beat();
    if (beats % 10 == 0) news();
    if (beats % 5 == 0) permit_beat();
    if (beats % 50 == 0) slept();
    fullByItself();
    if (++beats % 3000 == 0) LOGD("[view] %u frames drawn, state %u", frames, last.layoutState);
  }

  /* Full screen by itself (the setting full_screen).
   *   Opened by the user: once, a second later. Asked for again and again, the app could not be made small.
   *   Started by the car (or awake again with it): the unit starts it collapsed and is still busy with its own screens.
   * Seen in a car: opened after 33 s, full screen granted, and taken back 4.6 s later. So it is asked for three times while
   * the app is collapsed, which the unit may or may not grant, a second after it is opened, and at most twice more
   * if full screen did not last ten seconds. A finger or a button in the small view ends it: somebody wants it so. */
  void fullByItself()
  {
    static const unsigned closed[3] = { 100, 350, 750 };      /* 2, 7 and 15 s */
    if (last.layoutState != at) { at = last.layoutState; at_since = beats; }
    if (done || changing || !sysui || !g_set.full) return;
    unsigned now = beats - since, held = beats - at_since;
    if (at == 4) {
      opened = true;
      if (!by_car || held >= 500) { done = true; if (by_car) LOG("[view] full screen stays"); }
    } else if (at == 3) {
      opened = true;
      if (!allowed || now < 50 || held < 50 || (asked_open && beats - last_ask < 250)) return;
      if (asked_open >= (by_car ? 3 : 1)) { done = true; LOG("[view] full screen is not asked for again"); return; }
      asked_open++; last_ask = beats;
      onFull();
    } else if (at == 2 && by_car && !opened && asked_closed < 3 && now >= closed[asked_closed]) {
      asked_closed++;
      LOG("[view] still collapsed after the car's start, time %d:", asked_closed);
      onFull();
    }
  }

  static int wall()                                    /* seconds of the month by the unit's clock */
  {
    unsigned short t[8] = { 0 };
    GetLocalTime(t);
    return ((t[3] * 24 + t[4]) * 60 + t[5]) * 60 + t[6];
  }

  /* Switched off, the car may only send the unit to sleep, and the app goes on where it was. Nothing tells it, but its
   * ticks or the clock have jumped. In the first three minutes the clock may just have been set. */
  void slept()
  {
    unsigned t = GetTickCount();
    int c = wall(), ticks_gone = (int)(t - tick) / 1000, clock_gone = c - clock;
    bool woke = ticks_gone >= 20 || (clock_gone - ticks_gone >= 60 && t - born > 180000);
    tick = t; clock = c;
    if (!woke) return;
    LOG("[view] %d s by the ticks and %d s by the clock have gone by at once", ticks_gone, clock_gone);
    startedByCar("the unit has slept");
  }

  void news()
  {
    static ui_state u;
    static char lines[4096];
    session_ui(&u);
    if (!same(u.head, said.head)) set("head", u.head);
    if (!same(u.detail, said.detail)) set("detail", u.detail);
    if (!same(u.turn, said.turn)) set("turn", u.turn);
    if (!same(u.distance, said.distance) || u.exit != said.exit) { char far[80]; ui_far(far, sizeof far, &u); set("distance", far); }
    if (!same(u.title, said.title)) set("songTitle", u.title);
    if (!same(u.artist, said.artist)) set("songArtist", u.artist);
    static char cover[300], cover_said[300];
    dim_cover_file(cover, sizeof cover);
    if (!same(cover, cover_said)) { set("cover", cover); memcpy(cover_said, cover, sizeof cover); }
    if (u.sign != said.sign) set("sign", u.sign);
    if (u.guiding != said.guiding) set("guiding", u.guiding);
    if (u.playing != said.playing) set("playing", u.playing);
    if (u.identity != said.identity) set("identity", u.identity);
    if (told_size != resolution() || told_taken != settings_taken) showSettings();
    static int small_said = 0, view_said = -1;
    if (car_small_display() != small_said) { small_said = car_small_display(); set("smallDisplay", small_said); }
    static int room_said = 0;
    if (session_map_low() != room_said) { room_said = session_map_low(); set("songRoom", room_said); }
    if (car_display_view() != view_said) { view_said = car_display_view(); set("mapView", view_said); }
    if (!same(u.phone, said.phone)) set("phone", u.phone);
    if (u.stage != said.stage) set("stage", u.stage);
    if (u.connected != said.connected) set("connected", u.connected);
    if (u.projecting != said.projecting) set("projecting", u.projecting);
    if (u.video_bad != said.video_bad) set("videoBad", u.video_bad);
    if (u.stock_app != said.stock_app) set("stockApp", u.stock_app);
    bool other = u.projecting != said.projecting || u.video_bad != said.video_bad;
    said = u;
    if (other) show();
    else if (graph30_rows() != plane_rows) plane();
    int sound_now = sound_ours != 0;
    if (sound_now != sound_said) { sound_said = sound_now; if (room(told_sound, 3000, "the sound")) LOG("[keys] the car's sound is %s, state %u, window %s", sound_now ? "ours" : "another's", last.layoutState, allowed ? "shown" : "hidden"); }
    if (shown != 1 && logs_seen != log_count) { logs_seen = log_count; log_tail(lines, sizeof lines, 14); set("lines", lines); }
  }

  static int resolution() { return g_set.portrait && g_set.resolution != 480 && !ihu30() ? 1280 : g_set.resolution; }     /* as the page has it, see command 3 */

  void showSettings()
  {
    told_size = resolution(); told_taken = settings_taken;
    set("resolution", resolution()); set("fps", g_set.fps); set("size", g_set.size); set("dpi", g_set.dpi); set("dpiNormal", session_dpi_normal()); set("oldUnit", ihu30()); set("mapHeld", plane_held() || (old_unit() && clusterout_held())); set("night0", g_set.night); set("mic", g_set.mic); set("wireless", g_set.wireless); set("display", g_set.display); set("map", g_set.map); set("fullScreen", g_set.full); set("transparency", g_set.card_transparency); set("picturesAhead", g_set.unacked); set("mapArea", g_set.live_area); set("voiceSource", g_set.guidance_source); set("voiceVolume", g_set.voice_volume); set("turnPictures", g_set.turn_pictures); set("carPosition", g_set.car_position); set("hudGuidance", g_set.hud_guidance); set("turnCard", g_set.map_card); set("oldUnit30", old_unit()); set("mapWidth", g_set.live_w); set("mapHeight", g_set.live_h);
    set("version", APP_VERSION);
    set("mapSong", g_set.map_song); set("songAlone", g_set.song_alone); set("mapZoom", (g_set.live_dpi * 100 + 70) / 140); set("mapTouch", g_set.live_touch);
  }

  void watch()
  {
    ticks = 24;
    if (!timer) timer = startTimer(250, Qt::CoarseTimer);
  }

  void render(bool on)
  {
    if (on == allowed || (on && !loaded)) return;
    allowed = on;
    LOG("[view] window %s", on ? "shown" : "hidden");
    if (!on) { plane(); view->window()->hide(); return; }
    view->window()->show();
    view->window()->requestActivate();
    plane();
  }

  QIVIBuiltInSystemUI *sysui;
  int timer, ticks;
  bool changing, allowed, loaded;
  unsigned frames, blank;
  int beat;                                            /* the timer of onBeat */
  int quick;                                           /* the timer of onPicture, 0: not running */
  unsigned beats, seen;
  int described;                                       /* the tile: 0 to be given, 1 name and picture, 2 empty */
  unsigned told_keys, logs_seen;
  int pressed;
  bool touches;
  int mouse_only, shown, told_size;
  u32 told_taken;
  int plane_rows;
  int pages;                                           /* 1: the settings are open although the phone's picture could be shown */
  int top;                                             /* where the part of the place begins that no banner of the unit covers */
  bool smaller;
  SystemUI_LayoutInfo last;
  ui_state said;
  bool by_car, done, opened;                           /* fullByItself: started by the car; no more asking; was open since */
  unsigned at, at_since, since, last_ask;              /* the state, and beats: since when, when it began, the last request */
  int asked_closed, asked_open;
  unsigned born, tick;                                 /* slept */
  int clock;
  int focus, sound_said;                               /* the diagnostic version: -1 not told yet, 0 no, 1 yes; what was logged last */
  unsigned told_window, told_again, told_sound;        /* how many of its lines were written */
  unsigned again_at;                                   /* the last repeat that was written down */

  /* is there room for one more line about this? The last one says that there is none */
  static bool room(unsigned &n, unsigned most, const char *what)
  {
    if (n > most) return false;
    if (n++ < most) return true;
    LOG("[keys] no more lines about %s in this run", what);
    return false;
  }
};

static void shell_static_metacall(QObject *o, QMetaObject::Call c, int id, void **a)
{
  AutoShell *s = static_cast<AutoShell *>(o);
  if (c != QMetaObject::InvokeMetaMethod) return;
  if (id == 0) s->onWill();
  else if (id == 1) s->onDid();
  else if (id == 2) s->onFrame();
  else if (id == 3) s->onFull();
  else if (id == 4) s->onCommand(a);
  else if (id == 5) s->onTouch(a);
  else if (id == 6) screen_draw();                     /* on Qt's drawing thread: touches nothing of the object */
}

static bool link_signal(QObject *sender, const char *signal, QObject *receiver, const char *slot, const char *what, Qt::ConnectionType how = Qt::AutoConnection)
{
  /* "2" and "1" are what Qt's SIGNAL() and SLOT() macros put in front */
  QMetaObject::Connection c = QObject::connect(sender, signal, receiver, slot, how);
  LOG("[view] connect %s: %s", what, c.d_ptr ? "ok" : "FAILED");
  return c.d_ptr != 0;
}

/* ---- IVIExtension.dll, loaded while running ------------------------------------------ */

struct LateImport { void **slot; const char *name; };
extern "C" LateImport late_IVIExtension[];                /* made by ihu/toolchain.py from qt.imports */

static bool load_ivi()
{
  HANDLE m = LoadLibraryW(L"IVIExtension.dll");
  if (!m) { LOG("[view] IVIExtension.dll cannot be loaded, error %u", GetLastError()); return false; }
  for (LateImport *f = late_IVIExtension; f->slot; f++) {
    wchar_t w[200];
    int i = 0;
    for (; f->name[i] && i < 199; i++) w[i] = (wchar_t)f->name[i];
    w[i] = 0;
    *f->slot = GetProcAddressW(m, w);
    if (!*f->slot) { LOG("[view] IVIExtension.dll has no %s", f->name); return false; }
  }
  register_app = (register_fn)GetProcAddressW(m, L"?registerAppDescriptions@QIVIBuiltInSystemUI@@QAAXVQString@@00W4SliderType@1@III_N@Z");
  if (!register_app) LOG("[view] IVIExtension.dll cannot register a name for the tile");
  wsprintfW(tile_picture, L"%sapp\\tile_icon.png", g_base);
  LOG("[view] IVIExtension.dll loaded");
  return true;
}

/* ---- setting it up ------------------------------------------------------------------- */

AutoShell *shell_start(QQuickView *view)
{
  QIVIBuiltInSystemUI *sysui = load_ivi() ? new (ihu_alloc(1024)) QIVIBuiltInSystemUI() : 0;
  shell_meta.d.superdata = qobject_meta_import;
  AutoShell *shell = new (ihu_alloc(sizeof(AutoShell) + 64)) AutoShell(view, sysui);
  view->object()->installEventFilter(shell);
  link_signal(view->object(), "2frameSwapped()", shell, "1onFrame()", "frameSwapped");
  if (screen_start()) link_signal(view->object(), "2afterRendering()", shell, "1onDraw()", "afterRendering", Qt::DirectConnection);
  if (sysui) {
    link_signal(sysui->object(), "2notifyWillSetWidgetState()", shell, "1onWill()", "notifyWillSetWidgetState");
    link_signal(sysui->object(), "2notifyDidSetWidgetState()", shell, "1onDid()", "notifyDidSetWidgetState");
    SystemUI_StartUpInfo st = sysui->requestGetStartUpInformation();
    LOG("[view] start-up info: resume=%u category=%u audio=%u", st.isResume, st.appCategory, st.audioPriority);
    if (st.isResume & 0xFF) shell->startedByCar("started by the car");      /* one byte; the others are not set by the unit */
    sysui->requestSwitchImageOperationOnTile(true);
  }
  return shell;
}

void shell_qml_loaded(AutoShell *shell)
{
  QObject *root = reinterpret_cast<QObject *>(shell->view->rootObject());
  if (root) {
    link_signal(root, "2fullScreenAsked()", shell, "1onFull()", "fullScreenAsked");
    link_signal(root, "2command(int,int)", shell, "1onCommand()", "command");
    link_signal(root, "2finger(int,int,int,int)", shell, "1onTouch()", "finger");
  }
  else LOG("[view] the QML did not load");
  shell->start();
}

/* settings.c - data\settings.txt: lines "name = value". The same file on a USB stick, in the folder AAProdigy, is taken over. */
#include "unit.h"
#include "join.h"

settings g_set = { 720, 30, 100, 1, 0, 0, 4, 0, 1, 1, 0, 748, 856, 1, 2, 0, 240, 1, "", "", 0, 1, 1, 0, 0, 0, 0, 1, 20, 140, 0, 0, 0, 1, -1, -1, -1, 0, 0, 175, 0, 0, 3, 0, 0, 0, 0, 0, "", 1, 1080, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "", 0, 0 };
static const struct { const char *name; int *at, from, to; } all[] = {
  { "map_song", &g_set.map_song, 0, 1 }, { "song_alone", &g_set.song_alone, 0, 1 }, { "song_cover", &g_set.song_cover, 0, 1 }, { "car_position", &g_set.car_position, 0, 1 }, { "hud_guidance", &g_set.hud_guidance, 0, 1 }, { "map_smooth", &g_set.map_smooth, 0, 1 }, { "resolution_30", &g_set.lines_30, 720, 1080 }, { "live_map_touch", &g_set.live_touch, 0, 1 },
  { "resolution", &g_set.resolution, 480, 1080 }, { "fps", &g_set.fps, 30, 60 }, { "size", &g_set.size, 60, 180 }, { "microphone", &g_set.mic, 0, 1 },
  { "night", &g_set.night, 0, 2 }, { "hide_clock", &g_set.hide_clock, 0, 1 }, { "pictures_ahead", &g_set.unacked, 1, 12 }, { "right_hand_drive", &g_set.right_hand_drive, 0, 1 },
  { "take_over", &g_set.take_over, 0, 2 }, { "guidance_over_radio", &g_set.radio_guidance, 0, 1 }, { "keep_pictures", &g_set.sample, 0, 1 }, { "protocol", &g_set.protocol, 1, 7 },
  { "wireless", &g_set.wireless, 0, 1 }, { "driver_display", &g_set.display, 0, 2 }, { "driver_display_map", &g_set.map, 0, 3 }, { "map_dpi", &g_set.map_dpi, 120, 480 }, { "full_width", &g_set.full_w, 300, 768 }, { "full_height", &g_set.full_h, 300, 1024 },
  { "portrait", &g_set.portrait, 0, 1 }, { "exact", &g_set.exact, 0, 1 }, { "full_screen", &g_set.full, 0, 1 }, { "small_layout", &g_set.small_layout, 0, 1 }, { "dpi", &g_set.dpi, 0, 400 },
  { "from_car_start", &g_set.from_car_start, 0, 2 }, { "decoder_30", &g_set.decoder_30, 0, 1 }, { "map_card", &g_set.map_card, 0, 2 }, { "wifi_aac", &g_set.wifi_aac, 0, 1 }, { "card_transparency", &g_set.card_transparency, 0, 100 },
  { "live_map_dpi", &g_set.live_dpi, 80, 240 }, { "map_theme", &g_set.map_theme, 0, 2 }, { "touch_micros", &g_set.touch_micros, 0, 1 }, { "defaults", &g_set.defaults, 0, 9 }, { "phone_bars", &g_set.ui_theme, 0, 3 }      /* not "ui_theme" or "bars_theme": 3.4.5 to 3.4.8 saved values under those names that meant something else */,
  { "live_map_area", &g_set.live_area, 0, 3 }, { "live_map_edge_sides", &g_set.live_edge_x, -1, 300 }, { "live_map_edge_top", &g_set.live_edge_top, -1, 400 }, { "live_map_edge_bottom", &g_set.live_edge_y, -1, 400 },
  { "live_map_width", &g_set.live_w, 0, 3840 }, { "live_map_height", &g_set.live_h, 0, 3840 }, { "live_map_fill", &g_set.live_fill, 0, 1 }, { "guidance_source", &g_set.guidance_source, 0, 1 }, { "mic_claim", &g_set.mic_claim, 0, 1 }, { "voice_volume", &g_set.voice_volume, 50, 300 }, { "turn_pictures", &g_set.turn_pictures, 0, 1 }, { "keep_radio", &g_set.keep_radio, 0, 2 }, { "radio_button", &g_set.radio_button, 0, 1 }, { "calls_quiet", &g_set.calls_quiet, 0, 1 }, { "protocol_plain", &g_set.plain_protocol, 0, 1 }, { "last_source", &g_set.last_source, 0, 255 }, { "source_ours", &g_set.source_ours, 0, 1 },
  { "carlife", &g_set.carlife, 0, 1 }, { "carlife_nonce", &g_set.carlife_nonce, 0, 1 } };
#define COUNT (int)(sizeof all / sizeof *all)

static lock lk;
static volatile int lk_state, lk_at_it;
static void settings_lock(void)
{
  if (!__atomic_load_n(&lk_state, __ATOMIC_ACQUIRE)) {
    while (__atomic_exchange_n(&lk_at_it, 1, __ATOMIC_ACQUIRE)) Sleep(1);
    if (!__atomic_load_n(&lk_state, __ATOMIC_ACQUIRE)) { lock_init(&lk); __atomic_store_n(&lk_state, 1, __ATOMIC_RELEASE); }
    __atomic_store_n(&lk_at_it, 0, __ATOMIC_RELEASE);
  }
  lock_in(&lk);
}

int settings_text(const char *t, u32 n)
{
  int known = 0;
  u32 i = 0;
  settings_lock();
  while (i < n) {
    char name[40], value[40];
    int a = 0, b = 0, k;
    while (i < n && t[i] != '=' && t[i] != '\n') { char c = t[i++]; if (c > ' ' && a < 39) name[a++] = c; }
    if (i < n && t[i] == '=') { i++; while (i < n && t[i] != '\n' && t[i] != ';') { char c = t[i++]; if (c > ' ' && b < 39) value[b++] = c; } }
    while (i < n && t[i] != '\n') i++;
    i++;
    name[a] = value[b] = 0;
    if (!b) continue;
    if (str_eq(name, "bluetooth_address") && b < 20) { memcpy(g_set.bluetooth, value, (size_t)b + 1); known++; continue; }
    if (str_eq(name, "phone_address") && b < 20) { memcpy(g_set.phone_address, value, (size_t)b + 1); known++; continue; }
    if (str_eq(name, "hotspot_address")) {
      u8 mac[6];
      if (mac_read(mac, value, (u32)b)) { mac_text(g_set.hotspot, mac); known++; } else LOGE("[settings] hotspot_address is not an address: twelve digits, 0 to 9 and A to F");
      continue;
    }
    if (str_eq(name, "language") && b < 16) { memcpy(g_set.language, str_eq(value, "auto") ? "" : value, str_eq(value, "auto") ? 1 : (size_t)b + 1); known++; continue; }
    for (k = 0; k < COUNT; k++) if (str_eq(name, all[k].name)) {
      int v = str_int(value, -1);
      if (v >= all[k].from && v <= all[k].to) { *all[k].at = v; known++; } else LOGE("[settings] %s = %s is not possible (%d to %d)", name, value, all[k].from, all[k].to);
      break;
    }
    if (k == COUNT) LOGE("[settings] %s is not known", name);
  }
  if (g_set.resolution != 480 && g_set.resolution != 1080) g_set.resolution = 720;
  if (g_set.lines_30 != 720) g_set.lines_30 = 1080;
  if (g_set.fps != 60) g_set.fps = 30;
  if (g_set.dpi && g_set.dpi < 60) { LOGE("[settings] dpi = %d is not possible (60 to 400, or 0)", g_set.dpi); g_set.dpi = 0; }
  lock_out(&lk);
  return known;
}

static void path_of(wchar_t *w) { wsprintfW(w, L"%ssettings.txt", g_data); }

/* 1: an IHU 3.0, by the display driver, as the Store tells them apart. old_unit() asks for the decoder instead: what a 3.1 has there is not known */
int ihu30(void)
{
  if (ihu_file_exists(L"\\Windows\\DDI_SGX.dll")) return 1;
  return ihu_file_exists(L"\\Windows\\DDI_RGX.dll") ? 0 : old_unit();
}

void settings_load(void)
{
  wchar_t w[320];
  DWORD n = 0;
  g_set.map = -1;                                      /* not chosen yet */
  path_of(w);
  char *t = ihu_file_exists(w) ? ihu_read_file(w, &n) : 0;
  int had = t != 0;
  if (t) { settings_text(t, n); ihu_free(t); }
  if (g_set.map < 0) g_set.map = g_set.display == 2 && !ihu30() ? MAP_LIVE : 0;
  if (g_set.defaults < 1) {                            /* once, on a unit that has its settings from before as on a new one: the file keeps every value, so another value "as it comes"
                                                          would reach nobody. The navigation apps' own turn by turn is right now, so it is theirs: their card on the live map,
                                                          their picture of a roundabout, and the live map as the car's own theme shows it */
    g_set.map_card = 1; g_set.turn_pictures = 1; g_set.live_area = 0; g_set.live_edge_x = g_set.live_edge_top = g_set.live_edge_y = -1;
    g_set.defaults = 1;
    LOG("[settings] turn by turn and roundabouts are the navigation app's own from now on, the live map standard: set once, and to be changed on the Advanced screen");
    if (had) settings_save();
  }
  if (g_set.defaults < 2) {                            /* once more: who still has the picture as it came, 720p lying, gets the upright one, of which more fits this screen. Any other choice is the user's
                                                          and stays. Not on an IHU 3.0, which has a choice of its own, resolution_30. A phone that sends no upright picture gets the lying one again, see session_smaller */
    if (g_set.resolution == 720 && !g_set.portrait && !ihu30()) { g_set.portrait = 1; LOG("[settings] the picture is upright from now on, 720x1280: set once, and to be changed under Resolution"); }
    g_set.defaults = 2;
    if (had) settings_save();
  }
  if (g_set.defaults < 3) {                            /* and once more: 3.8.16 and 3.8.17 claimed the car's microphone as they came, and the car may refuse a call its sound for that */
    if (g_set.mic_claim) { g_set.mic_claim = 0; LOG("[settings] the microphone is shared again, for the sake of calls: set once, and to be changed under Mic channel"); }
    g_set.defaults = 3;
    if (had) settings_save();
  }
  if (g_set.defaults < 4) {                            /* and once more: the car's sound as its own Android Auto has it. The radio goes on until the phone plays, the phone is told to play
                                                          when its sound is chosen again, and speech has the car's own source. Not on an IHU 3.0. Who had chosen "Stays on" keeps it */
    if (!ihu30()) {
      if (!g_set.keep_radio) g_set.keep_radio = 2;
      LOG("[settings] the car's sound as with its own Android Auto from now on: set once, and to be changed under Car audio");
    }
    g_set.defaults = 4;
    if (had) settings_save();
  }
  if (g_set.defaults < 5) {                            /* 3.8.21 to 3.8.23 set the voice channel to the car's own with that, and in a car the assistant and the navigation's
                                                          alerts were not heard any more: the car took the samples and played nothing one could hear, which nothing here
                                                          can notice. With the music again, for everybody, once; whoever wants the car's own channel chooses it */
    if (g_set.guidance_source) { g_set.guidance_source = 0; LOG("[settings] speech is played with the music again: set once, and to be changed under Voice channel"); }
    g_set.defaults = 5;
    if (had) settings_save();
  }
}

void settings_save(void)
{
  char t[2000];                                        /* not static: more than one thread saves */
  wchar_t w[320];
  int o = 0;
  DWORD put;
  settings_lock();
  for (int k = 0; k < COUNT; k++) o += fmt(t + o, (int)sizeof t - o, "%s = %d\r\n", all[k].name, *all[k].at);
  if (g_set.bluetooth[0]) o += fmt(t + o, (int)sizeof t - o, "bluetooth_address = %s\r\n", g_set.bluetooth);
  if (g_set.phone_address[0]) o += fmt(t + o, (int)sizeof t - o, "phone_address = %s\r\n", g_set.phone_address);
  if (g_set.hotspot[0]) o += fmt(t + o, (int)sizeof t - o, "hotspot_address = %s\r\n", g_set.hotspot);
  if (g_set.language[0]) o += fmt(t + o, (int)sizeof t - o, "language = %s\r\n", g_set.language);
  if (o < 0) o = 0;
  if (o > (int)sizeof t) o = (int)sizeof t;
  path_of(w);
  HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) { DWORD err = GetLastError(); lock_out(&lk); LOGE("[settings] cannot be saved, error %u", err); return; }
  WriteFile(h, t, (DWORD)o, &put, 0);
  FlushFileBuffers(h);                                 /* the car may cut the power at any moment */
  CloseHandle(h);
  lock_out(&lk);
  LOG("[settings] picture %d at %d, size %d%%, dpi %d, microphone %d, night %d, wireless %d", g_set.resolution, g_set.fps, g_set.size, g_set.dpi, g_set.mic, g_set.night, g_set.wireless);
}

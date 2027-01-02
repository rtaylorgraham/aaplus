/* sound.c - the phone's three sounds, mixed and played.
 *
 * The car gives its sound to one app at a time. As music ("entertainment") we ask for it only when the phone wants to play, and stop
 * at once when the car takes it back. For a spoken direction while the radio plays, the unit has a second, "infotainment", output;
 * whether it gives that to an app like this one is not known, so it is tried, and written down. All of it happens on one thread. */
#include "unit.h"
#include "aac.h"

typedef struct { WORD tag, channels; DWORD rate, bytes_per_second; WORD block, bits, extra; } wave_format;
typedef struct wave_header { char *data; DWORD length, recorded, user, flags, loops; struct wave_header *next; DWORD reserved; } wave_header;
#define DONE 1
#define FRAMES 480
#define BUFFERS 6                                      /* 60 ms in all */
static short samples[BUFFERS][FRAMES * 2];
static wave_header header[BUFFERS];
volatile int sound_ours;

/* ---- what has come from the phone ---- */
#define RING 262144u                                   /* samples; a power of two */
typedef struct { short s[RING]; volatile u32 in, out; u32 pos, lost, gaps, dry, holes, hole_ms; int playing; volatile int on; volatile u32 last; } ring;     /* dry: since when there is nothing to play. holes: it went on soon after */
static ring rings[AA_STREAMS];
static const int channels[AA_STREAMS] = { 2, 1, 1 };
static const u32 rates[AA_STREAMS] = { 48000, 16000, 16000 };
static const char *const names[AA_STREAMS] = { "music", "directions", "voice" };
static lock lk;
static HANDLE wake;
static volatile int ready, owner_ready;
static inline u32 ring_in(const ring *r) { return __atomic_load_n(&r->in, __ATOMIC_ACQUIRE); }
static inline void ring_set_out(ring *r, u32 v) { __atomic_store_n(&r->out, v, __ATOMIC_RELEASE); }

/* Kept in hand before a stream starts: so much, or less if no more has come for `quiet`. Through the air it comes in gusts, and a hole is worse than a delay. */
static const struct { u32 hand, speech_hand, quiet, speech_quiet, most, left; } ways[2] = { { 80, 80, 60, 60, 1500, 300 }, { 600, 200, 700, 250, 2000, 800 } };
static volatile int way;

/* With keep_radio, the phone gets the car's sound only if somebody has just asked for music. This is when, in the car: a finger on its picture, a key, the voice button, the microphone.
 * Forgotten as a session begins, before its phone can say a word; not as one ends: the microphone is closed after that, on a thread of its own, and would be remembered. */
#define JUST_NOW 10000                                 /* ms */
static volatile u32 acted;                             /* 0: not in this session */
void sound_forget(void) { __atomic_store_n(&acted, 0, __ATOMIC_RELEASE); }
void sound_user(void) { __atomic_store_n(&acted, GetTickCount() | 1, __ATOMIC_RELEASE); }

/* Or if play was pressed on the phone itself. Its wish is the same as that of music which goes on by itself, so it is told by what came before: the phone has said that it stands
 * still, and has stood so for a while; and it does not come right after the connection, nor right after the car took the sound. A phone that never says so counts as before. */
#define SETTLED 20000                                  /* ms since the session runs */
#define AFTER_LOSS 5000
#define AT_REST 3000
static volatile u32 runs_since, rests_since, plays_since;      /* 0: it does not, or has not said */
void sound_runs(void) { __atomic_store_n(&runs_since, GetTickCount() | 1, __ATOMIC_RELEASE); }
void sound_playing(int on)                             /* said again and again with the place in the song: only the change counts */
{
  u32 now = GetTickCount() | 1;
  if (on) { if (!plays_since) __atomic_store_n(&plays_since, now, __ATOMIC_RELEASE); }
  else if (plays_since || !rests_since) { __atomic_store_n(&rests_since, now, __ATOMIC_RELEASE); __atomic_store_n(&plays_since, 0, __ATOMIC_RELEASE); }
}
void sound_way(int wireless)
{
  way = wireless != 0;
  __atomic_store_n(&acted, 0, __ATOMIC_RELEASE); __atomic_store_n(&runs_since, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&rests_since, 0, __ATOMIC_RELEASE); __atomic_store_n(&plays_since, 0, __ATOMIC_RELEASE);
}

void sound_data(int stream, const u8 *p, u32 n)
{
  if (stream < 0 || stream >= AA_STREAMS || !__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) return;
  ring *r = &rings[stream];
  n /= 2;
  lock_in(&lk);
  u32 in = r->in, out = __atomic_load_n(&r->out, __ATOMIC_ACQUIRE);
  if (n > RING - (in - out)) { if (r->lost++ < 10) LOGE("[sound] %s: %u samples do not fit and are dropped", names[stream], n); }
  r->last = GetTickCount();                            /* before the samples can be seen: with the old time beside new samples a stream started at once, without what is kept in hand */
  if (!(n > RING - (in - out))) { for (u32 i = 0; i < n; i++) r->s[(in + i) % RING] = (short)(p[2 * i] | p[2 * i + 1] << 8); __atomic_store_n(&r->in, in + n, __ATOMIC_RELEASE); }
  lock_out(&lk);
  if (wake) SetEvent(wake);
}

/* ---- the music as AAC: made into samples as it comes, on the thread that reads from the phone ---- */
static aac *dec;
static u32 aac_came, aac_frames, aac_broken, aac_useless, aac_ms;
static void aac_out(void *c, const short *pairs, int frames) { (void)c; aac_frames++; sound_data(AA_MEDIA, (const u8 *)pairs, (u32)frames * 4); }
static void aac_tell(const char *when) { if (aac_frames) LOG("[sound] AAC%s: %u kB made into %u s of music in %u ms, %u of %u frames broken", when, aac_came >> 10, aac_frames * 64 / 3000, aac_ms, aac_broken, aac_frames); }
void sound_aac(const u8 *p, u32 n)
{
  u32 t = GetTickCount(), before = aac_frames;
  if (!ready) return;
  if (!dec) {
    if (!(dec = ihu_alloc(aac_size()))) { session_plain_sound("no memory for the AAC decoder"); return; }
    aac_init(dec);
    LOG("[sound] the AAC decoder is set up, %u ms", GetTickCount() - t);
  }
  int bad = aac_push(dec, p, n, aac_out, 0);
  aac_came += n;
  if (bad && aac_broken < 5) LOGE("[sound] AAC: %d frame(s) broken: %s", bad, aac_trouble(dec));
  aac_broken += (u32)bad;
  if (aac_frames - before > (u32)bad) aac_useless = 0; else if ((aac_useless += n) > 65536) { aac_useless = 0; session_plain_sound("the phone's AAC cannot be read"); }
  aac_ms += GetTickCount() - t;
  if (before / 3000 != aac_frames / 3000) aac_tell("");       /* about once a minute */
}

void sound_stream(int stream, int on)
{
  if (stream < 0 || stream >= AA_STREAMS) return;
  if (stream == AA_MEDIA) {
    if (!on) aac_tell(" so far");
    if (on && dec) aac_reset(dec);
    aac_came = aac_frames = aac_broken = aac_useless = aac_ms = 0;
  }
  LOG("[sound] %s %s", names[stream], on ? "starts" : "stops");
  rings[stream].on = on;
  if (wake) SetEvent(wake);
}

static u32 waiting(int s) { return (ring_in(&rings[s]) - rings[s].out) / (u32)channels[s]; }      /* frames */
static int speaking(void) { return waiting(AA_GUIDANCE) || waiting(AA_SPEECH); }

/* ---- whose the sound is ---- */
typedef unsigned char (*member)(void *);               /* a bool member function: only the low byte counts */
static void *resources, *media;
static member ask, stopped, ask_info, give_info, ask_mic, give_mic, cancel_noise;
static unsigned char (*device_id)(void *, int, DWORD *), (*mute)(void *, int);
static volatile int mic_ours, mic_told;                /* the car's microphone: ours; the car has answered */
static volatile int info_guide;                        /* the second output is asked for beside the car's source for directions, and not to be played on */
static volatile int info_ours, returned, wish, wish_new, quiet;
static volatile int mic_on;                            /* the phone listens: the car's source for directions is not asked for meanwhile */

/* AbstractQVICIFResourceStatCallBack: a destructor and 13 calls, each with one answer. They may come on any thread; the answers
 * to a question come on ours, before the question returns. */
#define CALL(n, what, ...) static void call##n(void *self, int a) { (void)self; a &= 0xFF; LOGD("[sound] the car: " what ": %d", a); __VA_ARGS__; }
CALL(0, "?", (void)a)
CALL(1, "second output", info_ours = a)
CALL(2, "second output given back", info_ours = 0)
CALL(3, "second output has changed", info_ours = a)
static void call4(void *self, int a) { static int before = -1; (void)self; a &= 0xFF; if (a != before) LOGD("[sound] the car: its sound: %d", a); before = a; sound_ours = a; }
CALL(5, "its sound given back", sound_ours = 0)
static volatile int losses;                            /* how often the car has taken its sound from us, for a call say */
int sound_losses(void) { return losses; }
CALL(6, "its sound has changed", int was = sound_ours; sound_ours = a; if (a && !was) returned = 1; if (was && !a) losses++; if (wake) SetEvent(wake))      /* ours first: who sees `returned` must find the sound ours */
CALL(7, "first microphone", mic_ours = a; mic_told = 1)
CALL(8, "first microphone given back", mic_ours = 0)
CALL(9, "first microphone has changed", mic_ours = a)
CALL(10, "microphone", mic_ours = a; mic_told = 1)
CALL(11, "microphone given back", mic_ours = 0)
CALL(12, "microphone has changed", mic_ours = a)
CALL(13, "something else", (void)a)
static void *const calls[14] = { (void *)call0, (void *)call1, (void *)call2, (void *)call3, (void *)call4, (void *)call5, (void *)call6,
                                 (void *)call7, (void *)call8, (void *)call9, (void *)call10, (void *)call11, (void *)call12, (void *)call13 };
static const void *const listener[1] = { calls };

static int find_owner(void)
{
  void *(*stat)(void) = qvi("?GetInstance@QVICIFResourceStat@@SAPAV1@XZ");
  void *(*med)(void) = qvi("?GetInstance@QVICIFMedia@@SAPAV1@XZ");
  unsigned char (*listen)(void *, const void *) = qvi("?SetOnEventCallback@QVICIFResourceStat@@QAA_NPAVAbstractQVICIFResourceStatCallBack@@@Z");
  int (*priority)(void *) = qvi("?GetAudioPriority@QVICIFResourceStat@@QBA?AW4QVICIF_AUDIO_PRIORITY@QtVictoriaIF_Common@@XZ");
  ask = qvi("?RequestAudioOutputEntertainment@QVICIFResourceStat@@QBA_NXZ");
  stopped = qvi("?ReportStoppedOutEntertainment@QVICIFResourceStat@@QBA_NXZ");
  ask_info = qvi("?RequestAudioOutputInfotainment@QVICIFResourceStat@@QBA_NXZ");
  give_info = qvi("?ReleaseAudioOutputInfotainment@QVICIFResourceStat@@QBA_NXZ");
  device_id = qvi("?GetWaveDeviceId@QVICIFMedia@@QBA_NW4QVICIF_SOUND_WAVE_DEVICE_TYPE@1@PAK@Z");
  mute = qvi("?RequestSetMuteStatus@QVICIFMedia@@QAA_N_N@Z");
  cancel_noise = qvi("?RequestStartNoiseCanceler@QVICIFMedia@@QAA_NXZ");
  if (!stat || !med || !listen || !ask || !stopped || !device_id || !mute) return 0;
  if (!(resources = stat()) || !(media = med())) return 0;
  int class = priority ? priority(resources) : -1, info = class == 2 || class == 3;      /* the unit's Qt goes by this too: an app that is not for media has the other microphone */
  ask_mic = info ? qvi("?RequestAudioInputInfotainment@QVICIFResourceStat@@QBA_NXZ") : qvi("?RequestAudioInputEntertainment@QVICIFResourceStat@@QBA_NXZ");
  give_mic = info ? qvi("?ReleaseAudioInputInfotainment@QVICIFResourceStat@@QBA_NXZ") : qvi("?ReleaseAudioInputEntertainment@QVICIFResourceStat@@QBA_NXZ");
  int heard = listen(resources, listener) & 0xFF;
  LOG("[sound] audio priority %d (0 is media), the car's answers are heard: %d", class, heard);
  return heard;
}

void sound_mic(int on) { sound_user(); __atomic_store_n(&mic_on, on != 0, __ATOMIC_RELEASE); }      /* in this order: what was asked for by voice may want the sound right as the microphone closes */

DWORD sound_device(int type, const char *what)
{
  DWORD d = 0xFFFFFFFFu;
  for (int i = 0; i < 40 && !__atomic_load_n(&owner_ready, __ATOMIC_ACQUIRE); i++) Sleep(25);
  int ok = media && device_id && (device_id(media, type, &d) & 0xFF);
  LOGD("[sound] wave device for %s (type %d): %s %d", what, type, ok ? "" : "none told,", (int)d);
  return ok ? d : 0xFFFFFFFFu;
}

/* ---- mixing ---- */
static int music_level = 256;
/* Where speech goes. Mixed into the music, as ever; or, with the setting for it, on the car's own source for directions (guide.c), which
 * the car plays with a volume of its own. One prompt at a time: asked for when speech comes, held meanwhile, and mixed after all if the
 * car refuses or does not answer. Only voice_thread changes it, with voice_lk held, so that the mix is not in the middle of the same speech. */
enum { V_MIX, V_IDLE, V_WAITING, V_OWN };
static int voice_level(void) { int v = g_set.voice_volume; return (v < 50 ? 50 : v > 300 ? 300 : v) * 256 / 100; }      /* the setting: speech comes softer from the phone than music; what gets too loud is cut off at the top, not wrapped */
static volatile int voice_way = V_MIX;
static lock voice_lk;

/* The car's microphone. What the unit's Qt does for an app, its VictoriaPermissionManager only hands on to these functions; asked here directly, as
 * that one would put itself in the place of our listener. Not while the car's source for directions is ours: a car refused it three times of three then. */
static volatile int mic_asked;
int sound_mic_ours(void) { return mic_ours; }
int sound_mic_claim(void)
{
  if (!g_set.mic_claim || old_unit()) return 0;
  for (int i = 0; i < 40 && !__atomic_load_n(&owner_ready, __ATOMIC_ACQUIRE); i++) Sleep(25);
  if (!resources || !ask_mic || !give_mic) return 0;
  for (int i = 0; i < 30; i++) { int w = __atomic_load_n(&voice_way, __ATOMIC_ACQUIRE); if (w != V_OWN && w != V_WAITING) break; Sleep(10); }
  mic_asked = 1; mic_ours = 0;
  for (int k = 0; k < 2 && !mic_ours; k++) {
    if (k) Sleep(120);
    mic_told = 0;
    int r = ask_mic(resources) & 0xFF;
    for (int i = 0; i < 40 && !mic_ours && !mic_told; i++) Sleep(10);
    LOG("[mic] asked the car for it: %d, it is %s", r, mic_ours ? "ours" : mic_told ? "refused" : "not ours, no answer");
  }
  if (mic_ours && cancel_noise) LOG("[mic] noise canceler: %d", cancel_noise(media) & 0xFF);
  if (!mic_ours) sound_mic_give("refused");            /* or a late yes would be nobody's */
  return mic_ours;
}
void sound_mic_give(const char *why)
{
  if (!mic_asked) return;
  mic_asked = 0;
  LOG("[mic] given back to the car, %s: %d", why, give_mic(resources) & 0xFF);
  mic_ours = 0;
}

/* adds a stream to the mix, brought to the output's rate; a stream starts with some in hand, see `ways`, and again after a gap */
static int add(int s, int *mix, int frames, u32 rate, int level)
{
  ring *r = &rings[s];
  u32 step = (rates[s] << 16) / rate, have = waiting(s);
  int c = channels[s];
  if (!r->playing) {
    int w = way;
    if (have < rates[s] / 100 * (s == AA_MEDIA ? ways[w].hand : ways[w].speech_hand) / 10 && !(have && GetTickCount() - r->last > (s == AA_MEDIA ? ways[w].quiet : ways[w].speech_quiet))) return 0;
    if (r->dry && GetTickCount() - r->dry < 3000) { r->holes++; r->hole_ms += GetTickCount() - r->dry; }
    r->playing = 1; r->pos = 0; r->dry = 0;
  }
  if (s == AA_MEDIA && have > rates[s] / 1000 * ways[way].most) {    /* the phone's clock runs faster, or something held us up. Speech is never cut */
    u32 cut = have - rates[s] / 1000 * ways[way].left;
    ring_set_out(r, r->out + cut * (u32)c); have -= cut;
    LOGD("[sound] %s was %u ms behind, brought up", names[s], cut * 1000 / rates[s]);
  }
  u32 out = r->out;                                    /* told to the other thread once for all the frames, not sample by sample */
  for (int i = 0; i < frames; i++) {
    if (have < 2) {
      r->playing = 0; ring_set_out(r, ring_in(r)); r->dry = r->on ? GetTickCount() | 1 : 0;
      if (r->on && r->gaps++ < 40) LOGD("[sound] %s: nothing more to play at the moment", names[s]);
      return 1;
    }
    u32 at = out;
    int f = (int)(r->pos >> 8);                        /* 0 to 255 */
    int a = r->s[at % RING], b = r->s[(at + (u32)c) % RING], left = a + ((b - a) * f >> 8), right = left;
    if (c == 2) { a = r->s[(at + 1) % RING]; b = r->s[(at + 3) % RING]; right = a + ((b - a) * f >> 8); }
    mix[2 * i] += left * level >> 8;
    mix[2 * i + 1] += right * level >> 8;
    r->pos += step;
    u32 whole = r->pos >> 16;
    r->pos &= 0xFFFF;
    if (whole > have) whole = have;
    out += whole * (u32)c; have -= whole;
  }
  ring_set_out(r, out);
  return 1;
}

static void fill(short *out, u32 rate, int with_music)
{
  static int mix[FRAMES * 2];
  memset(mix, 0, sizeof mix);
  int voice = 0;
  if (__atomic_load_n(&voice_way, __ATOMIC_ACQUIRE) == V_MIX) {
    lock_in(&voice_lk);
    if (voice_way == V_MIX) voice = add(AA_GUIDANCE, mix, FRAMES, rate, voice_level()) | add(AA_SPEECH, mix, FRAMES, rate, voice_level());
    lock_out(&voice_lk);
  }
  music_level += voice ? (music_level > 90 ? -16 : 0) : music_level < 256 ? 4 : 0;       /* softer while somebody speaks */
  if (music_level > 256) music_level = 256;
  if (with_music) add(AA_MEDIA, mix, FRAMES, rate, music_level);
  else { ring_set_out(&rings[AA_MEDIA], ring_in(&rings[AA_MEDIA])); rings[AA_MEDIA].playing = 0; }
  for (int i = 0; i < FRAMES * 2; i++) out[i] = (short)(mix[i] > 32767 ? 32767 : mix[i] < -32768 ? -32768 : mix[i]);
}

/* ---- playing ---- */
static int (*w_open)(HANDLE *, UINT, const wave_format *, DWORD, DWORD, DWORD);
static int (*w_prepare)(HANDLE, wave_header *, UINT), (*w_unprepare)(HANDLE, wave_header *, UINT), (*w_write)(HANDLE, wave_header *, UINT);
static int (*w_reset)(HANDLE), (*w_close)(HANDLE);

static int told_state;                                 /* what the phone was told last */
static void answer(int state, int by_itself)
{
  told_state = state;
  static const char *const n[] = { "0", "gain", "gain for a moment", "loss", "loss, softly", "loss for a moment", "6", "directions only" };
  LOG("[sound] the phone is told: %s%s", n[state & 7], by_itself ? ", because the car says so" : "");
  session_audio_focus(state, by_itself);
}

static int music_wanted;                               /* the phone has asked for the sound and not given it back */
static int info_kept;
static int speech_open, speech_held;                   /* the output is open for speech alone, without a wish for music; the phone has not given that sound back yet */

/* 1: nobody has asked for music here or on the phone, so the car is not asked for its sound. That is all: the phone is told "loss" as when the car refuses, and its wish is kept as then, for the car may
 * give the sound by itself, after a telephone call say. Whether the radio plays is not known, only that the sound is not ours. */
static u32 lost_at;                                    /* when the car took the sound from the phone; 0: not in this session */
static int pressed_on_phone(void)
{
  u32 now = GetTickCount(), runs = __atomic_load_n(&runs_since, __ATOMIC_ACQUIRE), rests = __atomic_load_n(&rests_since, __ATOMIC_ACQUIRE), plays = __atomic_load_n(&plays_since, __ATOMIC_ACQUIRE);
  if (!runs || (int)(now - runs) < SETTLED || !rests || (lost_at && (int)(now - lost_at) < AFTER_LOSS)) return 0;
  if (plays && (int)(now - plays) > AT_REST) return 0;        /* it says that it plays all the time, whatever it was told: nobody has pressed anything */
  return (int)((plays ? plays : now) - rests) >= AT_REST;      /* it may say that it plays before it asks, or after */
}
static int asked_here(void) { u32 u = __atomic_load_n(&acted, __ATOMIC_ACQUIRE); return __atomic_load_n(&mic_on, __ATOMIC_ACQUIRE) || (u && (int)(GetTickCount() - u) < JUST_NOW); }

static volatile int resume;                             /* keep_radio 2: music played when the car took its sound, so the phone is told to play when the car chooses this app again */
static volatile int by_right;                           /* the phone was given the sound for its music, and has not lost it since */
int sound_claimed(void) { return __atomic_load_n(&by_right, __ATOMIC_ACQUIRE) || asked_here() || __atomic_load_n(&resume, __ATOMIC_ACQUIRE); }

static int left_to_car(void)
{
  if (!g_set.keep_radio || old_unit() || asked_here()) return 0;
  if (radio_went_on()) return 0;                       /* the car went on with the phone's sound from the last drive: there is no radio to keep */
  if (g_set.keep_radio == 2 && !lost_at) return 0;     /* as the car's own Android Auto: a phone that asks for the sound gets it, and the car changes its source. But once another source was
                                                          chosen, only somebody's wish brings it back: in a car the phone asked again 2.5 s after the radio was chosen, and the radio was gone */
  if (!pressed_on_phone()) return 1;
  LOG("[sound] the phone stood still and wants to play: play was pressed on it");
  return 0;
}

/* The car is asked to make this app its source, and then for its sound until it is ours. It does not always say so by itself when the source has changed: in a car
 * the radio fell silent, nothing of the phone was heard, and a tap that asked once more was enough (3.8.21 to 3.8.24). So it is asked again every quarter of a second. */
static volatile int borrowed;                           /* keep_radio 2: the car's sound was taken from another source for speech alone, and goes back there after it */
static void take(int ms)
{
  if (sound_ours || !radio_take()) return;
  for (int i = 0; i < ms / 25 && !sound_ours; i++) { Sleep(25); if (i % 10 == 9 && resources) ask(resources); }
}

/* Car audio: Car's own. A phone speaks without asking for the sound first (seen in a car: eighteen prompts in a drive, no wish), and while another source plays there is
 * nowhere to play that. The car is asked for its sound as for a wish to speak, and what played before gets it back when all is said. */
static void wishes(void);
static int speaking(void);
static void unasked_speech(void)
{
  static u32 said;
  u32 now = GetTickCount();
  int on = rings[AA_GUIDANCE].on || rings[AA_SPEECH].on || __atomic_load_n(&mic_on, __ATOMIC_ACQUIRE);
  if (g_set.keep_radio != 2 || old_unit()) return;
  if (on && !sound_ours && resources && !guide_ready() && (!said || now - said > 3000)) {
    int theirs = radio_state() == 2;
    said = now | 1;
    if (theirs && !by_right) borrowed = 1;             /* before it comes: or the phone's wish for music from before would be granted with it */
    ask(resources);
    for (int i = 0; i < 2 && !sound_ours; i++) Sleep(25);
    take(3000);
    LOG("[sound] the phone speaks without having asked, and another source has the car's sound: the car is asked for it, it is %s", sound_ours ? "ours" : "another's");
    if (sound_ours) speech_open = 1; else borrowed = 0;
  }
  if (on || speaking()) said = now | 1;
  if (borrowed && !speech_held && !on && !speaking() && said && now - said > 2500) {
    borrowed = 0;
    if (!by_right && sound_ours) { LOG("[sound] that was said: the car's sound goes back to what played before"); radio_pick(1); }
  }
}

static void wishes(void)
{
  if (__atomic_exchange_n(&quiet, 0, __ATOMIC_ACQUIRE)) {                                         /* the session is over */
    __atomic_store_n(&wish_new, 0, __ATOMIC_RELEASE); music_wanted = 0; speech_open = speech_held = 0; info_kept = 0; returned = 0; told_state = 0; lost_at = 0; by_right = 0; resume = 0; borrowed = 0;
    for (int i = 0; i < AA_STREAMS; i++) { ring_set_out(&rings[i], ring_in(&rings[i])); rings[i].playing = rings[i].on = 0; rings[i].dry = 0; }
  }
  if (!sound_ours) __atomic_store_n(&by_right, 0, __ATOMIC_RELEASE);
  if (told_state == AA_FOCUS_GAIN && !sound_ours) { LOG("[sound] another source has the car's sound now"); lost_at = GetTickCount() | 1; __atomic_store_n(&resume, g_set.keep_radio == 2 && !old_unit() && rings[AA_MEDIA].on, __ATOMIC_RELEASE); answer(AA_FOCUS_LOSS, 1); }
  if (returned) {
    returned = 0;
    if (sound_ours && __atomic_exchange_n(&resume, 0, __ATOMIC_ACQ_REL)) {      /* the car's own Android Auto presses play then, and so does this */
      LOG("[sound] this app's sound was chosen in the car again, and music played when it was taken: the phone is told to play");
      session_key(AA_KEY_PLAY);
    }
    if (music_wanted && sound_ours && !borrowed) {      /* borrowed for speech: the phone's music stays where it was */
      if (!sound_claimed() && radio_unasked()) LOG("[sound] the car gives its sound because the app was opened: the phone is not told");
      else { LOG("[sound] the car's sound is ours again"); by_right = 1; answer(AA_FOCUS_GAIN, 1); }
    }
  }
  if (!__atomic_exchange_n(&wish_new, 0, __ATOMIC_ACQUIRE)) return;
  int w = __atomic_load_n(&wish, __ATOMIC_RELAXED);
  LOG("[sound] the phone %s", w == 1 ? "wants the sound" : w == 2 ? "wants the sound for a moment" : w == 3 ? "wants to speak over other sound" : "gives the sound back");
  if (w == 1) {
    int no = (!sound_ours || (!by_right && radio_unasked())) && left_to_car();
    if (no) LOG("[sound] nobody has asked for music here: the car keeps its sound");
    else if (!sound_ours && resources) {
      int r = ask(resources) & 0xFF;
      for (int i = 0; i < (radio_state() == 2 ? 2 : 20) && !sound_ours; i++) Sleep(25);      /* another source is known to play: half a second less until the car is asked to change */
      take(g_set.keep_radio == 2 ? 15000 : 3000);      /* 15 s is what the car's own Android Auto gives the car */
      if (sound_ours) borrowed = 0;                    /* music now: it stays */
      LOG("[sound] asked the car for its sound: %d, it is %s", r, sound_ours ? "ours" : "another's");
    }
    music_wanted = 1;
    by_right = !no && sound_ours;
    if (by_right) returned = 0;                        /* told right here, not a second time */
    answer(by_right ? AA_FOCUS_GAIN : AA_FOCUS_LOSS, 0);
  } else if (w == 2 || w == 3) {
    if (sound_ours) {                                  /* what is allowed has to be heard, also when no music was asked for since the phone came, or since a call */
      speech_open = speech_held = 1;
      answer(w == 2 ? AA_FOCUS_GAIN_TRANSIENT : AA_FOCUS_GUIDANCE, 0);
      return;
    }
    if (g_set.keep_radio && guide_ready()) { answer(w == 2 ? AA_FOCUS_GAIN_TRANSIENT : AA_FOCUS_GUIDANCE, 0); return; }
    if (g_set.keep_radio == 2 && !old_unit() && resources) {      /* no source of the car's own for speech: sooner the radio ends than a direction is not heard */
      ask(resources);
      for (int i = 0; i < 20 && !sound_ours; i++) Sleep(25);
      int theirs = radio_state() == 2;
      if (theirs && !by_right) borrowed = 1;
      take(3000);
      LOG("[sound] speech, and the car's own source for it is not there: the car is asked for its sound, it is %s", sound_ours ? "ours" : "another's");
      if (!sound_ours) borrowed = 0;
      if (sound_ours) { speech_open = speech_held = 1; answer(w == 2 ? AA_FOCUS_GAIN_TRANSIENT : AA_FOCUS_GUIDANCE, 0); return; }
    }      /* heard on the car's own source for directions, over the radio */
    if (g_set.radio_guidance && ask_info && !info_ours) { int r = ask_info(resources) & 0xFF; for (int i = 0; i < 12 && !info_ours; i++) Sleep(25); LOG("[sound] asked the car for its second output: %d, it is %s", r, info_ours ? "ours" : "not ours"); }
    info_kept = info_ours;
    answer(!info_ours ? AA_FOCUS_LOSS : w == 2 ? AA_FOCUS_GAIN_TRANSIENT : AA_FOCUS_GUIDANCE, 0);
  } else {
    if (!sound_ours) music_wanted = 0;                 /* else it is kept, silent: the phone gives it back after every song and direction */
    info_kept = speech_held = 0;
    answer(AA_FOCUS_LOSS, 0);
    if (__atomic_exchange_n(&borrowed, 0, __ATOMIC_ACQ_REL) && !by_right) { LOG("[sound] that was said: the car's sound goes back to what played before"); radio_pick(1); }
  }
}

/* plays until the output is not ours any more, or there is nothing left to say on the second one; 0: it does not work */
static int play_on(int music)
{
  static const DWORD tries[] = { 48000, 44100 };
  HANDLE out = 0;
  int e = 0, result = 1, k;
  u32 written = 0, asked = GetTickCount(), idle = asked, short_of = 0;
  if (music && info_ours && !info_guide) {                            /* what is spoken is mixed into the music from here on: the second output is not held beside it */
    LOG("[sound] the second output is given back, the music has the sound: %d", give_info ? give_info(resources) & 0xFF : -1);
    info_ours = info_kept = 0;
  }
  DWORD device = sound_device(music ? 4 : 3, music ? "music" : "the second output");
  for (k = 0; k < 2; k++) {
    wave_format f = { 1, 2, tries[k], tries[k] * 4, 4, 16, 0 };
    e = w_open(&out, device, &f, 0, 0, 0);
    LOG("[sound] waveOutOpen, device %d, %u Hz: %d (0 is good)", (int)device, tries[k], e);
    if (!e) break;
  }
  if (e) return 0;
  for (int i = 0; i < BUFFERS; i++) {
    memset(&header[i], 0, sizeof header[i]);
    header[i].data = (char *)samples[i];
    header[i].length = FRAMES * 4;
    if ((e = w_prepare(out, &header[i], sizeof header[i]))) { LOGE("[sound] waveOutPrepareHeader: %d", e); w_close(out); return 0; }
    header[i].flags |= DONE;
  }
  if (music && mute) LOG("[sound] mute off: %d", mute(media, 0) & 0xFF);
  for (int i = 0; ; i = (i + 1) % BUFFERS) {
    u32 t = GetTickCount();
    volatile DWORD *flags = &header[i].flags;
    if (written > BUFFERS && (*flags & DONE)) { int all = 1; for (int j = 0; j < BUFFERS; j++) all &= (int)(*(volatile DWORD *)&header[j].flags & DONE); if (all) short_of++; }
    while (!(*flags & DONE)) {
      if (GetTickCount() - t > 3000) { LOGE("[sound] the output has stopped taking anything"); result = 0; goto done; }
      if (music ? !sound_ours : !info_ours) break;
      Sleep(3);
    }
    wishes(); unasked_speech();
    if (music) {
      if (!sound_ours) { speech_open = speech_held = 0; break; }
      if (music_wanted || speech_held || speaking()) idle = GetTickCount();
      if (!music_wanted && (!speech_open || GetTickCount() - idle > 1500)) { speech_open = 0; break; }         /* first: asking again would take the sound back from whoever has just got it */
      if (GetTickCount() - asked > 1000) { ask(resources); asked = GetTickCount(); }      /* takes nothing from anybody: the car's library only tells what it knows, by call4 */
      if (!sound_ours) break;
    } else {
      if (sound_ours || !info_ours) break;
      if (speaking() || info_kept) idle = GetTickCount();
      if (GetTickCount() - idle > 1500) break;
    }
    fill(samples[i], tries[k], music);
    header[i].flags &= ~(DWORD)DONE;
    if ((e = w_write(out, &header[i], sizeof header[i]))) { LOGE("[sound] waveOutWrite: %d", e); result = 0; break; }
    if (++written % 3000 == 0) LOGD("[sound] 30 s played; the output ran dry %u times; holes so far: music %u (%u ms), speech %u (%u ms); waiting: %u, %u, %u frames", short_of, rings[0].holes, rings[0].hole_ms,
                                       rings[1].holes + rings[2].holes, rings[1].hole_ms + rings[2].hole_ms, waiting(0), waiting(1), waiting(2));
  }
done:
  if (w_reset) w_reset(out);
  if (w_unprepare) for (int i = 0; i < BUFFERS; i++) w_unprepare(out, &header[i], sizeof header[i]);
  LOG("[sound] waveOutClose: %d, %u ms were played; holes so far: music %u (%u ms), speech %u (%u ms)", w_close(out), written * 10, rings[0].holes, rings[0].hole_ms, rings[1].holes + rings[2].holes, rings[1].hole_ms + rings[2].hole_ms);
  return result;
}

static DWORD sound_thread(void *unused)
{
  int failed = 0;
  (void)unused;
  Sleep(1200);
  HANDLE dll = dll_load("coredll.dll");
  w_open = dll_function(dll, "waveOutOpen"); w_close = dll_function(dll, "waveOutClose");
  w_prepare = dll_function(dll, "waveOutPrepareHeader"); w_unprepare = dll_function(dll, "waveOutUnprepareHeader");
  w_write = dll_function(dll, "waveOutWrite"); w_reset = dll_function(dll, "waveOutReset");
  int asks = find_owner();
  __atomic_store_n(&owner_ready, 1, __ATOMIC_RELEASE);
  if (!asks) LOGE("[sound] nobody to ask for the car's sound: there will be none");
  else for (int i = 0; i < 6; i++) sound_device(i, "type");
  __atomic_store_n(&ready, asks && w_open && w_close && w_prepare && w_write, __ATOMIC_RELEASE);
  for (;;) {
    WaitForSingleObject(wake, 100);
    if (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) { if (__atomic_exchange_n(&wish_new, 0, __ATOMIC_ACQUIRE)) answer(AA_FOCUS_LOSS, 0); continue; }
    wishes(); unasked_speech();
    int music = sound_ours && (music_wanted || speech_open) && (by_right || speech_open || !radio_unasked()), second = !sound_ours && info_ours && !info_guide;
    if (failed > 5) { music = second = 0; }
    if (music) {
      failed = play_on(1) ? 0 : failed + 1;
      if (!sound_ours) LOG("[sound] stopped, the car is told: %d", stopped(resources) & 0xFF);
    } else if (second) {
      failed = play_on(0) ? 0 : failed + 1;
      if (info_ours && !info_kept) { LOG("[sound] the second output is given back: %d", give_info ? give_info(resources) & 0xFF : -1); info_ours = 0; }
    } else for (int i = 0; i < AA_STREAMS; i++) if (waiting(i) && (i == AA_MEDIA || __atomic_load_n(&voice_way, __ATOMIC_ACQUIRE) == V_MIX)) {      /* nowhere to play it */
      static u32 told;
      if (GetTickCount() - told > 5000) { told = GetTickCount(); LOG("[sound] %s from the phone is not played: the car's sound is another's", names[i]); }
      ring_set_out(&rings[i], ring_in(&rings[i])); rings[i].playing = 0;
    }
    if (failed == 5) { failed++; LOGE("[sound] given up until the app is started again"); }
    if (failed) Sleep(500);
  }
  return 0;
}

/* ---- speech on the car's own source for directions ---- */
#define V_FRAMES 320                                   /* 20 ms at 16000 a second, in one channel, as the car's own Android Auto gives it */
#define V_BUFFERS 8
static void voice_set(int way) { lock_in(&voice_lk); __atomic_store_n(&voice_way, way, __ATOMIC_RELEASE); lock_out(&voice_lk); }
static DWORD voice_device(void)                        /* the wave device called "RG Output". There is no other: the car's second output is granted and then heard nowhere (guide.c) */
{
  HANDLE dll = dll_load("coredll.dll");
  UINT (*count)(void) = dll_function(dll, "waveOutGetNumDevs");
  int (*caps)(UINT, void *, UINT) = dll_function(dll, "waveOutGetDevCaps");
  struct { WORD maker, product; DWORD version; wchar_t name[32]; DWORD formats; WORD channels, reserved; DWORD support; } c;
  UINT n = count && caps ? count() : 0;
  for (UINT i = 0; i < n && i < 16; i++) {
    memset(&c, 0, sizeof c);
    if (caps(i, &c, sizeof c)) continue;
    c.name[31] = 0;
    static const wchar_t want[] = L"RG Output";
    int same = 1;
    for (int j = 0; j < 10; j++) same &= c.name[j] == want[j];
    if (same) { LOGD("[sound] wave device %u is \"RG Output\"", i); return i; }
  }
  LOG("[sound] there is no wave device \"RG Output\" among %u", n);
  return 0xFFFFFFFFu;
}
/* The device's buffers are filled as fast as there is speech, not at the speed of the clock. So a stream is asked only for what it has: 160 ms at its
 * beginning, whole buffers after that, and the rest once nothing more has come for 100 ms. Else it runs dry in the middle of a word, again and again. */
static int own(int s, int *mix)
{
  u32 have = waiting(s), need = rings[s].playing ? rates[s] / 50 + 2 : rates[s] / 25 * 4;
  if (have < need && GetTickCount() - rings[s].last <= 100) return 0;
  return add(s, mix, V_FRAMES, 16000, voice_level());
}

/* Beside the source for directions the unit's Qt has the second output too for an app that speaks, and switches its muting off. Whether a car
 * needs that to be heard on "RG Output" is not known; asked for only if nothing else has it. */
static void beside(int on)
{
  if (on && !info_guide && !info_ours && ask_info && give_info) {
    info_guide = 1;
    LOGD("[sound] asked the car for its second output beside it: %d", ask_info(resources) & 0xFF);
  } else if (!on && info_guide) {
    LOGD("[sound] and that is given back: %d", give_info(resources) & 0xFF);
    info_ours = 0; info_guide = 0;
  }
}

static DWORD voice_thread(void *unused)
{
  static short v_samples[V_BUFFERS][V_FRAMES];
  static wave_header v_header[V_BUFFERS];
  static int mix[V_FRAMES * 2];
  HANDLE out = 0;
  u32 talked = 0, asked = 0, played = 0, prompts = 0, moved = 0, from[2] = { 0, 0 };
  int back = 0, came = 0;                              /* buffers that are not the device's; whether it has ever given one back */
  (void)unused;
  for (;;) {
    int way = voice_way, on = __atomic_load_n(&ready, __ATOMIC_ACQUIRE) && guide_ready();
    u32 now = GetTickCount();
    if (!on && way != V_OWN && way != V_WAITING) { if (way != V_MIX) voice_set(V_MIX); Sleep(200); continue; }
    if (speaking()) talked = now;
    if (way == V_MIX) { if (now - talked > 1500) voice_set(V_IDLE); Sleep(20); continue; }      /* that prompt is over: the next one is asked for again */
    if (way == V_IDLE) {
      if (now != talked) { Sleep(10); continue; }
      if (__atomic_load_n(&mic_on, __ATOMIC_ACQUIRE) || !guide_ask()) { voice_set(V_MIX); continue; }
      beside(1);
      asked = now; voice_set(V_WAITING);
      continue;
    }
    if (way == V_WAITING) {
      int r = __atomic_load_n(&mic_on, __ATOMIC_ACQUIRE) ? 2 : guide_reply(), e = -1;
      if (r == 1) {
        wave_format f = { 1, 1, 16000, 32000, 2, 16, 0 };
        DWORD device = voice_device();
        if (device != 0xFFFFFFFFu) e = w_open(&out, device, &f, 0, 0, 0);
        for (int i = 0; i < V_BUFFERS && !e; i++) {
          memset(&v_header[i], 0, sizeof v_header[i]);
          v_header[i].data = (char *)v_samples[i]; v_header[i].length = V_FRAMES * 2;
          if ((e = w_prepare(out, &v_header[i], sizeof v_header[i]))) { w_close(out); break; }
          v_header[i].flags |= DONE;
        }
        if (!e && mute) LOGD("[sound] mute off for directions: %d", mute(media, 0) & 0xFF);
        if (!e) { if (prompts++ < 200) LOG("[sound] the car's source for directions is ours after %u ms: speech is played there, with the car's volume for it", now - asked); played = 0; back = V_BUFFERS; came = 0; moved = now; from[0] = rings[AA_GUIDANCE].out; from[1] = rings[AA_SPEECH].out; voice_set(V_OWN); continue; }
        out = 0;
      }
      if (r || now - asked > 800) {
        LOG("[sound] the car's source for directions: %s. This prompt is mixed into the music, and it is not asked for again for half a minute", r == 1 ? "its wave device does not open" : r == 2 ? "refused, or the phone listens" : "no answer in 800 ms");
        guide_refused(); guide_give_back(); beside(0); voice_set(V_MIX);
      } else Sleep(5);
      continue;
    }
    /* V_OWN */
    int all = 1, k = -1, any = 0, n = 0, stop = __atomic_load_n(&mic_on, __ATOMIC_ACQUIRE) || !__atomic_load_n(&ready, __ATOMIC_ACQUIRE);
    for (int i = 0; i < V_BUFFERS; i++) { if (*(volatile DWORD *)&v_header[i].flags & DONE) { n++; if (k < 0) k = i; } else all = 0; }
    if (n > back) came = 1;
    if (n != back || all) moved = now;
    back = n;
    if (!stop && now - moved > 1000) {                 /* all of it together is 160 ms: the car takes the samples and plays nothing. Without this it waited for ever, and every direction after it was lost */
      LOGE("[sound] the car's source for directions has stopped playing: speech is mixed into the music until the setting is chosen anew");
      guide_silent(); stop = 1;
      if (!came) {                                     /* nothing of it was heard: from the beginning, then */
        lock_in(&lk);
        for (int s = 0; s < 2; s++) { ring *r = &rings[s ? AA_SPEECH : AA_GUIDANCE]; if (ring_in(r) - from[s] <= RING) { ring_set_out(r, from[s]); r->playing = 0; } }
        lock_out(&lk);
      }
    }
    if (k >= 0 && !stop) {
      memset(mix, 0, sizeof mix);
      lock_in(&voice_lk); any = own(AA_GUIDANCE, mix) | own(AA_SPEECH, mix); lock_out(&voice_lk);
      if (any) {
        for (int i = 0; i < V_FRAMES; i++) v_samples[k][i] = (short)(mix[2 * i] > 32767 ? 32767 : mix[2 * i] < -32768 ? -32768 : mix[2 * i]);
        v_header[k].flags &= ~(DWORD)DONE;
        if (w_write(out, &v_header[k], sizeof v_header[k])) { LOGE("[sound] the source for directions takes nothing"); stop = 1; } else { played += 20; back--; }
      }
    }
    if (stop || (all && !any && now - talked > 1500)) {      /* said, or the phone listens now: the rest of it is mixed */
      if (w_reset) w_reset(out);
      if (w_unprepare) for (int i = 0; i < V_BUFFERS; i++) w_unprepare(out, &v_header[i], sizeof v_header[i]);
      w_close(out); out = 0;
      guide_give_back(); beside(0);
      LOGD("[sound] %u ms of speech were played on the car's source for directions", played);
      voice_set(stop ? V_MIX : V_IDLE);
      continue;
    }
    Sleep(any ? 2 : 8);
  }
}

void sound_focus(int w) { __atomic_store_n(&wish, w, __ATOMIC_RELAXED); __atomic_store_n(&wish_new, 1, __ATOMIC_RELEASE); if (wake) SetEvent(wake); }
void sound_quiet(void) { __atomic_store_n(&quiet, 1, __ATOMIC_RELEASE); if (wake) SetEvent(wake); }
void sound_start(void)
{
  lock_init(&lk); lock_init(&voice_lk);
  wake = CreateEventW(0, 0, 0, 0);
  thread_start("sound", sound_thread, 0, 0, 235);
  thread_start("voice", voice_thread, 0, 0, 235);
}

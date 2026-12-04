/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
/*
 * LITTLE DRUMMER – a drum machine built with VIBE FM SDK 29.
 *
 *   MIDI mode (default): each of the 16 pads holds one Standard MIDI File beat,
 *                        loaded from host media or dropped onto the host window.
 *                        Pressing a pad toggles that beat; a beat plays the kit.
 *                        Another pad waits for the playing beat to reach its
 *                        loop end, then takes over from frame zero.
 *   SAMPLE mode:          pressing a pad (or any MIDI note / keyboard key) hits
 *                        the loaded drum kit directly.
 *   BEAT mode:            pads toggle audio loop decks.
 *   SEQUENCER mode:       pads select sequencer lanes.
 *
 * Kits are WAV samples read from host media into 16 GM drum slots; a synthesised
 * fallback kit means keys, pads and the four built-in beats work immediately.
 * Two flows: media, storage, drawing and events never touch vibe_on_audio.
 */
#include "vibe.h"
#include "vibe_gfx.h"
#include "vibe_dsp.h"
#include "ld.h"
#include "kit.h"
#include "beats.h"
#include "fx.h"
#include "ld_fm.h"
#include "ld_opl3.h"
#include "patches.h"
#include "seq.h"
#include "loops.h"

VIBE_PARALLEL_AUDIO

/* BAR-FLY / BAR-ROCK / FUNKY-TRAIN house palette. */
#define C_BG      0x100C14
#define C_PANEL   0x1D1428
#define C_PANEL2  0x2A1B39
#define C_ACC     0xFF9F1C
#define C_GOLD    0xF2C14E
#define C_CREAM   0xFFF0D0
#define C_AVO     0x8FA44B
#define C_VIOLET  0xB987FF
#define C_BLUE    0x46B6FF
#define C_RED     0xE04A4A
#define C_MUTED   0xA08DB5

enum {
  P_VOLUME = 0, P_PAD_MODE, P_SELECT_PAD, P_KIT_SLOT, P_TEMPO, P_SWING,
  P_HUMANIZE, P_KIT_GAIN, P_BRIGHT, P_DRIVE, P_COMP, P_REVERB, P_DELAY,
  P_WIDTH, P_TEMPO_SYNC,
  /* Permanent new ids, appended after the shipped 0..14. */
  P_PAD_SOURCE, P_PAD_PRESET, P_LOOP_GAIN, P_LOOP_FADE, P_LOOP_RATE,
  P_LOOP_SYNC, P_SEQ_PATTERN, P_SEQ_LANE, P_SEQ_STEP, P_SEQ_VELOCITY,
  P_CROP_START, P_CROP_END, P_PAD_NOTE0,
  P_PAD_LANE0 = P_PAD_NOTE0 + LD_PADS,
  P_SEQ_LANE_ENABLE0 = P_PAD_LANE0 + LD_PADS,
  P_COUNT = P_SEQ_LANE_ENABLE0 + LD_SEQ_LANES
};

static const char *const MODE_CHOICES[4] = { "MIDI", "SAMPLE", "BEAT", "SEQUENCER" };
static const char *const SYNC_CHOICES[2] = { "FILE", "DAW" };
static const char *const SOURCE_CHOICES[5] = { "SAMPLE", "SYNTH", "DX2", "DX6", "OPL3" };
static const char *const LOOP_SYNC_CHOICES[3] = { "OFF", "BEAT", "BAR" };
static const char *const ENABLE_CHOICES[2] = { "OFF", "ON" };
static const char *const PATTERN_CHOICES[16] = {
  "1", "2", "3", "4", "5", "6", "7", "8",
  "9", "10", "11", "12", "13", "14", "15", "16"
};
static const char *const PAD_CHOICES[16] = {
  "PAD 1", "PAD 2", "PAD 3", "PAD 4", "PAD 5", "PAD 6", "PAD 7", "PAD 8",
  "PAD 9", "PAD 10", "PAD 11", "PAD 12", "PAD 13", "PAD 14", "PAD 15", "PAD 16"
};

#define PV(i,n,mi,ma,de,u) { i,n,mi,ma,de,u,0,0 }
#define PE(i,n,mi,ma,de,u,st,ch) { i,n,mi,ma,de,u,st,ch }
static vibe_param PARAMS[P_COUNT] = {
  PV("volume", "Volume", 0.0f, 1.5f, 0.9f, ""),
  PE("pad_mode", "Pads", 0.0f, 3.0f, 0.0f, "", 4, MODE_CHOICES),
  PE("selected_pad", "Pad", 0.0f, 15.0f, 0.0f, "", 16, PAD_CHOICES),
  PE("kit_slot", "Kit slot", 0.0f, 15.0f, 0.0f, "", 16, LD_KIT_NAME),
  PV("tempo", "Tempo", 40.0f, 240.0f, 112.0f, "BPM"),
  PV("swing", "Swing", 0.0f, 0.6f, 0.0f, ""),
  PV("humanize", "Humanize", 0.0f, 0.5f, 0.0f, ""),
  PV("kit_gain", "Kit level", 0.0f, 1.5f, 1.0f, ""),
  PV("brightness", "Brightness", 0.0f, 1.0f, 0.62f, ""),
  PV("drive", "Tape drive", 0.0f, 1.0f, 0.18f, ""),
  PV("compression", "Bus comp", 0.0f, 1.0f, 0.32f, ""),
  PV("reverb", "Room", 0.0f, 1.0f, 0.22f, ""),
  PV("delay", "Echo", 0.0f, 1.0f, 0.14f, ""),
  PV("width", "Width", 0.0f, 1.0f, 0.35f, ""),
  PE("tempo_sync", "Tempo source", 0.0f, 1.0f, 1.0f, "", 2, SYNC_CHOICES),
  PE("pad_source", "Kit sound", 0.0f, 4.0f, 0.0f, "", 5, SOURCE_CHOICES),
  PE("pad_preset", "Preset", 0.0f, 15.0f, 0.0f, "", 16, LD_GM_KIT_NAME),
  PV("loop_gain", "Loop level", 0.0f, 1.5f, 0.9f, ""),
  PV("loop_fade", "Loop fade", 0.002f, 0.5f, 0.03f, "s"),
  PV("loop_rate", "Loop rate", 0.25f, 4.0f, 1.0f, "x"),
  PE("loop_sync", "Loop sync", 0.0f, 2.0f, 0.0f, "", 3, LOOP_SYNC_CHOICES),
  PE("seq_pattern", "Pattern", 0.0f, 15.0f, 0.0f, "", 16, PATTERN_CHOICES),
  PE("seq_lane", "Lane", 0.0f, 15.0f, 0.0f, "", 16, LD_KIT_NAME),
  PV("seq_step", "Beat", 0.0f, 15.0f, 0.0f, ""),
  PV("seq_velocity", "Velocity", 1.0f, 127.0f, 100.0f, ""),
  PV("crop_start", "Crop start", 0.0f, 256000.0f, 0.0f, "f"),
  PV("crop_end", "Crop end", 0.0f, 256000.0f, 256000.0f, "f")
};

/* Note-learn parameters are generated in vibe_on_init from defaults 36..51 so
 * their permanent string ids are pad_note_1 ... pad_note_16. */
static char note_id[LD_PADS][16], note_name[LD_PADS][16];
static const char *note_id_p[LD_PADS], *note_name_p[LD_PADS];
static char lane_id[LD_PADS][16], lane_name[LD_PADS][24];
static char lane_enable_id[LD_SEQ_LANES][24], lane_enable_name[LD_SEQ_LANES][24];
static const char *lane_id_p[LD_PADS], *lane_name_p[LD_PADS];
static const char *lane_enable_id_p[LD_SEQ_LANES], *lane_enable_name_p[LD_SEQ_LANES];
static void audio_trigger(int note, int vel, float pan);
static void service_wave(void);
static int scpy(char *d, const char *s, int max);
static int scat(char *d, const char *s, int max);

static const char *GROUPS[P_COUNT] = {
  "A · PADS", "A · PADS", "A · PADS", "B · KIT", "C · BEAT", "C · BEAT", "C · BEAT",
  "B · KIT", "B · KIT", "D · FX", "D · FX", "E · SPACE", "E · SPACE", "D · FX", "C · BEAT",
  "B · KIT", "B · KIT", "F · LOOPS", "F · LOOPS", "F · LOOPS", "F · LOOPS",
  "G · SEQ", "G · SEQ", "G · SEQ", "G · SEQ", "F · LOOPS", "F · LOOPS"
  /* the 16 note-learn groups are filled in vibe_on_init */
};

static const vibe_card CARDS[] = {
  { "PADS", 5, "16 pads · F1 switches MIDI / SAMPLE / BEAT / SEQ" },
  { "KIT", 4, "Load WAVs, pick SAMPLE / SYNTH / DX2 / DX6 / OPL3 per slot" },
  { "BEAT", 7, "Load a .mid onto a pad, then press it" },
  { "FX", 6, "Tape, comp, phase, chorus, tone" },
  { "SPACE", 6, "Room and echo" },
  { "LOOPS", 7, "BEAT-NICK decks, note learn, waveform crop, DAW sync" },
  { "SEQ", 7, "16 patterns, 16 beats in 4 bars, 8 lanes per page, REC from pads" }
};

static const char *const HELP[] = {
  "KEYS", "SAMPLE: hit the kit · MIDI / BEAT: trigger pads by note",
  "PADS", "MIDI: toggle beat · SAMPLE: hit kit · BEAT: toggle loop · SEQ: select lane",
  "F1", "MIDI / SAMPLE / BEAT / SEQUENCER mode", "F2", "load file / in SEQ: pattern to pad",
  "F3", "play selected / on LOOP: note learn", "F4", "stop all / on LOOP: clear deck",
  "F5", "save state, patches and sequencer", "F6", "next page",
  "K1-K6", "SOUND · KIT · BEAT · LOOP · FX · SEQ", "E1-E4", "the four values on screen",
  "A / B", "previous / next pad or pattern bank", "DATA", "choose in a list, pad or beat",
  "ENTER", "open a file / toggle pad / toggle beat", "RETURN", "up a folder / back to SOUND",
  "PLAY / STOP", "play / stop the selected source", "REC", "on SEQ: arm live pad / note recording",
  "HOME", "this overview"
};

enum { UI_SOUND, UI_KIT, UI_BEAT, UI_LOOP, UI_FX, UI_MIX, UI_SEQ, UI_N };
#define TAB_X 6
#define TAB_STEP 67
#define TAB_W 63
#define SEQ_X 42                         /* beat grid starts after the lane labels */
#define SEQ_Y 128
#define SEQ_BEAT_W 27
#define SEQ_LANE_H 17
#define SEQ_VIEW_LANES 8                 /* 16 lanes shown as two pages of eight */
static const char *const PAGE_NAME[UI_N] = {
  "SOUND", "KIT", "BEAT", "LOOP", "FX", "MIX", "SEQ"
};
static const int K_PAGE[6] = { UI_SOUND, UI_KIT, UI_BEAT, UI_LOOP, UI_FX, UI_SEQ };
static const char *const K_LABEL[6] = { "SOUND", "KIT", "BEAT", "LOOP", "FX", "SEQ" };
static const char *const F_LABEL[6] = { "MODE", "LOAD", "PLAY", "STOP", "SAVE", "NEXT" };
static const int PAGE_PARAM[UI_N][4] = {
  { P_VOLUME, P_PAD_MODE, P_SELECT_PAD, P_TEMPO },
  { P_KIT_SLOT, P_PAD_SOURCE, P_PAD_PRESET, P_KIT_GAIN },
  { P_SELECT_PAD, P_TEMPO, P_SWING, P_HUMANIZE },
  { P_SELECT_PAD, P_LOOP_GAIN, P_LOOP_RATE, P_LOOP_SYNC },
  { P_DRIVE, P_COMP, P_BRIGHT, P_WIDTH },
  { P_VOLUME, P_KIT_GAIN, P_REVERB, P_DELAY },
  { P_SEQ_PATTERN, P_SEQ_LANE, P_SEQ_STEP, P_SEQ_VELOCITY }
};
static const char *const ENC_NAME[4] = { "VALUE 1", "VALUE 2", "VALUE 3", "VALUE 4" };

/* ---- cross-flow, single-writer values -------------------------------------------------------------- */
static float sr;
static volatile int pv[P_COUNT];
static volatile int pad_run[LD_PADS];       /* audio -> control: which beats are playing */
static volatile int pad_queued;             /* audio -> control: pad waiting for the loop end, or -1 */
static volatile int pad_hit[LD_PADS];       /* audio -> control */
static volatile int pad_pos[LD_PADS];       /* audio -> control, 0..1000 */
static volatile int active_buf[LD_PADS];    /* control -> audio */
static volatile int seen_buf[LD_PADS];      /* audio -> control */
static volatile int peak_l, peak_r;         /* audio -> control */

static ld_beat beats[LD_BEAT_BUFS][LD_PADS];
static int ui_page, help, draw_tick, status_pending, seq_arm;
static int pad_flash[LD_PADS], last_hit[LD_PADS], meter_l, meter_r;
static char beat_name[LD_PADS][44];
static char kit_file_name[LD_KITS][48];
static int sample_reset_slot = -1;
static int learn_slot = -1;                  /* LOOP page: next note is assigned */
static int loop_dec_active, loop_zip_active;  /* incremental loop decode / ZIP import */
static int wave_ready, wave_msg_len, wave_msg_pending;
static int8_t hw_wave[BN_WAVE_BUCKETS * 4];
static uint8_t wave_msg[10 + BN_WAVE_BUCKETS * 4];

/* ---- event queue: control -> audio ------------------------------------------------------------------ */
enum { Q_NOTE = 1, Q_START, Q_STOP, Q_ALLSTOP, Q_TOGGLE, Q_LOOP };
static volatile uint8_t q_type[LD_QUEUE], q_note[LD_QUEUE], q_vel[LD_QUEUE];
static volatile int qw, qr;

static int aget(const volatile int *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void aset(volatile int *p, int v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static void sync_patch_params(void);
static int scaled(float v) { return (int)(v * 1000.0f + (v >= 0 ? 0.5f : -0.5f)); }
static float q1000(int i) { return (float)aget(&pv[i]) * 0.001f; }
static int selpad(void) { int p = (int)q1000(P_SELECT_PAD); return p < 0 ? 0 : (p >= LD_PADS ? LD_PADS - 1 : p); }
static int drum_mode(void)
{
  int m = (int)(q1000(P_PAD_MODE) + 0.5f);
  return m == 1;
}
static int loop_mode(void)
{
  int m = (int)(q1000(P_PAD_MODE) + 0.5f);
  return m == 2;
}
static int seq_mode(void)
{
  int m = (int)(q1000(P_PAD_MODE) + 0.5f);
  return m == 3;
}
static int param_i(int i) { return (int)(q1000(i) + 0.5f); }
static int pad_instrument_lane(int pad)
{
  int lane;
  if (pad < 0 || pad >= LD_PADS) return 0;
  lane = seq_mode() ? param_i(P_PAD_LANE0 + pad) :
         ld_kit_slot_for_note(ld_kit_pad_note(pad));
  return lane < 0 || lane >= LD_SEQ_LANES ? 0 : lane;
}
static int param_is_int(int p)
{
  return p == P_TEMPO || p == P_SELECT_PAD || p == P_KIT_SLOT ||
         p == P_PAD_PRESET || p == P_SEQ_PATTERN || p == P_SEQ_LANE ||
         p == P_SEQ_STEP || p == P_SEQ_VELOCITY || p == P_CROP_START ||
         p == P_CROP_END || (p >= P_PAD_NOTE0 && p < P_COUNT);
}
/* Crop detents follow the loop length; notes, steps and velocities are integer. */
static float edit_step(int p)
{
  int frames;
  if (p == P_CROP_START || p == P_CROP_END) {
    frames = bn_loop_frames(selpad());
    if (frames > 0) {
      float step = (float)frames / 128.0f;
      return step < 1.0f ? 1.0f : step;
    }
  }
  if (param_is_int(p) || PARAMS[p].steps > 1) return 1.0f;
  return (PARAMS[p].max - PARAMS[p].min) / 100.0f;
}
static int patch_slot(void)
{
  int slot = param_i(P_KIT_SLOT);
  if (slot < 0 || slot >= LD_PATCH_SLOTS) slot = 0;
  return slot;
}
static const char *f_label(int i)
{
  if (ui_page == UI_LOOP && i == 2) return "LEARN";
  if (ui_page == UI_LOOP && i == 3) return "CLEAR";
  if (ui_page == UI_SEQ && i == 1) return "TOPAD";
  if (ui_page == UI_SEQ && i == 2) return ld_seq_playing() ? "PAUSE" : "PLAY";
  if (ui_page == UI_SEQ && i == 3) return "FMPAD";
  return F_LABEL[i];
}
static int label_page = -1;
static void refresh_labels(void)
{
  char b[8];
  int i;
  if (label_page == ui_page) return;
  for (i = 0; i < 6; i++) {
    scpy(b, f_label(i), sizeof b);
    vibe_label(VB_F1 + i, b);
  }
  label_page = ui_page;
}

static void post(int type, int note, int vel)
{
  int w = qw, n = (w + 1) % LD_QUEUE;
  if (n == qr) return;
  q_type[w] = (uint8_t)type; q_note[w] = (uint8_t)note; q_vel[w] = (uint8_t)(vel < 0 ? 0 : vel > 127 ? 127 : vel);
  VIBE_RELEASE();
  qw = n;
}

static void set_param(int i, float v, int from_host)
{
  const vibe_param *p;
  if (i < 0 || i >= P_COUNT) return;
  p = &PARAMS[i];
  if (v < p->min) v = p->min;
  if (v > p->max) v = p->max;
  if (p->steps > 1) {
    float span = p->max - p->min;
    v = p->min + (float)((int)((v - p->min) / span * (p->steps - 1) + 0.5f)) * span / (float)(p->steps - 1);
  }
  aset(&pv[i], scaled(v));
  if (i == P_SELECT_PAD) {
    /* Pads are the short way to a kit slot: selecting one targets its patch. */
    int slot = pad_instrument_lane(param_i(P_SELECT_PAD));
    if (param_i(P_KIT_SLOT) != slot) {
      aset(&pv[P_KIT_SLOT], scaled((float)slot));
      vibe_param_set(P_KIT_SLOT, (float)slot);
    }
    if (seq_mode()) set_param(P_SEQ_LANE, (float)slot, 0);
    sync_patch_params();
  } else if (i >= P_PAD_LANE0 && i < P_SEQ_LANE_ENABLE0 &&
             seq_mode() && i - P_PAD_LANE0 == selpad()) {
    int lane = param_i(i);
    set_param(P_SEQ_LANE, (float)lane, 0);
    set_param(P_KIT_SLOT, (float)lane, 0);
  } else if (i == P_KIT_SLOT) {
    sync_patch_params();
  }
  if (i == P_PAD_SOURCE || i == P_PAD_PRESET)
    ld_patch_set_factory(patch_slot(), param_i(P_PAD_SOURCE), param_i(P_PAD_PRESET));
  if (!from_host) vibe_param_set(i, v);
  (void)from_host;
}

/* ---- media browser / loader (control flow only) ---------------------------------------------------- */
enum { R_IDLE, R_MIDI, R_WAV_HEADER, R_WAV_SKIP, R_WAV_DATA,
       R_ZIP_STAT, R_ZIP_TAIL, R_ZIP_CD, R_ZIP_LOCAL, R_ZIP_MANIFEST, R_LOOP_DATA };
enum { LOAD_NONE, LOAD_BEAT, LOAD_KIT, LOAD_LOOP };
static char srcs[1024], cur[VIBE_MEDIA_PATH], lines[24][128], status[96], dropped_path[VIBE_MEDIA_PATH];
static char load_name[48], rpath[VIBE_MEDIA_PATH];
static int nsrc, nlines, sel, top, src_want, list_want, rstate, parse_wait;
static int load_kind, load_slot, dropped_wait, loop_is_zip;
static uint64_t roff, wav_skip;
static uint8_t filebuf[LD_MIDI_MAX];
static int file_len;
static uint8_t whead[4096];
static int whead_len, wav_rate, wav_ch, wav_bits, wav_tag, wav_frames, wav_carry_n, dropped_pad;
static uint8_t wav_carry[16];

/* Editor uploads (SDK 16): the custom page unpacks a ZIP and streams each WAV
 * or .mid here in <= 2048-byte chunks.  The staging buffer lives in the control
 * flow; the kit slot itself is handed over with ld_kit_sample_begin/commit. */
#define LD_UPLOAD_MIN   (LD_SAMPLE_MAX * 4 + 8192)  /* 32-bit stereo sample + WAV headers */
#define LD_UPLOAD_MAX   (LD_UPLOAD_MIN > BN_UPLOAD_MAX ? LD_UPLOAD_MIN : BN_UPLOAD_MAX)
#define LD_UPLOAD_CHUNK 2048
enum { UP_NONE = 0, UP_KIT = 1, UP_BEAT = 2, UP_LOOP = 3 };
static uint8_t up_data[LD_UPLOAD_MAX];
static int up_len, up_off, up_slot, up_kind, up_active, upload_wait, up_quiet;
static char up_name[48];

/* ZIP packages read straight from host media (stored entries only).  The
 * Editor can inflate deflated ZIPs; the firmware reads the central directory,
 * a small manifest and then streams each entry into the existing MIDI / WAV
 * loaders.  Nothing here allocates and nothing touches the audio flow. */
#define LD_ZIP_MAX_ENTRIES 32
#define LD_ZIP_NAME_MAX    48
#define LD_ZIP_TAIL        16384
#define LD_ZIP_CD_MAX      16384
#define LD_ZIP_MANIFEST    4096
#define LD_ZIP_MAX_BYTES   (32u * 1024u * 1024u)

typedef struct {
  uint32_t local;                 /* local file header offset */
  uint32_t data;                  /* entry data offset, once the header is read */
  uint32_t comp, raw;
  uint16_t method, name_len;
} ld_zent;

static ld_zent zent[LD_ZIP_MAX_ENTRIES];
static int zn;
static char znames[LD_ZIP_MAX_ENTRIES][LD_ZIP_NAME_MAX];
static uint8_t ztail[LD_ZIP_TAIL], zcd[LD_ZIP_CD_MAX], zlocal[30];
static int ztail_len, zcd_size, zcd_got, zlocal_got, zentries;
static uint64_t zoff, zfile_size, zcd_end;
static uint32_t zrem;
static int zactive, zcursor, zentry, ztarget, znext_state, ztype, zseq;
static int zn_pad, zn_slot;
static char zpadfile[LD_PADS][LD_ZIP_NAME_MAX];
static char zslotfile[LD_KITS][LD_ZIP_NAME_MAX];

static int zopen(const char *path, int pad);

static int scpy(char *d, const char *s, int max)
{
  int n = 0;
  while (s && s[n] && n < max - 1) { d[n] = s[n]; n++; }
  d[n] = 0;
  return n;
}
static int scat(char *d, const char *s, int max)
{
  int n = 0;
  while (d[n]) n++;
  return n + scpy(d + n, s, max - n);
}
static const char *field(const char *l, int k)
{
  while (k-- > 0) { while (*l && *l != '\t') l++; if (*l) l++; }
  return l;
}
static int is_dir(int i) { return i >= 0 && i < nlines && lines[i][0] == 'd'; }
static const char *name_of(int i) { return i >= 0 && i < nlines ? field(lines[i], 2) : ""; }
static int has_ext(const char *p, const char *e)
{
  int n = 0, m = 0;
  while (p[n]) n++;
  while (e[m]) m++;
  return n >= m && strcmp(p + n - m, e) == 0;
}
static int has_ext_i(const char *p, const char *e)
{
  int n = 0, m = 0, i;
  while (p[n]) n++;
  while (e[m]) m++;
  if (n < m) return 0;
  for (i = 0; i < m; i++) {
    char a = p[n - m + i], b = e[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
    if (a != b) return 0;
  }
  return 1;
}
static int loop_file(const char *p)
{
  return has_ext_i(p, ".wav") || has_ext_i(p, ".mp3") || has_ext_i(p, ".flac") ||
         has_ext_i(p, ".aif") || has_ext_i(p, ".aiff") ||
         has_ext_i(p, ".rex") || has_ext_i(p, ".rex2") || has_ext_i(p, ".zip");
}

static void set_status(const char *s) { scpy(status, s, sizeof status); }

/* Pad transport is exclusive: starting one stops every other beat. */
static void stop_pad(int pad);
static void stop_all(void);
static void start_pad(int pad);

static void open_sel(void)
{
  if (!cur[0]) {
    if (sel < 0 || sel >= nsrc) return;
    scpy(cur, lines[sel], sizeof cur);
    for (char *c = cur; *c; c++) if (*c == '\t') { *c = 0; break; }
    list_want = 1; sel = top = 0;
    return;
  }
  if (sel < 0 || sel >= nlines) return;
  scpy(rpath, cur, sizeof rpath); scat(rpath, "/", sizeof rpath); scat(rpath, name_of(sel), sizeof rpath);
  if (is_dir(sel)) { scpy(cur, rpath, sizeof cur); list_want = 1; sel = top = 0; return; }
  if (loop_mode() && loop_file(rpath)) {
    load_kind = LOAD_LOOP; load_slot = selpad(); loop_is_zip = has_ext_i(rpath, ".zip");
    rstate = R_LOOP_DATA; file_len = 0; roff = 0;
    scpy(load_name, name_of(sel), sizeof load_name);
    set_status("reading loop file");
  } else if (has_ext(rpath, ".mid") || has_ext(rpath, ".midi")) {
    load_kind = LOAD_BEAT; load_slot = selpad(); rstate = R_MIDI; parse_wait = 0;
    file_len = 0; roff = 0; scpy(load_name, name_of(sel), sizeof load_name);
    set_status("reading MIDI beat");
  } else if (has_ext(rpath, ".zip")) {
    scpy(load_name, name_of(sel), sizeof load_name);
    zopen(rpath, selpad());
  } else if (has_ext(rpath, ".wav")) {
    load_kind = LOAD_KIT; load_slot = (int)q1000(P_KIT_SLOT);
    if (load_slot < 0 || load_slot >= LD_KITS) load_slot = 0;
    rstate = R_WAV_HEADER; whead_len = 0; roff = 0; parse_wait = 0;
    scpy(load_name, name_of(sel), sizeof load_name);
    ld_kit_sample_begin(load_slot);
    set_status("reading drum sample");
  } else {
    set_status("needs a .mid or .wav file");
  }
}

static void up(void)
{
  int n = 0;
  while (cur[n]) n++;
  while (n > 0 && cur[n - 1] != '/') n--;
  if (n > 0) cur[n - 1] = 0; else { cur[0] = 0; src_want = 1; }
  list_want = 1; sel = top = 0;
}

static int publish_beat(int slot, const ld_beat *src, const char *name, int autoplay)
{
  int dst;
  if (slot < 0 || slot >= LD_PADS) return 0;
  /* Wait until the audio flow has caught up with the last buffer swap. */
  if (aget(&seen_buf[slot]) != aget(&active_buf[slot])) return 0;
  dst = 1 - aget(&active_buf[slot]);
  memcpy(&beats[dst][slot], src, sizeof *src);
  VIBE_RELEASE();
  aset(&active_buf[slot], dst);
  scpy(beat_name[slot], name ? name : "BEAT", sizeof beat_name[slot]);
  if (autoplay) {
    start_pad(slot);
    set_status("beat loaded - pad is playing");
  } else {
    post(Q_STOP, slot, 0);
    set_status("beat loaded - press pad to play");
  }
  return 1;
}

static int wav_le16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint32_t wav_le32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- ZIP packages: central directory, manifest, stored entries --------------------------------------- */
static int zfind_text(const char *s, int n, const char *key)
{
  int i, k = 0;
  while (key[k]) k++;
  for (i = 0; i + k <= n; i++) if (!memcmp(s + i, key, k)) return i;
  return -1;
}

static int zjson_value(const char *key, char *out, int max)
{
  int n = (int)strlen((const char *)filebuf), at, j = 0;
  char quoted[64];
  scpy(quoted, "\"", sizeof quoted); scat(quoted, key, sizeof quoted); scat(quoted, "\"", sizeof quoted);
  at = zfind_text((const char *)filebuf, n, quoted);
  if (at < 0) return 0;
  at += (int)strlen(quoted);
  while (at < n && (filebuf[at] == ':' || filebuf[at] == ' ' || filebuf[at] == '\n' || filebuf[at] == '\r' || filebuf[at] == '\t')) at++;
  if (at < n && filebuf[at] == '"') {
    at++;
    while (at < n && filebuf[at] != '"' && j < max - 1) out[j++] = (char)filebuf[at++];
  } else {
    while (at < n && filebuf[at] != ',' && filebuf[at] != '}' && filebuf[at] != '\n' &&
           filebuf[at] != ' ' && filebuf[at] != '\t' && j < max - 1) out[j++] = (char)filebuf[at++];
  }
  out[j] = 0;
  return j > 0;
}

static void zreset(void)
{
  zn = 0; ztail_len = 0; zcd_size = 0; zcd_got = 0; zlocal_got = 0; zentries = 0;
  zoff = 0; zfile_size = 0; zrem = 0;
  zactive = 0; zcursor = 0; zentry = -1; ztarget = 0; znext_state = R_IDLE; ztype = 0;
  zn_pad = 0; zn_slot = 0;
  memset(zpadfile, 0, sizeof zpadfile);
  memset(zslotfile, 0, sizeof zslotfile);
  memset(znames, 0, sizeof znames);
  memset(zent, 0, sizeof zent);
}

static int zname_set(int idx, const uint8_t *p, int len)
{
  int start = 0, n = len, j = 0;
  while (start < n && (p[start] == '/' || p[start] == '\\')) start++;
  while (start < n && j < LD_ZIP_NAME_MAX - 1) {
    char c = (char)p[start++];
    if (c == '/' || c == '\\') break;
    znames[idx][j++] = c;
  }
  znames[idx][j] = 0;
  if (!znames[idx][0] || !strcmp(znames[idx], ".DS_Store") || !strncmp(znames[idx], "._", 2)) return 0;
  return 1;
}

static int zfind_name(const char *name)
{
  int i;
  for (i = 0; i < zn; i++) if (!strcmp(znames[i], name)) return i;
  return -1;
}

static int zhas_ext_i(int i, const char *ext)
{
  const char *n = znames[i];
  int a = 0, b = 0;
  while (n[a]) a++;
  while (ext[b]) b++;
  return a >= b && !strcmp(n + a - b, ext);
}

static int zinfer_type(void)
{
  int midi = 0, wav = 0, i;
  for (i = 0; i < zn; i++) {
    if (zhas_ext_i(i, ".mid") || zhas_ext_i(i, ".midi")) midi++;
    else if (zhas_ext_i(i, ".wav")) wav++;
  }
  if (midi && !wav) return 1;
  if (wav && !midi) return 2;
  return 3;
}

static void zparse_manifest(void)
{
  char v[64];
  int i;
  filebuf[file_len < LD_ZIP_MANIFEST ? file_len : LD_ZIP_MANIFEST] = 0;
  ztype = 0;
  if (zjson_value("type", v, sizeof v) || zjson_value("kind", v, sizeof v) || zjson_value("package", v, sizeof v)) {
    if (strncmp(v, "kit", 3) == 0 || strncmp(v, "drum", 4) == 0 || strncmp(v, "sample", 6) == 0) ztype = 2;
    else if (strncmp(v, "midi", 4) == 0 || strncmp(v, "beat", 4) == 0 || strncmp(v, "pattern", 7) == 0) ztype = 1;
  }
  for (i = 0; i < LD_PADS; i++) {
    char key[8];
    scpy(key, "pad", sizeof key); scat(key, vg_itoa(i + 1, v), sizeof key);
    if (zjson_value(key, zpadfile[i], LD_ZIP_NAME_MAX)) zn_pad++;
  }
  for (i = 0; i < LD_KITS; i++) {
    char key[8];
    scpy(key, "slot", sizeof key); scat(key, vg_itoa(i + 1, v), sizeof key);
    if (zjson_value(key, zslotfile[i], LD_ZIP_NAME_MAX)) zn_slot++;
  }
  if (!ztype) ztype = zn_pad ? 1 : zn_slot ? 2 : zinfer_type();
}

static int zbegin_entry(int idx, int state, int target)
{
  if (idx < 0 || idx >= zn) return 0;
  zentry = idx; ztarget = target; znext_state = state;
  zlocal_got = 0; zoff = zent[idx].local; zrem = 0;
  rstate = R_ZIP_LOCAL;
  return 1;
}

static int zpad_from_name(const char *n)
{
  int i = 0, value = 0, found = 0;
  while (n[i] && i < 48) {
    if (n[i] >= '0' && n[i] <= '9') {
      value = value * 10 + (n[i] - '0'); found = 1;
      if (value > 99) { found = 0; break; }
    } else if (found) break;
    i++;
  }
  if (!found) return -1;
  return value >= 1 && value <= 16 ? value - 1 : (value >= 0 && value < 16 ? value : -1);
}

static int zchoose_next(void)
{
  int i;
  while (zcursor < zn) {
    i = zcursor++;
    if (ztype == 1 && !(zhas_ext_i(i, ".mid") || zhas_ext_i(i, ".midi"))) continue;
    if (ztype == 2 && !zhas_ext_i(i, ".wav")) continue;
    if (ztype == 3 && !(zhas_ext_i(i, ".mid") || zhas_ext_i(i, ".midi") || zhas_ext_i(i, ".wav"))) continue;
    if (ztype != 2 && zn_pad) {
      for (int p = 0; p < LD_PADS; p++) if (!strcmp(zpadfile[p], znames[i])) {
        scpy(load_name, znames[i], sizeof load_name);
        return zbegin_entry(i, R_MIDI, p);
      }
      continue;                       /* a manifest with pads loads only its mappings */
    }
    if (ztype != 1 && zn_slot) {
      for (int s = 0; s < LD_KITS; s++) if (!strcmp(zslotfile[s], znames[i])) {
        scpy(load_name, znames[i], sizeof load_name);
        return zbegin_entry(i, R_WAV_HEADER, s);
      }
      continue;                       /* a manifest with slots loads only its mappings */
    }
    if (zhas_ext_i(i, ".mid") || zhas_ext_i(i, ".midi")) {
      int p = zpad_from_name(znames[i]);
      if (p < 0) p = zseq++ & 15;
      scpy(load_name, znames[i], sizeof load_name);
      return zbegin_entry(i, R_MIDI, p);
    }
    {
      int s = zpad_from_name(znames[i]);
      if (s < 0) s = zseq++ & 15;
      scpy(load_name, znames[i], sizeof load_name);
      return zbegin_entry(i, R_WAV_HEADER, s);
    }
  }
  zactive = 0;
  rstate = R_IDLE;
  set_status(ztype == 1 ? "MIDI package loaded" : ztype == 2 ? "kit package loaded" : "ZIP package loaded");
  status_pending = 1;
  return 0;
}

static int zparse_cd(void)
{
  int at = 0, i, manifest = -1;
  zn = 0;
  for (i = 0; i < zentries; i++) {
    uint32_t name_len, extra_len, comment_len, local;
    if (at + 46 > zcd_size || wav_le32(zcd + at) != 0x02014b50u) { set_status("bad ZIP directory"); return 0; }
    name_len = wav_le16(zcd + at + 28); extra_len = wav_le16(zcd + at + 30);
    comment_len = wav_le16(zcd + at + 32); local = wav_le32(zcd + at + 42);
    if (at + 46 + (int)name_len > zcd_size || zn >= LD_ZIP_MAX_ENTRIES) { set_status("ZIP has too many entries"); return 0; }
    if (zname_set(zn, zcd + at + 46, (int)name_len)) {
      zent[zn].local = local;
      zent[zn].method = wav_le16(zcd + at + 10);
      zent[zn].comp = wav_le32(zcd + at + 20);
      zent[zn].raw = wav_le32(zcd + at + 24);
      zent[zn].name_len = (uint16_t)name_len;
      zn++;
    }
    at += 46 + (int)name_len + (int)extra_len + (int)comment_len;
  }
  if (!zn) { set_status("empty ZIP package"); return 0; }
  manifest = zfind_name("manifest.json");
  if (manifest < 0) manifest = zfind_name("package.json");
  zcursor = 0; zseq = 0;
  if (manifest >= 0) {
    file_len = 0;
    if (!zbegin_entry(manifest, R_ZIP_MANIFEST, 0)) return 0;
    set_status("reading ZIP manifest");
  } else {
    ztype = zinfer_type();
    zchoose_next();
  }
  return 1;
}

static int zparse_tail(void)
{
  int i = ztail_len - 22, count;
  uint32_t cd_size, cd_off;
  if (i < 0) { set_status("not a ZIP package"); return 0; }
  for (; i >= 0; i--) if (wav_le32(ztail + i) == 0x06054b50u && i + 22 <= ztail_len) break;
  if (i < 0) { set_status("not a ZIP package"); return 0; }
  count = wav_le16(ztail + i + 10);
  cd_size = wav_le32(ztail + i + 12);
  cd_off = wav_le32(ztail + i + 16);
  if (count == 0xffff || cd_size == 0xffffffffu || cd_off == 0xffffffffu) {
    set_status("ZIP64 packages are not supported"); return 0;
  }
  if (!count || count > LD_ZIP_MAX_ENTRIES || !cd_size || cd_size < 46 ||
      cd_size > LD_ZIP_CD_MAX || (uint64_t)cd_off + cd_size > zfile_size) {
    set_status("ZIP directory is too large"); return 0;
  }
  zentries = count;
  zcd_size = (int)cd_size;
  zcd_got = 0;
  zcd_end = (uint64_t)cd_off + cd_size;
  zoff = cd_off;
  rstate = R_ZIP_CD;
  return 1;
}

static int zopen(const char *path, int pad)
{
  uint64_t sz = 0;
  int r = vibe_media_stat(path, &sz, 0);
  zreset();
  if (r == VIBE_MEDIA_PENDING) {
    scpy(rpath, path, sizeof rpath);
    load_slot = pad; load_kind = LOAD_NONE;
    stop_all();
    rstate = R_ZIP_STAT;
    set_status("checking ZIP package");
    return 1;
  }
  if (r < 0 || sz < 22 || sz > LD_ZIP_MAX_BYTES) { set_status("bad or too large ZIP"); return 0; }
  stop_all();
  scpy(rpath, path, sizeof rpath);
  load_slot = pad; load_kind = LOAD_NONE; zfile_size = sz; zactive = 1;
  ztail_len = 0;
  zoff = sz > LD_ZIP_TAIL ? sz - LD_ZIP_TAIL : 0;
  rstate = R_ZIP_TAIL;
  set_status("reading ZIP package");
  return 1;
}

static int parse_wav_header(const uint8_t *h, int n)
{
  int p = 12, found_fmt = 0, found_data = 0;
  wav_rate = 0; wav_ch = 0; wav_bits = 0; wav_tag = 0; wav_skip = 0;
  while (p + 8 <= n) {
    uint32_t len = wav_le32(h + p + 4);
    int d = p + 8;
    if (!memcmp(h + p, "fmt ", 4) && len >= 16 && d + 16 <= n) {
      wav_tag = wav_le16(h + d); wav_ch = wav_le16(h + d + 2);
      wav_rate = (int)wav_le32(h + d + 4); wav_bits = wav_le16(h + d + 14);
      found_fmt = 1;
    }
    if (!memcmp(h + p, "data", 4)) { wav_skip = (uint64_t)d; found_data = 1; break; }
    p = d + (int)len + (int)(len & 1u);
  }
  if (!found_fmt || !found_data) return -1;
  if (wav_tag != 1 || (wav_bits != 8 && wav_bits != 16 && wav_bits != 24) || wav_ch < 1 || wav_ch > 2) {
    if (!(wav_tag == 3 && wav_bits == 32 && wav_ch >= 1 && wav_ch <= 2)) return -1;
  }
  if (wav_rate < 4000) wav_rate = (int)sr;
  return 0;
}

static float wav_sample(const uint8_t *p, int channel)
{
  const uint8_t *s = p + channel * (wav_bits / 8);
  union { uint32_t u; float f; } cv;
  int32_t v;
  if (wav_tag == 3 && wav_bits == 32) {     /* IEEE float WAV */
    cv.u = (uint32_t)s[0] | ((uint32_t)s[1] << 8) | ((uint32_t)s[2] << 16) | ((uint32_t)s[3] << 24);
    return cv.f;
  }
  if (wav_bits == 8) return (float)((int)s[0] - 128) * (1.0f / 128.0f);
  if (wav_bits == 16) {
    v = (int32_t)((uint32_t)s[0] | ((uint32_t)s[1] << 8));
    if (v & 0x8000) v |= (int32_t)0xFFFF0000u;
    return (float)v * (1.0f / 32768.0f);
  }
  if (wav_bits == 24) {
    v = (int32_t)((uint32_t)s[0] | ((uint32_t)s[1] << 8) | ((uint32_t)s[2] << 16));
    if (v & 0x800000) v |= (int32_t)0xFF000000u;
    return (float)v * (1.0f / 8388608.0f);
  }
  return 0.0f;
}

static void wav_bytes_to_floats(int slot, const uint8_t *b, int n)
{
  float *dst = ld_kit_sample_buf(slot);
  int bps = wav_bits / 8, frame = bps * wav_ch, i, p = 0;
  int max_frames = LD_SAMPLE_MAX / (wav_ch > 0 ? wav_ch : 1);
  if (!dst || frame < 1 || frame > (int)sizeof wav_carry) return;
  if (wav_carry_n > 0) {
    while (p < n && wav_carry_n < frame) wav_carry[wav_carry_n++] = b[p++];
    if (wav_carry_n == frame) {
      if (wav_frames < max_frames) {
        float *d = dst + wav_frames * wav_ch;
        for (i = 0; i < wav_ch; i++) d[i] = wav_sample(wav_carry, i);
        wav_frames++;
      }
      wav_carry_n = 0;
    }
  }
  while (p + frame <= n) {
    if (wav_frames < max_frames) {
      float *d = dst + wav_frames * wav_ch;
      for (i = 0; i < wav_ch; i++) d[i] = wav_sample(b + p, i);
      wav_frames++;
    }
    p += frame;
  }
  while (p < n && wav_carry_n < (int)sizeof wav_carry) wav_carry[wav_carry_n++] = b[p++];
}

static void step_media(void)
{
  static uint8_t b[32768];
  int r, k;
  if (src_want) {
    r = vibe_media_sources(srcs, sizeof srcs - 1);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r < 0) { set_status("no host media"); src_want = 0; nsrc = 0; return; }
    srcs[r] = 0; src_want = 0; nsrc = 0;
    for (char *p = srcs; *p && nsrc < 24;) {
      char *nl = p; int len = 0;
      while (*nl && *nl != '\n') nl++;
      len = (int)(nl - p); if (len > 127) len = 127;
      memcpy(lines[nsrc], p, len); lines[nsrc][len] = 0; nsrc++;
      p = *nl ? nl + 1 : nl;
    }
    set_status("media sources ready");
    if (cur[0]) {
      int ok = 0;
      for (k = 0; k < nsrc; k++) {
        char key[64]; int m = 0;
        while (lines[k][m] && lines[k][m] != '\t' && m < 63) { key[m] = lines[k][m]; m++; }
        key[m] = 0;
        if (!strcmp(key, cur) || (!strncmp(cur, key, m) && cur[m] == '/')) ok = 1;
      }
      if (!ok) { cur[0] = 0; list_want = 1; sel = top = 0; }
    }
    list_want = cur[0] != 0;
  }
  if (list_want && cur[0]) {
    r = vibe_media_list(cur, 0, (char *)b, sizeof b - 1);
    if (r == VIBE_MEDIA_PENDING) return;
    list_want = 0; nlines = 0;
    if (r < 0) { set_status("folder is gone"); up(); return; }
    b[r] = 0;
    for (char *p = (char *)b; *p && nlines < 24;) {
      char *nl = p; int len = 0;
      while (*nl && *nl != '\n') nl++;
      len = (int)(nl - p); if (len > 127) len = 127;
      memcpy(lines[nlines], p, len); lines[nlines][len] = 0; nlines++;
      p = *nl ? nl + 1 : nl;
    }
    if (sel >= nlines) sel = nlines > 0 ? nlines - 1 : 0;
  }
  if (rstate == R_ZIP_STAT) {
    uint64_t sz = 0;
    r = vibe_media_stat(rpath, &sz, 0);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r < 0 || sz < 22 || sz > LD_ZIP_MAX_BYTES) {
      rstate = R_IDLE; zactive = 0; set_status("bad or too large ZIP"); return;
    }
    zfile_size = sz; zactive = 1;
    ztail_len = 0;
    zoff = sz > LD_ZIP_TAIL ? sz - LD_ZIP_TAIL : 0;
    rstate = R_ZIP_TAIL;
    return;
  }
  if (rstate == R_ZIP_TAIL) {
    int want = LD_ZIP_TAIL - ztail_len;
    uint64_t left = zfile_size - zoff;
    if (left < (uint64_t)want) want = (int)left;
    if (want <= 0) { if (!zparse_tail()) { rstate = R_IDLE; zactive = 0; } return; }
    r = vibe_media_read(rpath, zoff, ztail + ztail_len, want);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r <= 0) { if (!zparse_tail()) { rstate = R_IDLE; zactive = 0; } return; }
    ztail_len += r; zoff += (uint64_t)r;
    if (ztail_len >= LD_ZIP_TAIL || zoff >= zfile_size) {
      if (!zparse_tail()) { rstate = R_IDLE; zactive = 0; }
    }
    return;
  }
  if (rstate == R_ZIP_CD) {
    int want = zcd_size - zcd_got;
    if (want > 8192) want = 8192;
    if (want <= 0 || zoff >= zcd_end) {
      if (!zparse_cd()) { rstate = R_IDLE; zactive = 0; }
      return;
    }
    r = vibe_media_read(rpath, zoff, zcd + zcd_got, want);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r <= 0) { if (!zparse_cd()) { rstate = R_IDLE; zactive = 0; } return; }
    zcd_got += r; zoff += (uint64_t)r;
    if (zcd_got >= zcd_size || zoff >= zcd_end) {
      if (!zparse_cd()) { rstate = R_IDLE; zactive = 0; }
    }
    return;
  }
  if (rstate == R_ZIP_LOCAL) {
    r = vibe_media_read(rpath, zoff, zlocal + zlocal_got, 30 - zlocal_got);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r <= 0) { rstate = R_IDLE; zactive = 0; set_status("bad ZIP entry"); return; }
    if (zlocal_got + r >= 4 && wav_le32(zlocal) != 0x04034b50u) {
      rstate = R_IDLE; zactive = 0; set_status("bad ZIP entry"); return;
    }
    zlocal_got += r; zoff += (uint64_t)r;
    if (zlocal_got >= 30) {
      int name_len = wav_le16(zlocal + 26), extra_len = wav_le16(zlocal + 28);
      if (zent[zentry].method != 0 || zent[zentry].comp != zent[zentry].raw) {
        rstate = R_IDLE; zactive = 0; set_status("deflated ZIP needs the Editor"); return;
      }
      zent[zentry].data = (uint32_t)(zoff + name_len + extra_len);
      zoff = zent[zentry].data;
      zrem = zent[zentry].comp;
      load_slot = ztarget;
      file_len = 0; whead_len = 0;
      rstate = znext_state;
    }
    return;
  }
  if (rstate == R_ZIP_MANIFEST) {
    int want = LD_ZIP_MANIFEST - file_len;
    if (want > (int)zrem) want = (int)zrem;
    if (want <= 0) { zparse_manifest(); zchoose_next(); return; }
    r = vibe_media_read(rpath, zoff, filebuf + file_len, want);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r <= 0) { zparse_manifest(); zchoose_next(); return; }
    file_len += r; zoff += (uint64_t)r; zrem -= (uint32_t)r;
    if (zrem == 0 || file_len >= LD_ZIP_MANIFEST) { zparse_manifest(); zchoose_next(); }
    return;
  }
  if (parse_wait) {
    ld_beat tmp;
    int slot = load_slot, n;
    if (rstate != R_IDLE) return;
    if (slot < 0 || slot >= LD_PADS) {
      parse_wait = 0; set_status("bad pad"); if (zactive) zchoose_next(); return;
    }
    n = ld_midi_parse(filebuf, file_len, &tmp);
    if (n < 1) {
      parse_wait = 0; set_status("not a playable .mid"); if (zactive) zchoose_next(); return;
    }
    if (!publish_beat(slot, &tmp, load_name, !zactive)) return;
    parse_wait = 0;
    if (zactive) zchoose_next();
    return;
  }
  if (rstate == R_MIDI) {
    for (k = 0; k < 8 && rstate == R_MIDI; k++) {
      int want = LD_MIDI_MAX - file_len;
      if (want <= 0) { rstate = R_IDLE; set_status("MIDI file too big"); if (zactive) zchoose_next(); break; }
      if (want > (int)sizeof b) want = sizeof b;
      if (zactive) {
        if (!zrem) { rstate = R_IDLE; parse_wait = 1; break; }
        if (want > (int)zrem) want = (int)zrem;
      }
      r = vibe_media_read(rpath, zactive ? zoff : roff, b, want);
      if (r == VIBE_MEDIA_PENDING) break;
      if (r < 0) { rstate = R_IDLE; set_status("MIDI file gone"); if (zactive) zchoose_next(); break; }
      if (r == 0) { rstate = R_IDLE; parse_wait = 1; break; }
      if (file_len + r <= LD_MIDI_MAX) { memcpy(filebuf + file_len, b, r); file_len += r; }
      if (zactive) { zoff += (uint64_t)r; zrem -= (uint32_t)r; }
      else roff += (uint64_t)r;
      if (zactive && !zrem) { rstate = R_IDLE; parse_wait = 1; break; }
    }
    return;
  }
  if (rstate == R_WAV_HEADER) {
    int want = sizeof whead - whead_len;
    if (zactive && want > (int)zrem) want = (int)zrem;
    if (want <= 0) { rstate = R_IDLE; ld_kit_sample_abort(load_slot); if (zactive) zchoose_next(); return; }
    r = vibe_media_read(rpath, zactive ? zoff : roff, whead + whead_len, want);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r < 0) {
      rstate = R_IDLE; ld_kit_sample_abort(load_slot); set_status("WAV file gone");
      if (zactive) zchoose_next(); return;
    }
    whead_len += r;
    if (zactive) { zoff += (uint64_t)r; zrem -= (uint32_t)r; }
    else roff += (uint64_t)r;
    if (r == 0 || whead_len >= 44 || whead_len >= (int)sizeof whead || (zactive && !zrem)) {
      if (parse_wav_header(whead, whead_len) < 0) {
        rstate = R_IDLE; ld_kit_sample_abort(load_slot); set_status("unsupported WAV");
        if (zactive) zchoose_next(); return;
      }
      if (zactive) {
        uint32_t total = zrem + (uint32_t)whead_len;
        if (wav_skip > total) {
          rstate = R_IDLE; ld_kit_sample_abort(load_slot); set_status("bad WAV chunk");
          if (zactive) zchoose_next(); return;
        }
        zrem = total - (uint32_t)wav_skip;
        zoff = zent[zentry].data + wav_skip;
        wav_skip = 0;
      } else {
        if (wav_skip > roff) wav_skip -= roff; else wav_skip = 0;
        roff = 0;
      }
      wav_frames = 0; wav_carry_n = 0;
      rstate = wav_skip ? R_WAV_SKIP : R_WAV_DATA;
      if (!ld_kit_sample_can_write(load_slot) && rstate == R_WAV_DATA) return;
    }
    return;
  }
  if (rstate == R_WAV_SKIP) {
    r = vibe_media_read(rpath, roff, b, wav_skip > sizeof b ? (int)sizeof b : (int)wav_skip);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r <= 0) { rstate = R_IDLE; set_status("WAV header read failed"); return; }
    roff += (uint64_t)r; wav_skip -= (uint64_t)r;
    if (!wav_skip) rstate = R_WAV_DATA;
    return;
  }
  if (rstate == R_WAV_DATA) {
    if (!ld_kit_sample_can_write(load_slot)) return;
    for (k = 0; k < 4 && rstate == R_WAV_DATA; k++) {
      int frame = (wav_bits / 8) * wav_ch;
      int max_frames = LD_SAMPLE_MAX / (wav_ch > 0 ? wav_ch : 1);
      int want = (max_frames - wav_frames) * frame;
      if (frame < 1) { rstate = R_IDLE; if (zactive) zchoose_next(); break; }
      if (want > (int)sizeof b) want = (sizeof b / frame) * frame;
      if (zactive && want > (int)zrem) want = (int)zrem;
      if (want <= 0) { rstate = R_IDLE; if (zactive) zchoose_next(); break; }
      r = vibe_media_read(rpath, zactive ? zoff : roff, b, want);
      if (r == VIBE_MEDIA_PENDING) break;
      if (r < 0) { rstate = R_IDLE; set_status("WAV file gone"); if (zactive) zchoose_next(); break; }
      if (r == 0) {
        rstate = R_IDLE;
        ld_kit_sample_commit(load_slot, wav_frames, wav_rate, wav_ch);
        scpy(kit_file_name[load_slot], load_name, sizeof kit_file_name[load_slot]);
        set_status(zactive ? "kit ZIP entry loaded" : "drum sample loaded");
        if (zactive) zchoose_next();
        break;
      }
      wav_bytes_to_floats(load_slot, b, r);
      if (zactive) { zoff += (uint64_t)r; zrem -= (uint32_t)r; }
      else roff += (uint64_t)r;
      if (zactive && !zrem) {
        rstate = R_IDLE;
        ld_kit_sample_commit(load_slot, wav_frames, wav_rate, wav_ch);
        scpy(kit_file_name[load_slot], load_name, sizeof kit_file_name[load_slot]);
        set_status("kit ZIP entry loaded");
        zchoose_next();
        break;
      }
    }
    return;
  }
  if (rstate == R_LOOP_DATA) {
    uint8_t *dst = bn_upload_buffer();
    int cap = bn_upload_capacity();
    for (k = 0; k < 3 && rstate == R_LOOP_DATA; k++) {
      int want = cap - file_len;
      if (want > (int)sizeof b) want = (int)sizeof b;
      if (want <= 0) { rstate = R_IDLE; set_status("loop file too large"); break; }
      r = vibe_media_read(rpath, roff, dst + file_len, want);
      if (r == VIBE_MEDIA_PENDING) break;
      if (r < 0) { rstate = R_IDLE; set_status("loop file gone"); break; }
      if (r == 0) {
        rstate = R_IDLE;
        if (loop_is_zip) {
          int n = bn_zip_begin(dst, file_len);
          loop_zip_active = n >= 0;
          set_status(n < 0 ? "bad loop ZIP" : "reading loop ZIP");
        } else {
          int n = bn_decode_begin(load_slot, load_name, dst, file_len);
          loop_dec_active = n >= 0;
          set_status(n < 0 ? "unsupported loop file" : "decoding loop");
        }
        break;
      }
      file_len += r; roff += (uint64_t)r;
    }
    return;
  }
  if (dropped_wait) {
    char p[VIBE_MEDIA_PATH]; int pad = -1, x = -1, y = -1;
    while (vibe_media_dropped(p, sizeof p, &pad, &x, &y) > 0) {
      int slot = pad >= 0 && pad < LD_PADS ? pad : selpad();
      if (loop_mode() && loop_file(p)) {
        load_kind = LOAD_LOOP; load_slot = slot; loop_is_zip = has_ext_i(p, ".zip");
        rstate = R_LOOP_DATA; file_len = 0; roff = 0; parse_wait = 0;
        scpy(rpath, p, sizeof rpath); scpy(load_name, p, sizeof load_name);
        set_status("dropped loop - reading");
      } else if (has_ext(p, ".mid") || has_ext(p, ".midi")) {
        load_kind = LOAD_BEAT; load_slot = slot; rstate = R_MIDI; parse_wait = 0;
        file_len = 0; roff = 0; scpy(rpath, p, sizeof rpath);
        scpy(load_name, p, sizeof load_name);
        set_status("dropped MIDI - reading");
      } else if (has_ext(p, ".wav")) {
        load_kind = LOAD_KIT; load_slot = (int)q1000(P_KIT_SLOT);
        if (load_slot < 0 || load_slot >= LD_KITS) load_slot = 0;
        rstate = R_WAV_HEADER; whead_len = 0; roff = 0; parse_wait = 0;
        scpy(rpath, p, sizeof rpath); scpy(load_name, p, sizeof load_name);
        ld_kit_sample_begin(load_slot);
        set_status("dropped WAV - reading");
      } else if (has_ext(p, ".zip")) {
        scpy(load_name, p, sizeof load_name);
        zopen(p, slot);
        set_status("dropped ZIP - reading");
      }
    }
  }
}

/* Loop decoding is spread over draws.  The source buffer (host read or Editor
 * upload) stays put until the staged loop has been published. */
static void loop_decode_work(void)
{
  int k, r;
  if (!loop_dec_active) return;
  for (k = 0; k < 2; k++) {
    r = bn_decode_step();
    if (r == 0) return;
    loop_dec_active = 0;
    set_status(r < 0 ? "unsupported loop file" : "loop loaded - press its pad");
    status_pending = 1;
    return;
  }
}

static void loop_zip_work(void)
{
  int r;
  if (!loop_zip_active) return;
  r = bn_zip_step();
  if (r == 0) return;
  loop_zip_active = 0;
  set_status(r < 0 ? "bad loop ZIP" : "loop ZIP loaded");
  status_pending = 1;
}

/* Finish an Editor upload once the audio flow has released the target. */
static void upload_finish(void)
{
  upload_wait = 0;
  if (up_kind == UP_KIT) {
    if (!ld_kit_sample_can_write(up_slot)) { upload_wait = 1; return; }
    if (parse_wav_header(up_data, up_len) < 0 || wav_skip > (uint64_t)up_len) {
      ld_kit_sample_abort(up_slot);
      set_status("unsupported WAV"); status_pending = 1;
      up_active = 0;
      return;
    }
    wav_frames = 0; wav_carry_n = 0;
    wav_bytes_to_floats(up_slot, up_data + (int)wav_skip, up_len - (int)wav_skip);
    ld_kit_sample_commit(up_slot, wav_frames, wav_rate, wav_ch);
    scpy(kit_file_name[up_slot], up_name, sizeof kit_file_name[up_slot]);
    set_status("kit WAV loaded"); status_pending = 1;
  } else if (up_kind == UP_BEAT) {
    ld_beat tmp;
    int n;
    if (up_slot < 0 || up_slot >= LD_PADS) { set_status("bad pad"); status_pending = 1; up_active = 0; return; }
    if (aget(&seen_buf[up_slot]) != aget(&active_buf[up_slot])) { upload_wait = 1; return; }
    n = ld_midi_parse(up_data, up_len, &tmp);
    if (n < 1) { set_status("not a playable .mid"); status_pending = 1; up_active = 0; return; }
    if (!publish_beat(up_slot, &tmp, up_name, !up_quiet)) { upload_wait = 1; return; }
    status_pending = 1;
  } else if (up_kind == UP_LOOP) {
    int n = bn_decode_begin(up_slot, up_name, up_data, up_len);
    loop_dec_active = n >= 0;
    set_status(n < 0 ? "unsupported loop upload" : "decoding loop upload");
    status_pending = 1;
  }
  up_active = 0;
}

static void work(void)
{
  /* Every state machine here is bounded: no media, decode or scan work in the
   * audio flow, and no draw call does more than a couple of small steps. */
  bn_loops_publish_step();
  if (sample_reset_slot >= 0) {
    int slot = sample_reset_slot;
    int r = ld_kit_sample_factory(slot);
    if (r > 0) {
      scpy(kit_file_name[slot], "DEFAULT ", sizeof kit_file_name[slot]);
      scat(kit_file_name[slot], LD_KIT_NAME[slot], sizeof kit_file_name[slot]);
      sample_reset_slot = -1;
      set_status("built-in sample restored");
      status_pending = 1;
    } else if (r < 0) {
      sample_reset_slot = -1;
      set_status("sample reset failed");
      status_pending = 1;
    }
  }
  ld_patch_poll();
  ld_patch_media_poll();
  loop_decode_work();
  loop_zip_work();
  service_wave();
  if (wave_msg_pending && vibe_editor_post(wave_msg, wave_msg_len) >= 0)
    wave_msg_pending = 0;
  if (upload_wait) { upload_finish(); return; }
  /* Keep media work short enough for a draw call; READY events and later
   * frames continue the same read. 24 chunks in one draw made draw_max_ms
   * spike above 15 ms with large kit samples. */
  for (int iter = 0; iter < 3; iter++) {
    int before = src_want + list_want * 2 + rstate * 8 + (int)roff + parse_wait * 4 + (int)wav_skip;
    step_media();
    if (before == src_want + list_want * 2 + rstate * 8 + (int)roff + parse_wait * 4 + (int)wav_skip) break;
  }
}

/* ---- state ------------------------------------------------------------------------------------------ */
#define STATE_NAME "little-drummer-state"
static void store_state(void)
{
  int buf[P_COUNT + 20], i, n = 0;
  buf[n++] = 0x4c445231;                 /* 'LDR1' */
  for (i = 0; i < P_COUNT; i++) buf[n++] = aget(&pv[i]);
  buf[n++] = ui_page; buf[n++] = drum_mode(); buf[n++] = selpad();
  for (i = 0; i < LD_PADS; i++) buf[n++] = aget(&pad_run[i]);
  buf[n++] = rstate == R_IDLE;
  vibe_store_write(STATE_NAME, buf, n * sizeof(int));
  set_status("state saved");
  status_pending = 1;
}

static void load_state(void)
{
  int buf[P_COUNT + 20], i, n = vibe_store_read(STATE_NAME, buf, sizeof buf);
  int old_count = 15;                    /* shipped 1.3.2 had parameters 0..14 */
  if (n < (old_count + 4) * (int)sizeof(int) || buf[0] != 0x4c445231) return;
  if (n >= (P_COUNT + 4) * (int)sizeof(int)) old_count = P_COUNT;
  else if (n >= (P_PAD_LANE0 + 4) * (int)sizeof(int)) old_count = P_PAD_LANE0;
  for (i = 0; i < old_count; i++) {
    int v = buf[i + 1];
    if (v >= scaled(PARAMS[i].min) && v <= scaled(PARAMS[i].max)) aset(&pv[i], v);
  }
  ui_page = buf[old_count + 1];
  if (ui_page < 0 || ui_page >= UI_N) ui_page = UI_SOUND;
  /* Saved playing states are ignored: the audio flow starts pad 1 on init. */
}

/* ---- actions ---------------------------------------------------------------------------------------- */

/* The next note press (pad, key, MIDI or Editor pad) is an assignment. */
static void learn_capture(int note)
{
  char m[96], num[12];
  int slot;
  if (learn_slot < 0 || note < 0 || note > 127) return;
  slot = learn_slot;
  learn_slot = -1;
  set_param(P_PAD_NOTE0 + slot, (float)note, 0);
  scpy(m, "pad ", sizeof m); scat(m, vg_itoa(slot + 1, num), sizeof m);
  scat(m, " learned note ", sizeof m); scat(m, vg_itoa(note, num), sizeof m);
  set_status(m);
  status_pending = 1;
}

/* An assigned note always wins; otherwise the classic note & 15 wrapping. */
static int note_to_pad(int note)
{
  int i;
  if (note < 0 || note > 127) return -1;
  for (i = 0; i < LD_PADS; i++)
    if (param_i(P_PAD_NOTE0 + i) == note) return i;
  return note & 15;
}

static void loop_toggle(int pad)
{
  if (pad < 0 || pad >= BN_MAX_LOOPS) return;
  post(Q_LOOP, pad, 0);
  pad_flash[pad] = 10;
  status_pending = 1;
}

static void loop_clear(int pad)
{
  if (pad < 0 || pad >= BN_MAX_LOOPS) return;
  bn_loop_clear(pad);
  post(Q_LOOP, pad, 0);
  set_status("loop deck cleared");
  status_pending = 1;
}

static void save_all(void)
{
  store_state();
  if (!ld_patch_store_save()) set_status("patch save failed");
  if (ld_seq_store_save() < 0) set_status("sequencer save failed");
  set_status("state, patches and patterns saved");
  status_pending = 1;
}

static void seq_toggle(void)
{
  int pat = param_i(P_SEQ_PATTERN);
  stop_all();
  if (ld_seq_playing()) {
    ld_seq_stop();
    set_status("sequencer stopped");
  } else {
    float bpm = q1000(P_TEMPO);
    const vibe_transport_info *t = vibe_transport();
    if (t && t->has && t->bpm > 20.0f) bpm = t->bpm;
    ld_seq_start(pat, bpm, q1000(P_SWING));
    set_status("sequencer playing");
  }
  status_pending = 1;
}

static void seq_from_pad(void)
{
  int pad = selpad(), bi = aget(&active_buf[pad]), pat = param_i(P_SEQ_PATTERN);
  char m[64], num[12];
  if (bi < 0 || bi >= LD_BEAT_BUFS || aget(&seen_buf[pad]) != bi) {
    set_status("wait for the pad, then import");
  } else {
    ld_seq_import_beat(pat, &beats[bi][pad]);
    set_status("pad imported into pattern");
  }
  scpy(m, "pattern ", sizeof m); scat(m, vg_itoa(pat + 1, num), sizeof m);
  scat(m, " - ", sizeof m); scat(m, status, sizeof m);
  set_status(m);
  status_pending = 1;
}

static void seq_to_pad(void)
{
  ld_beat tmp;
  int pad = selpad(), pat = param_i(P_SEQ_PATTERN);
  ld_seq_export_beat(pat, &tmp);
  if (!publish_beat(pad, &tmp, tmp.name, 0)) {
    set_status("wait for the pad, then export");
  } else {
    set_status("pattern exported to pad");
  }
  status_pending = 1;
}

static void seq_cell_action(int lane, int beat)
{
  int pat = param_i(P_SEQ_PATTERN), vel;
  if (lane < 0 || lane >= LD_SEQ_LANES || beat < 0 || beat >= LD_SEQ_BEATS) return;
  vel = ld_seq_beat_get(pat, lane, beat);
  ld_seq_beat_set(pat, lane, beat, vel ? 0 : param_i(P_SEQ_VELOCITY));
  set_param(P_SEQ_LANE, (float)lane, 0);
  set_param(P_SEQ_STEP, (float)beat, 0);
  status_pending = 1;
}

/* Live record: a pad or MIDI note lands on its kit lane at the playhead beat
 * while playing, or at the selected beat while stopped. */
static void seq_record_note(int note, int vel)
{
  int pat = param_i(P_SEQ_PATTERN), lane = ld_kit_slot_for_note(note), beat;
  char m[64], n[12];
  if (lane < 0 || lane >= LD_SEQ_LANES) return;
  beat = ld_seq_playing() ? ld_seq_beat_position() : param_i(P_SEQ_STEP);
  if (beat < 0 || beat >= LD_SEQ_BEATS) beat = 0;
  if (vel < 1 || vel > 127) vel = 100;
  ld_seq_beat_set(pat, lane, beat, vel);
  set_param(P_SEQ_LANE, (float)lane, 0);
  set_param(P_SEQ_STEP, (float)beat, 0);
  scpy(m, "rec ", sizeof m);
  scat(m, LD_KIT_NAME[lane], sizeof m);
  scat(m, " beat ", sizeof m); scat(m, vg_itoa(beat + 1, n), sizeof m);
  set_status(m);
  status_pending = 1;
}

/* On SEQ, pads play the kit and select a lane. REC also writes a beat. */
static void seq_pad_hit(int pad, int vel)
{
  int note, lane;
  if (pad < 0 || pad >= LD_PADS) return;
  lane = pad_instrument_lane(pad);
  note = LD_KIT_NOTE[lane];
  if (vel < 1 || vel > 127) vel = 112;
  set_param(P_SELECT_PAD, (float)pad, 0);
  set_param(P_SEQ_LANE, (float)lane, 0);
  post(Q_NOTE, note, vel);
  pad_flash[pad] = 10;
  if (seq_arm) seq_record_note(note, vel);
}

static void seq_toggle_arm(void)
{
  seq_arm = !seq_arm;
  set_status(seq_arm ? "live record armed - hit pads or notes" : "live record off");
  status_pending = 1;
}

static int seq_bank(void)
{
  int lane = param_i(P_SEQ_LANE);
  return lane >= 8 ? 1 : 0;
}

static void pad_action(int pad)
{
  if (pad < 0 || pad >= LD_PADS) return;
  if (learn_slot >= 0) { learn_capture(36 + pad); return; }
  set_param(P_SELECT_PAD, (float)pad, 0);
  if (drum_mode()) {
    post(Q_NOTE, ld_kit_pad_note(pad), 112);
    pad_flash[pad] = 10;
  } else if (loop_mode()) {
    loop_toggle(pad);
  } else if (seq_mode()) {
    set_param(P_SEQ_LANE, (float)pad_instrument_lane(pad), 0);
  } else {
    /* The audio flow owns the playing state: it stops this pad, queues the
     * pad, or starts it at once, depending on what is playing right now. */
    post(Q_TOGGLE, pad, 0);
    pad_flash[pad] = 10;
  }
}

/* F3 / PLAY / autoplay are explicit starts: cut to the pad immediately. */
static void start_pad(int pad)
{
  if (pad < 0 || pad >= LD_PADS) return;
  post(Q_START, pad, 0); pad_flash[pad] = 10;
}
static void stop_pad(int pad)
{
  if (pad < 0 || pad >= LD_PADS) return;
  post(Q_STOP, pad, 0);
}
static void stop_all(void)
{
  post(Q_ALLSTOP, 0, 0);
  set_status("all beats stopped");
}
static void clear_pad(int pad)
{
  ld_beat tmp;
  if (pad < 0 || pad >= LD_PADS) return;
  stop_pad(pad);
  if (aget(&seen_buf[pad]) == aget(&active_buf[pad])) {
    int dst = 1 - aget(&active_buf[pad]);
    memset(&beats[dst][pad], 0, sizeof beats[dst][pad]);
    ld_beat_factory(pad & 3, &tmp);
    memcpy(&beats[dst][pad], &tmp, sizeof tmp);
    VIBE_RELEASE(); aset(&active_buf[pad], dst);
    scpy(beat_name[pad], ld_beat_factory_name(pad & 3), sizeof beat_name[pad]);
  }
  set_status("pad restored to a built-in beat");
}
static void clear_seq_lane(int pad)
{
  int pat = param_i(P_SEQ_PATTERN), lane, step;
  if (pad < 0 || pad >= LD_PADS) return;
  lane = pad_instrument_lane(pad);
  for (step = 0; step < LD_SEQ_STEPS; step++) ld_seq_set(pat, lane, step, 0);
  set_param(P_SEQ_LANE, (float)lane, 0);
  set_status("sequencer lane cleared");
  status_pending = 1;
}
static void clear_mode_pad(int pad)
{
  int mode = param_i(P_PAD_MODE), slot;
  if (pad < 0 || pad >= LD_PADS) return;
  if (mode == 0) clear_pad(pad);
  else if (mode == 1) {
    slot = ld_kit_slot_for_note(ld_kit_pad_note(pad));
    if (slot < 0 || slot >= LD_KITS || sample_reset_slot >= 0) {
      set_status("sample reset busy");
      status_pending = 1;
      return;
    }
    sample_reset_slot = slot;
    ld_kit_sample_begin(slot);
    set_status("restoring built-in sample");
    status_pending = 1;
  } else if (mode == 2) {
    loop_clear(pad);
  } else {
    clear_seq_lane(pad);
  }
}
static void set_pad_mode(int mode)
{
  static const char *const names[4] = { "MIDI", "SAMPLE", "BEAT", "SEQUENCER" };
  if (mode < 0 || mode > 3) return;
  stop_all();
  ld_seq_stop();
  bn_loop_stop_all();
  seq_arm = 0;
  set_param(P_PAD_MODE, (float)mode, 0);
  set_status(names[mode]);
  status_pending = 1;
}
static void toggle_mode(void)
{
  int mode = (param_i(P_PAD_MODE) + 1) % 4;
  set_pad_mode(mode);
}
static void next_page(int d)
{
  ui_page += d;
  if (ui_page < 0) ui_page = UI_N - 1;
  if (ui_page >= UI_N) ui_page = 0;
  seq_arm = 0;
}
static void toggle_help(void) { help = !help; }

/* ---- editor bridge ---------------------------------------------------------------------------------- */
static void handle_editor(int n)
{
  const uint8_t *b = vibe_editor_data();
  if (!b || n < 1) return;
  switch (b[0]) {
    /* ZIP/WAV upload from the custom Editor page: header, chunks, commit. */
    case 0x10: {
      int i, nl, flags = 0, name_at = 8;
      if (n < 8) { up_active = 0; set_status("bad upload header"); return; }
      up_len = (int)wav_le32(b + 1); up_slot = b[5]; up_kind = b[6]; nl = b[7];
      /* New Editor: [0x10][len:4][slot][kind][nameLen][flags][name].
         Older Editors omit the flags byte: [0x10][len:4][slot][kind][nameLen][name]. */
      if (n < 8 + nl) { up_active = 0; set_status("bad upload header"); return; }
      if (n > 8 + nl) { flags = b[8] & 1; name_at = 9; }
      if (up_len < 1 || up_len > LD_UPLOAD_MAX || nl < 1 || n < name_at + nl ||
          (up_kind == UP_KIT && up_slot >= LD_KITS) ||
          (up_kind == UP_BEAT && up_slot >= LD_PADS) ||
          (up_kind == UP_LOOP && up_slot >= BN_MAX_LOOPS) ||
          (up_kind != UP_KIT && up_kind != UP_BEAT && up_kind != UP_LOOP)) {
        up_active = 0; set_status("bad upload header"); return;
      }
      if (nl > (int)sizeof up_name - 1) nl = (int)sizeof up_name - 1;
      for (i = 0; i < nl; i++) {
        char c = (char)b[name_at + i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) c = '_';
        up_name[i] = c;
      }
      up_name[nl] = 0;
      up_quiet = flags & 1;
      up_off = 0; up_active = 1; upload_wait = 0;
      if (up_quiet) stop_all();
      if (up_kind == UP_KIT) ld_kit_sample_begin(up_slot);
      set_status("upload ready");
      break;
    }
    case 0x11: {
      int off, len;
      if (!up_active || n < 5) return;
      off = (int)wav_le32(b + 1); len = n - 5;
      if (len < 1 || len > LD_UPLOAD_CHUNK || off != up_off || off + len > up_len) {
        up_active = 0; set_status("bad upload chunk"); return;
      }
      memcpy(up_data + off, b + 5, len);
      up_off += len;
      break;
    }
    case 0x12:
      if (!up_active || up_off != up_len) {
        up_active = 0; set_status("upload incomplete"); return;
      }
      upload_wait = 1; work();
      break;
    case 0x13:
      up_active = 0; upload_wait = 0; set_status("upload cancelled");
      break;
    case 0x20: status_pending = 1; break;
    case 0x21: save_all(); break;
    case 0x22:
    case 0x23: stop_all(); ld_seq_stop(); bn_loop_stop_all(); break;
    case 0x60: toggle_mode(); break;
    case 0x61: next_page(1); break;
    case 0x62: next_page(-1); break;
    case 0x63: ui_page = UI_KIT; refresh_labels(); break;
    case 0x64: ui_page = UI_BEAT; refresh_labels(); break;
    case 0x65: ui_page = UI_LOOP; refresh_labels(); break;
    case 0x66: ui_page = UI_SEQ; refresh_labels(); break;
    case 0x67: if (n >= 2) set_pad_mode(b[1]); break;

    /* Patch bank: pick a source and factory preset for one kit slot. */
    case 0x70: {
      int slot = b[1] & 15, src = b[2], preset = b[3];
      if (src < 0 || src >= LD_SRC_N) src = LD_SRC_SAMPLE;
      if (preset < 0 || preset > 15) preset = 0;
      if (param_i(P_KIT_SLOT) != slot) {
        aset(&pv[P_KIT_SLOT], scaled((float)slot));
        vibe_param_set(P_KIT_SLOT, (float)slot);
      }
      aset(&pv[P_PAD_SOURCE], scaled(src));
      aset(&pv[P_PAD_PRESET], scaled(preset));
      vibe_param_set(P_PAD_SOURCE, (float)src);
      vibe_param_set(P_PAD_PRESET, (float)preset);
      ld_patch_set_factory(slot, src, preset);
      set_status("kit sound changed");
      status_pending = 1;
      break;
    }
    case 0x7C: {
      int src, preset;
      if (n < 3) break;
      src = b[1] < LD_SRC_N ? b[1] : LD_SRC_SAMPLE;
      preset = b[2] < 16 ? b[2] : 0;
      ld_patch_set_factory_all(src, preset);
      aset(&pv[P_PAD_SOURCE], scaled((float)src));
      aset(&pv[P_PAD_PRESET], scaled((float)preset));
      vibe_param_set(P_PAD_SOURCE, (float)src);
      vibe_param_set(P_PAD_PRESET, (float)preset);
      set_status("kit sound applied to all pads");
      status_pending = 1;
      break;
    }
    case 0x7D:
      if (n >= 2) {
        int src = b[1] < LD_SRC_N ? b[1] : LD_SRC_SAMPLE;
        ld_patch_set_source_all(src);
        aset(&pv[P_PAD_SOURCE], scaled((float)src));
        vibe_param_set(P_PAD_SOURCE, (float)src);
        set_status("sound source applied to all pads");
        status_pending = 1;
      }
      break;
    case 0x71: {
      int mode = n > 1 ? b[1] : 1;
      if (mode == 2) { ld_patch_media_export(); set_status("exporting patches.ldp"); }
      else if (mode == 3) { ld_patch_media_reload(); set_status("scanning for patches.ldp"); }
      else { ld_patch_store_save(); set_status("patches saved"); }
      status_pending = 1;
      break;
    }

    /* BEAT-NICK loop editor helpers. */
    case 0x72: loop_clear(b[1] & 15); break;
    case 0x73: {
      int slot = b[1];
      if (slot >= BN_MAX_LOOPS) { learn_slot = -1; set_status("note learn cancelled"); }
      else { learn_slot = slot; set_status("learn: play a note for the pad"); }
      status_pending = 1;
      break;
    }
    case 0x74: {
      int slot = b[1] & 15;
      bn_wave_cancel();
      wave_ready = 0;
      if (bn_wave_begin(slot) < 0) set_status("no published loop to edit");
      else set_status("scanning waveform");
      status_pending = 1;
      break;
    }
    case 0x75: {
      int slot = b[1] & 15, start = (int)wav_le32(b + 2), end = (int)wav_le32(b + 6);
      int frames = bn_loop_crop(slot, start, end);
      if (frames < 0) set_status("bad crop range");
      else {
        bn_wave_cancel(); wave_ready = 0;
        set_param(P_CROP_START, 0.0f, 0);
        set_param(P_CROP_END, (float)frames, 0);
        set_status("loop cropped");
      }
      status_pending = 1;
      break;
    }
    case 0x76: loop_toggle(b[1] & 15); break;

    /* Sequencer import / export / clear / play / live-record arm. */
    case 0x77: {
      int op = b[1], pat = b[2] & 15;
      set_param(P_SEQ_PATTERN, (float)pat, 0);
      if (op == 1) seq_from_pad();
      else if (op == 2) seq_to_pad();
      else if (op == 3) { ld_seq_clear(pat); set_status("pattern cleared"); status_pending = 1; }
      else if (op == 4) {
        /* [0x77][4][pattern][1|0]; no fourth byte toggles. */
        seq_arm = n >= 4 ? (b[3] ? 1 : 0) : !seq_arm;
        set_status(seq_arm ? "live record armed - hit pads or notes" : "live record off");
        status_pending = 1;
      }
      else seq_toggle();
      break;
    }
    case 0x78: {                       /* [0x78][pattern][lane][beat][velocity] */
      if (n >= 5) {
        int pat = b[1] & 15, lane = b[2] & 15, beat = b[3] & 15;
        ld_seq_beat_set(pat, lane, beat, b[4]);
        set_param(P_SEQ_PATTERN, (float)pat, 0);
        set_param(P_SEQ_LANE, (float)lane, 0);
        set_param(P_SEQ_STEP, (float)beat, 0);
      }
      break;
    }
    case 0x79: {                       /* [0x79][pattern][name...] */
      if (n >= 3) {
        int pat = b[1] & 15, i, len = n - 2;
        if (len > LD_SEQ_NAME_LEN - 1) len = LD_SEQ_NAME_LEN - 1;
        for (i = 0; i < len; i++) {
          char c = (char)b[2 + i];
          if (c < 32 || c > 126) c = ' ';
          ld_seq_name[pat][i] = c;
        }
        ld_seq_name[pat][len] = 0;
        set_param(P_SEQ_PATTERN, (float)pat, 0);
      }
      break;
    }
    case 0x7A: if (n >= 2) clear_mode_pad(b[1] & 15); break;
    case 0x7B:
      if (n >= 2 && b[1] < LD_SEQ_LANES) {
        int lane = b[1], vel = n >= 3 ? b[2] : 112;
        if (vel < 1) vel = 1;
        post(Q_NOTE, LD_KIT_NOTE[lane], vel);
      }
      break;
    default:
      if (b[0] >= 0x30 && b[0] < 0x40) pad_action(b[0] - 0x30);
      else if (b[0] >= 0x40 && b[0] < 0x50) set_param(P_SELECT_PAD, (float)(b[0] - 0x40), 0);
      else if (b[0] >= 0x50 && b[0] < 0x60) clear_pad(b[0] - 0x50);
      break;
  }
}

/* ---- editor status: JSON, control flow only -------------------------------------------------------- */
static char js[16384];
static int js_len;

static void j_raw(const char *s)
{
  int i;
  if (!s) return;
  for (i = 0; s[i] && js_len < (int)sizeof js - 2; i++) js[js_len++] = s[i];
  js[js_len] = 0;
}

static void j_str(const char *s)
{
  int i;
  j_raw("\"");
  if (!s) s = "";
  for (i = 0; s[i] && js_len < (int)sizeof js - 2; i++) {
    char c = s[i];
    if (c == '"' || c == '\\' || (unsigned char)c < 32) c = '_';
    js[js_len++] = c;
  }
  if (js_len < (int)sizeof js - 2) js[js_len++] = '"';
  js[js_len] = 0;
}

/* The SDK Editor outbox is 4096 bytes: keep names short in status messages. */
static void j_strn(const char *s, int max)
{
  int i;
  j_raw("\"");
  if (!s) s = "";
  for (i = 0; s[i] && i < max && js_len < (int)sizeof js - 2; i++) {
    char c = s[i];
    if (c == '"' || c == '\\' || (unsigned char)c < 32) c = '_';
    js[js_len++] = c;
  }
  if (js_len < (int)sizeof js - 2) js[js_len++] = '"';
  js[js_len] = 0;
}

static void j_num(int v)
{
  char t[24];
  j_raw(vg_itoa(v, t));
}

static void j_flt(float v)
{
  char t[24];
  if (v != v) v = 0.0f;
  j_raw(vg_ftoa(v, 2, t));
}

static void build_status(void)
{
  int i, lane, step, q, slot, src, preset, pad_note, pad_slot;
  int pat = param_i(P_SEQ_PATTERN) & 15;
  js_len = 0; js[0] = 0;
  slot = patch_slot();
  src = g_ld_patches[slot].src;
  preset = g_ld_patches[slot].preset;
  if (src < 0 || src >= LD_SRC_N) src = LD_SRC_SAMPLE;
  if (preset < 0 || preset > 15) preset = 0;
  pad_note = ld_kit_pad_note(selpad());
  pad_slot = ld_kit_slot_for_note(pad_note);
  if (pad_slot < 0 || pad_slot >= LD_PATCH_SLOTS) pad_slot = slot;
  j_raw("{\"page\":");
  j_str(PAGE_NAME[ui_page]);
  j_raw(",\"mode\":");
  j_str(seq_mode() ? "SEQUENCER" : loop_mode() ? "BEAT" : drum_mode() ? "SAMPLE" : "MIDI");
  j_raw(",\"pad\":"); j_num(selpad() + 1);
  j_raw(",\"slot\":"); j_num(slot + 1);
  j_raw(",\"source\":"); j_num(src);
  j_raw(",\"preset\":"); j_num(preset);
  j_raw(",\"pad_note\":"); j_num(pad_note);
  j_raw(",\"pad_slot\":"); j_num(pad_slot + 1);
  j_raw(",\"status\":"); j_strn(status, 64);
  j_raw(",\"learn\":"); j_num(learn_slot >= 0 ? learn_slot + 1 : 0);
  q = bn_loop_queued();
  j_raw(",\"queued\":"); j_num(q >= 0 ? q + 1 : 0);
  j_raw(",\"loader\":"); j_strn(status, 64);
  j_raw(",\"beats\":[");
  for (i = 0; i < LD_PADS; i++) {
    if (i) j_raw(",");
    j_strn(beat_name[i], 22);
  }
  j_raw("],\"samples\":[");
  for (i = 0; i < LD_KITS; i++) {
    if (i) j_raw(",");
    j_strn(kit_file_name[i], 44);
  }
  j_raw("],\"pad_notes\":[");
  for (i = 0; i < LD_PADS; i++) {
    if (i) j_raw(",");
    j_num(ld_kit_pad_note(i));
  }
  j_raw("],\"pad_slots\":[");
  for (i = 0; i < LD_PADS; i++) {
    int s = ld_kit_slot_for_note(ld_kit_pad_note(i));
    if (i) j_raw(",");
    j_num(s >= 0 && s < LD_KITS ? s + 1 : 1);
  }
  j_raw("],\"pad_lanes\":[");
  for (i = 0; i < LD_PADS; i++) {
    if (i) j_raw(",");
    j_num(param_i(P_PAD_LANE0 + i) + 1);
  }
  j_raw("],\"lane_enabled\":[");
  for (i = 0; i < LD_SEQ_LANES; i++) {
    if (i) j_raw(",");
    j_num(param_i(P_SEQ_LANE_ENABLE0 + i));
  }
  j_raw("],\"positions\":[");
  for (i = 0; i < LD_PADS; i++) {
    if (i) j_raw(",");
    j_num(aget(&pad_pos[i]) / 10);
  }
  j_raw("],\"playing\":[");
  for (i = 0; i < LD_PADS; i++) {
    if (i) j_raw(",");
    j_num(aget(&pad_run[i]));
  }
  j_raw("],\"patches\":[");
  for (i = 0; i < LD_PATCH_SLOTS; i++) {
    if (i) j_raw(",");
    j_raw("["); j_num(g_ld_patches[i].src);
    j_raw(","); j_num(g_ld_patches[i].preset);
    j_raw(","); j_strn(g_ld_patches[i].name, 18); j_raw("]");
  }
  j_raw("],\"loops\":[");
  for (i = 0; i < BN_MAX_LOOPS; i++) {
    if (i) j_raw(",");
    j_raw("["); j_strn(bn_loop_name(i), 22); j_raw(",");
    j_num(bn_loop_valid(i)); j_raw(",");
    j_num(bn_loop_frames(i)); j_raw(",");
    j_num(bn_loop_rate(i)); j_raw(",");
    j_num(bn_loop_playing(i)); j_raw(",");
    j_num(param_i(P_PAD_NOTE0 + i)); j_raw("]");
  }
  j_raw("],\"crop\":["); j_num(param_i(P_CROP_START));
  j_raw(","); j_num(param_i(P_CROP_END)); j_raw("]");

  j_raw(",\"seq\":{\"pattern\":"); j_num(pat + 1);
  j_raw(",\"name\":"); j_strn(ld_seq_name[pat], 15);
  j_raw(",\"playing\":"); j_num(ld_seq_playing());
  j_raw(",\"arm\":"); j_num(seq_arm);
  j_raw(",\"position\":"); j_num(ld_seq_position());
  j_raw(",\"position_beat\":"); j_num(ld_seq_beat_position() + 1);
  j_raw(",\"lane\":"); j_num(param_i(P_SEQ_LANE) + 1);
  j_raw(",\"bank\":"); j_num(seq_bank() + 1);
  j_raw(",\"step\":"); j_num(param_i(P_SEQ_STEP) + 1);
  j_raw(",\"beat\":"); j_num(param_i(P_SEQ_STEP) + 1);
  j_raw(",\"velocity\":"); j_num(param_i(P_SEQ_VELOCITY));
  /* One ASCII bit per stored 16th: 1024 bytes instead of a 4 KB number array. */
  j_raw(",\"steps\":\"");
  for (lane = 0; lane < LD_SEQ_LANES; lane++)
    for (step = 0; step < LD_SEQ_STEPS; step++)
      j_raw(ld_seq_get(pat, lane, step) ? "1" : "0");
  j_raw("\"}");
  j_raw(",\"meter\":["); j_flt((float)aget(&meter_l) * 0.001f);
  j_raw(","); j_flt((float)aget(&meter_r) * 0.001f); j_raw("]}");
}

/* One compact waveform message is posted from the control flow, never audio. */
static void service_wave(void)
{
  const int8_t *data;
  int i, slot, frames, rate, r;
  r = bn_wave_step();
  if (r < 0) { wave_ready = 0; return; }
  if (r != 1) return;
  slot = bn_wave_slot();
  frames = bn_wave_frames();
  rate = bn_wave_rate();
  data = bn_wave_data();
  if (!data) return;
  for (i = 0; i < BN_WAVE_BUCKETS * 4; i++) hw_wave[i] = data[i];
  wave_ready = 1;
  wave_msg[0] = 0x57;
  wave_msg[1] = (uint8_t)(slot & 15);
  for (i = 0; i < 4; i++) {
    wave_msg[2 + i] = (uint8_t)((uint32_t)frames >> (i * 8));
    wave_msg[6 + i] = (uint8_t)((uint32_t)rate >> (i * 8));
  }
  for (i = 0; i < BN_WAVE_BUCKETS * 4; i++)
    wave_msg[10 + i] = (uint8_t)data[i];
  wave_msg_len = 10 + BN_WAVE_BUCKETS * 4;
  wave_msg_pending = 1;
  if (vibe_editor_post(wave_msg, wave_msg_len) >= 0) wave_msg_pending = 0;
}

/* ---- events ----------------------------------------------------------------------------------------- */
static void handle_f_key(int k)
{
  switch (k) {
    case 0: toggle_mode(); break;
    case 1:
      if (ui_page == UI_KIT || ui_page == UI_BEAT || ui_page == UI_LOOP) open_sel();
      else if (ui_page == UI_SEQ) seq_to_pad();
      else clear_pad(selpad());
      break;
    case 2:
      if (ui_page == UI_LOOP) {
        if (learn_slot >= 0) { learn_slot = -1; set_status("note learn cancelled"); }
        else { learn_slot = selpad(); set_status("play a note to learn this pad"); }
        status_pending = 1;
      } else if (ui_page == UI_SEQ) seq_toggle();
      else if (drum_mode()) post(Q_NOTE, ld_kit_pad_note(selpad()), 112);
      else if (seq_mode()) seq_toggle();
      else if (loop_mode()) loop_toggle(selpad());
      else start_pad(selpad());
      break;
    case 3:
      if (ui_page == UI_LOOP) loop_clear(selpad());
      else if (ui_page == UI_SEQ) seq_from_pad();
      else if (seq_mode()) clear_seq_lane(selpad());
      else stop_all();
      break;
    case 4: save_all(); break;
    case 5: next_page(1); refresh_labels(); break;
    default: break;
  }
}

void vibe_on_event(const vibe_event *e)
{
  int id = -1, r = vf_event(e, &id);
  if (r == VF_PRESS && id >= 100 && id < 100 + LD_PADS) { pad_action(id - 100); return; }
  if (r == VF_PRESS && id >= 200 && id < 200 + 24) {
    if (id - 200 < nlines) { sel = id - 200; top = sel; }
    return;
  }
  if (r == VF_PRESS && id >= 300 && id < 316) { seq_cell_action(param_i(P_SEQ_LANE), id - 300); return; }
  if (r == VF_PRESS && id >= 320 && id < 328) {
    set_param(P_SEQ_LANE, (float)(seq_bank() * SEQ_VIEW_LANES + (id - 320)), 0);
    return;
  }
  if (r == VF_PRESS && id == 328) { seq_toggle_arm(); return; }
  if (r == VF_PRESS && id >= VB_F1 && id <= VB_F6) { handle_f_key(id - VB_F1); return; }
  if (r == VF_CHANGED) return;
  if (r != VF_NO) return;

  switch (e->type) {
    case VIBE_EV_MEDIA:
      if (e->id == VIBE_MEDIA_EV_SOURCES) { src_want = 1; work(); }
      else if (e->id == VIBE_MEDIA_EV_READY) work();
      else if (e->id == VIBE_MEDIA_EV_DROPPED) { dropped_wait = 1; work(); }
      return;
    case VIBE_EV_NOTE:
      if (!e->down) return;
      if (learn_slot >= 0) { learn_capture((int)e->id); return; }
      if (seq_arm && ui_page == UI_SEQ) {
        seq_record_note((int)e->id, (int)(e->value * 127.0f));
        post(Q_NOTE, e->id, (int)(e->value * 127.0f));
        return;
      }
      if (loop_mode() || param_i(P_PAD_MODE) == 0) {
        pad_action(note_to_pad((int)e->id));
        return;
      }
      post(Q_NOTE, e->id, (int)(e->value * 127.0f));
      return;
    case VIBE_EV_MIDI:
      if ((e->midi[0] & 0xf0) == 0x90 && e->midi[2] > 0) {
        if (learn_slot >= 0) { learn_capture(e->midi[1]); return; }
        if (seq_arm && ui_page == UI_SEQ) {
          seq_record_note(e->midi[1], e->midi[2]);
          post(Q_NOTE, e->midi[1], e->midi[2]);
          return;
        }
        if (loop_mode() || param_i(P_PAD_MODE) == 0) {
          pad_action(note_to_pad(e->midi[1]));
          return;
        }
        post(Q_NOTE, e->midi[1], e->midi[2]);
      }
      return;
    case VIBE_EV_PAD:
      if (e->down) {
        if (ui_page == UI_SEQ)
          seq_pad_hit(e->id, (int)(e->value * 127.0f));
        else pad_action(e->id);
        vibe_led_pad(e->id, C_ACC, 1.0f);
      }
      return;
    case VIBE_EV_SAVE:
      save_all(); return;
    case VIBE_EV_EDITOR_DATA:
      handle_editor((int)e->value); return;
    case VIBE_EV_PARAM:
      set_param(e->id, e->value, 1); return;
    case VIBE_EV_TOUCH: {
      int x = VIBE_TOUCH_X(e), y = VIBE_TOUCH_Y(e), i;
      if (e->id != VIBE_TOUCH_DOWN || help) return;
      if (y >= 41 && y < 68) {
        for (i = 0; i < UI_N; i++) {
          int tx = TAB_X + i * TAB_STEP;
          if (x >= tx && x < tx + TAB_W) { ui_page = i; seq_arm = 0; refresh_labels(); return; }
        }
      }
      if ((ui_page == UI_SOUND || ui_page == UI_LOOP) && y >= 116 && y < 268) {
        int col = (x - 8) / 116, row = (y - 116) / 38;
        if (col >= 0 && col < 4 && row >= 0 && row < 4) {
          int p = row * 4 + col, px = 8 + col * 116;
          if (x >= px && x < px + 112) pad_action(p);
        }
        return;
      }
      if ((ui_page == UI_KIT || ui_page == UI_BEAT) && y >= 132 && y < 132 + 6 * 22) {
        i = (y - 132) / 22;
        if (i >= 0 && i < nlines) { sel = i; top = sel; }
      }
      if (ui_page == UI_SEQ && y >= 110 && y < SEQ_Y) {
        if (x >= 8 && x < SEQ_X) { seq_toggle_arm(); return; }
        if (x >= SEQ_X && x < SEQ_X + LD_SEQ_BEATS * SEQ_BEAT_W) {
          set_param(P_SEQ_STEP, (float)((x - SEQ_X) / SEQ_BEAT_W), 0);
          status_pending = 1;
        }
        return;
      }
      if (ui_page == UI_SEQ && y >= SEQ_Y && y < SEQ_Y + SEQ_VIEW_LANES * SEQ_LANE_H) {
        int row = (y - SEQ_Y) / SEQ_LANE_H;
        int lane = seq_bank() * SEQ_VIEW_LANES + row;
        if (x >= 8 && x < SEQ_X) { set_param(P_SEQ_LANE, (float)lane, 0); return; }
        if (x >= SEQ_X && x < SEQ_X + LD_SEQ_BEATS * SEQ_BEAT_W)
          seq_cell_action(lane, (x - SEQ_X) / SEQ_BEAT_W);
        return;
      }
      return;
    }
    case VIBE_EV_ENCODER:
      if (e->id >= VE_1 && e->id <= VE_4) {
        int p = PAGE_PARAM[ui_page][e->id - VE_1];
        set_param(p, q1000(p) + e->value * edit_step(p), 0);
      } else if (e->id == VE_DATA) {
        if (ui_page == UI_KIT || ui_page == UI_BEAT) {
          sel += e->value > 0 ? 1 : -1;
          if (sel < 0) sel = 0;
          if (sel >= nlines) sel = nlines > 0 ? nlines - 1 : 0;
          if (sel < top) top = sel;
          if (sel >= top + 6) top = sel - 5;
        } else {
          int p = selpad() + (e->value > 0 ? 1 : -1);
          if (p < 0) p = 0; if (p >= LD_PADS) p = LD_PADS - 1;
          set_param(P_SELECT_PAD, (float)p, 0);
        }
      } else if (e->id == VE_A) {
        int p = selpad() - 1; if (p < 0) p = LD_PADS - 1;
        set_param(P_SELECT_PAD, (float)p, 0);
      } else if (e->id == VE_B) {
        int p = selpad() + 1; if (p >= LD_PADS) p = 0;
        set_param(P_SELECT_PAD, (float)p, 0);
      }
      return;
    case VIBE_EV_BUTTON:
      if (!e->down) return;
      if (e->id == VB_HOME) { toggle_help(); return; }
      if (e->id == VB_RETURN) {
        if (help) help = 0;
        else if ((ui_page == UI_KIT || ui_page == UI_BEAT) && cur[0]) up();
        else { ui_page = UI_SOUND; refresh_labels(); }
        return;
      }
      if (e->id >= VB_K1 && e->id <= VB_K6) {
        ui_page = K_PAGE[e->id - VB_K1]; seq_arm = 0; refresh_labels(); return;
      }
      if (e->id >= VB_F1 && e->id <= VB_F6) { handle_f_key(e->id - VB_F1); return; }
      if (e->id == VB_ENTER || e->id == VB_DATA_PUSH) {
        if (ui_page == UI_KIT || ui_page == UI_BEAT || ui_page == UI_LOOP) open_sel();
        else if (ui_page == UI_SEQ) seq_cell_action(param_i(P_SEQ_LANE), param_i(P_SEQ_STEP));
        else pad_action(selpad());
        return;
      }
      if (e->id == VB_PLAY) {
        if (drum_mode()) post(Q_NOTE, ld_kit_pad_note(selpad()), 120);
        else if (seq_mode()) seq_toggle();
        else if (loop_mode()) loop_toggle(selpad());
        else start_pad(selpad());
        return;
      }
      if (e->id == VB_STOP) { stop_all(); return; }
      if (e->id == VB_REC) {
        if (ui_page == UI_SEQ) seq_toggle_arm();
        else pad_action(selpad());
        return;
      }
      if (e->id == VB_LEFT) { next_page(-1); refresh_labels(); return; }
      if (e->id == VB_RIGHT) { next_page(1); refresh_labels(); return; }
      if (e->id == VB_MENU) { toggle_help(); return; }
      return;
    default: return;
  }
}

/* ---- audio ------------------------------------------------------------------------------------------ */
static int audio_run[LD_PADS];
static float beat_pos[LD_PADS];
static int beat_zero[LD_PADS];   /* fire the notes on tick 0 once when a pad starts */

/* The audio flow owns the transport.  Control-flow commands arrive as events;
 * pad_run and pad_queued are its single-writer mirror for the display. */
static void audio_start(int pad)
{
  int i;
  for (i = 0; i < LD_PADS; i++) {
    audio_run[i] = 0; beat_pos[i] = 0.0f; beat_zero[i] = 0;
    aset(&pad_run[i], 0); aset(&pad_pos[i], 0);
  }
  aset(&pad_queued, -1);
  audio_run[pad] = 1; beat_pos[pad] = 0.0f; beat_zero[pad] = 1;
  aset(&pad_run[pad], 1);
}

static void audio_stop(int pad)
{
  audio_run[pad] = 0; beat_pos[pad] = 0.0f; beat_zero[pad] = 0;
  aset(&pad_run[pad], 0); aset(&pad_pos[pad], 0);
  if (aget(&pad_queued) == pad) aset(&pad_queued, -1);
}

static void audio_stop_all(void)
{
  int i;
  for (i = 0; i < LD_PADS; i++) audio_stop(i);
  aset(&pad_queued, -1);
}

/* One trigger path for keys, MIDI, pads, beats and the sequencer.  The bank
 * pointer comes from the audio-side snapshot; no control-flow value is read
 * here except the atomic parameter cache. */
static void audio_trigger(int note, int vel, float pan)
{
  const ld_slot_patch *bank = ld_patch_audio_bank();
  const ld_slot_patch *p;
  int slot;
  if (!bank) { ld_kit_trigger(note, vel, pan); return; }
  slot = ld_kit_slot_for_note(note);
  if (slot < 0 || slot >= LD_PATCH_SLOTS) { ld_kit_trigger(note, vel, pan); return; }
  p = &bank[slot];
  if (p->src == LD_SRC_DX2) ld_fm_trigger(slot, note, vel, 0, &p->dx2);
  else if (p->src == LD_SRC_DX6) ld_fm_trigger(slot, note, vel, 1, &p->dx6);
  else if (p->src == LD_SRC_OPL3) ld_opl_trigger(slot, note, vel, &p->opl);
  else if (p->src == LD_SRC_SYNTH) ld_kit_trigger_synth(note, vel, pan);
  else ld_kit_trigger(note, vel, pan);   /* SAMPLE keeps the loaded/factory hit */
}

/* BEAT-NICK handoff: pressing the playing pad stops it now; pressing another
 * pad queues it until the running beat reaches its loop end; pressing the
 * queued pad again cancels the queue. */
static void audio_toggle(int pad)
{
  int i, cur = -1;
  if (pad < 0 || pad >= LD_PADS) return;
  if (audio_run[pad]) { audio_stop(pad); return; }
  if (aget(&pad_queued) == pad) { aset(&pad_queued, -1); return; }
  for (i = 0; i < LD_PADS; i++) if (audio_run[i]) { cur = i; break; }
  if (cur >= 0) aset(&pad_queued, pad);   /* the loop ends, then this pad starts */
  else audio_start(pad);
}

void vibe_on_audio(const float *in, float *l, float *r, int frames)
{
  static float fm_l[VIBE_MAX_BLOCK], fm_r[VIBE_MAX_BLOCK];
  static float op_l[VIBE_MAX_BLOCK], op_r[VIBE_MAX_BLOCK];
  static float loop_bus[BN_MAX_LOOPS][VIBE_MAX_BLOCK][2];
  ld_kit_ctrl kc;
  ld_fx_ctrl fc;
  bn_loop_ctrl lc;
  float vol, fallback_bpm, loop_gain;
  const vibe_transport_info *tr;
  static int last_transport_playing;
  int follow_daw, i, head, s, transport_playing;
  (void)in;
  if (frames > VIBE_MAX_BLOCK) frames = VIBE_MAX_BLOCK;
  if (frames < 0) frames = 0;
  ld_patch_audio_ack();
  fc.drive = q1000(P_DRIVE); fc.comp = q1000(P_COMP);
  fc.low = 0.35f; fc.high = q1000(P_BRIGHT); fc.space = q1000(P_REVERB);
  fc.delay = q1000(P_DELAY); fc.width = q1000(P_WIDTH); fc.master = q1000(P_VOLUME);
  kc.gain = q1000(P_KIT_GAIN); kc.tone = q1000(P_BRIGHT);
  kc.decay = 0.5f; kc.humanize = q1000(P_HUMANIZE);
  lc.gain = 1.0f; lc.fade = q1000(P_LOOP_FADE);
  lc.sync = param_i(P_LOOP_SYNC);
  for (s = 0; s < BN_MAX_LOOPS; s++) lc.rate[s] = q1000(P_LOOP_RATE);
  loop_gain = q1000(P_LOOP_GAIN);
  vol = 0.55f + 0.55f * q1000(P_VOLUME);
  fallback_bpm = q1000(P_TEMPO);
  tr = vibe_transport();
  follow_daw = q1000(P_TEMPO_SYNC) >= 0.5f && tr && tr->has && tr->bpm > 20.0f;

  VIBE_ACQUIRE();
  head = qw;
  for (; qr != head; qr = (qr + 1) % LD_QUEUE) {
    int t = q_type[qr], note = q_note[qr], vel = q_vel[qr];
    if (t == Q_NOTE) audio_trigger(note, vel, ((note % 5) - 2) * 0.22f);
    else if (t == Q_START) audio_start(note & 15);
    else if (t == Q_STOP) audio_stop(note & 15);
    else if (t == Q_ALLSTOP) audio_stop_all();
    else if (t == Q_TOGGLE) audio_toggle(note & 15);
    else if (t == Q_LOOP) bn_loop_toggle(note & 15);
  }

  {
    unsigned int enabled = 0;
    for (i = 0; i < LD_SEQ_LANES; i++)
      if (param_i(P_SEQ_LANE_ENABLE0 + i)) enabled |= 1u << i;
    ld_seq_set_enabled_mask(enabled);
  }
  ld_seq_render(frames);

  /* DAW/MIDI-clock START only restarts a deck on the rising edge. */
  transport_playing = loop_mode() && tr && tr->has && tr->playing && tr->bpm > 20.0f ? 1 : 0;
  if (transport_playing && !last_transport_playing && lc.sync)
    bn_loop_transport_start(selpad() & 15);
  last_transport_playing = transport_playing;

  for (i = 0; i < LD_PADS; i++) {
    int bi, count, tpq, step, notei, first, wrapped;
    float start, adv, swing, human, pad_bpm;
    ld_beat *b;
    bi = __atomic_load_n(&active_buf[i], __ATOMIC_ACQUIRE);
    if (bi < 0 || bi >= LD_BEAT_BUFS) bi = 0;
    /* Acknowledge every block, running or not: the control flow may swap a
       stopped pad's buffer and needs the handshake to complete. */
    __atomic_store_n(&seen_buf[i], bi, __ATOMIC_RELEASE);
    if (!audio_run[i]) { aset(&pad_pos[i], 0); continue; }
    first = beat_zero[i]; beat_zero[i] = 0;
    b = &beats[bi][i];
    count = b->count;
    tpq = b->tpq > 0 ? b->tpq : 96;
    step = tpq / 4; if (step < 1) step = 1;
    if (count < 1) { audio_run[i] = 0; continue; }
    swing = q1000(P_SWING); human = q1000(P_HUMANIZE);
    pad_bpm = follow_daw ? tr->bpm : (b->bpm > 20.0f ? b->bpm : fallback_bpm);
    pad_bpm = vd_clamp(pad_bpm, 20.0f, 400.0f);
    adv = (pad_bpm / 60.0f) * (float)tpq / sr * (float)frames;
    start = beat_pos[i];
    beat_pos[i] = start + adv;
    wrapped = b->total > 0 && beat_pos[i] >= (float)b->total;
    /* The queued pad takes over at the loop end, just before this beat's
     * tick-0 notes fire again. */
    if (wrapped) {
      int next = aget(&pad_queued), nbi;
      if (next >= 0 && next < LD_PADS && next != i) {
        nbi = __atomic_load_n(&active_buf[next], __ATOMIC_ACQUIRE);
        if (nbi < 0 || nbi >= LD_BEAT_BUFS) nbi = 0;
        if (__atomic_load_n(&beats[nbi][next].count, __ATOMIC_ACQUIRE) > 0) {
          audio_stop(i);
          audio_start(next);
          continue;
        }
        aset(&pad_queued, -1);   /* an empty pad cannot take over */
      }
    }
    for (notei = 0; notei < count && notei < LD_BEAT_NOTES; notei++) {
      ld_note *n = &b->n[notei];
      int tick = n->tick, vel = n->vel, h;
      if (swing > 0.0f && (tick / step) & 1) tick += (int)(swing * (float)tpq * 0.125f);
      if ((tick > start && tick <= beat_pos[i]) ||
          (tick == 0 && (first || (!first && wrapped)))) {
        h = ((i * 71 + n->note * 37 + n->tick * 13) % 17) - 8;
        vel = (int)(vel * (1.0f + human * 0.055f * (float)h));
        if (vel < 1) vel = 1; if (vel > 127) vel = 127;
        audio_trigger(n->note, vel, ((n->note % 5) - 2) * 0.20f);
        aset(&pad_hit[i], vel);
      }
    }
    if (beat_pos[i] >= b->total && b->total > 0) {
      beat_pos[i] -= (float)b->total;
      if (beat_pos[i] < 0.0f || beat_pos[i] >= b->total) beat_pos[i] = 0.0f;
    }
    aset(&pad_pos[i], (int)(beat_pos[i] / (float)(b->total > 0 ? b->total : tpq * 4) * 1000.0f));
  }

  ld_kit_render(l, r, frames, &kc);
  ld_fm_render(fm_l, fm_r, frames);
  ld_opl_render(op_l, op_r, frames);
  bn_loops_render(loop_bus, frames, &lc);

  for (i = 0; i < frames; i++) {
    float a = l[i], b = r[i];
    a += fm_l[i] + op_l[i];
    b += fm_r[i] + op_r[i];
    for (s = 0; s < BN_MAX_LOOPS; s++) {
      a += loop_bus[s][i][0] * loop_gain;
      b += loop_bus[s][i][1] * loop_gain;
    }
    l[i] = a; r[i] = b;
  }
  for (i = 0; i < frames; i++) { l[i] *= vol; r[i] *= vol; }
  ld_fx_process(l, r, frames, &fc);
  {
    float pl = 0.0f, pr = 0.0f;
    for (i = 0; i < frames; i++) {
      if (l[i] != l[i]) l[i] = 0.0f;
      if (r[i] != r[i]) r[i] = 0.0f;
      l[i] = vd_clamp(l[i], -1.0f, 1.0f);
      r[i] = vd_clamp(r[i], -1.0f, 1.0f);
      pl = vd_maxf(pl, vd_absf(l[i])); pr = vd_maxf(pr, vd_absf(r[i]));
    }
    aset(&peak_l, scaled(pl)); aset(&peak_r, scaled(pr));
  }
}

/* ---- display ----------------------------------------------------------------------------------------- */
static void fmt_param(int p, char *out)
{
  float v = q1000(p);
  if (PARAMS[p].steps > 1) {
    int k = (int)(v + 0.5f);
    const char *const *ch = PARAMS[p].choices;
    scpy(out, ch && k >= 0 && k < PARAMS[p].steps ? ch[k] : "-", 24);
  } else if (p == P_TEMPO) {
    scpy(out, vg_itoa((int)(v + 0.5f), out), 24);
  } else {
    scpy(out, vg_ftoa(v, 2, out), 24);
  }
}

static void draw_tabs(void)
{
  int i;
  for (i = 0; i < UI_N; i++) {
    int x = TAB_X + i * TAB_STEP;
    int on = ui_page == i;
    vg_round(x, 41, TAB_W, 26, 4, on ? C_ACC : C_PANEL2);
    vg_text(PAGE_NAME[i], x + TAB_W / 2, 46, VG_SMALL, on ? C_BG : C_MUTED, VG_CENTER);
  }
}

static void draw_param_row(void)
{
  char t[24], b[24];
  int i;
  for (i = 0; i < 4; i++) {
    int p = PAGE_PARAM[ui_page][i], x = 8 + i * 118;
    float v = q1000(p), n;
    vg_round(x, 72, 112, 36, 5, i & 1 ? C_PANEL : C_PANEL2);
    scpy(t, PARAMS[p].name, sizeof t);
    vg_text(t, x + 6, 75, VG_SMALL, C_MUTED, VG_LEFT);
    fmt_param(p, b);
    vg_text(b, x + 106, 82, VG_MED, C_GOLD, VG_RIGHT);
    n = (v - PARAMS[p].min) / (PARAMS[p].max - PARAMS[p].min);
    vg_rect(x + 6, 102, (int)(100 * vd_clamp(n, 0.0f, 1.0f)), 3, C_ACC);
    scpy(b, ENC_NAME[i], 24);
    vg_text(b, x + 6, 104, VG_SMALL, C_MUTED, VG_LEFT);
  }
}

static void draw_pad_grid(void)
{
  static const uint32_t PAD_COL[16] = {
    C_ACC, C_GOLD, C_BLUE, C_VIOLET, C_AVO, C_BLUE, C_BLUE, C_VIOLET,
    C_VIOLET, C_GOLD, C_GOLD, C_RED, C_ACC, C_ACC, C_GOLD, C_AVO
  };
  int p, pat = param_i(P_SEQ_PATTERN);
  int queued = loop_mode() ? bn_loop_queued() :
               (!drum_mode() && !seq_mode() ? aget(&pad_queued) : -1);
  for (p = 0; p < LD_PADS; p++) {
    int col = p & 3, row = p >> 2, x = 8 + col * 116, y = 116 + row * 38;
    int lane = ld_kit_slot_for_note(ld_kit_pad_note(p));
    int run = loop_mode() ? bn_loop_playing(p) :
              seq_mode() ? (lane >= 0 && ld_seq_beat_get(pat, lane, param_i(P_SEQ_STEP)) > 0) :
              !drum_mode() ? aget(&pad_run[p]) : 0;
    int next = queued == p, hit = pad_flash[p], sel = selpad() == p;
    uint32_t c = PAD_COL[p];
    char t[24], n[12];
    vg_round(x, y, 112, 36, 5, hit > 4 ? c : (run || next) ? C_PANEL2 : C_PANEL);
    vg_frame(x, y, 112, 36, (sel || next) ? 2 : 1,
             sel ? C_CREAM : next ? C_VIOLET : (run ? c : 0x3A2B48));
    if (loop_mode()) scpy(t, bn_loop_name(p), sizeof t);
    else if (drum_mode()) scpy(t, LD_KIT_NAME[ld_kit_slot_for_note(ld_kit_pad_note(p))], sizeof t);
    else if (seq_mode()) scpy(t, lane >= 0 && lane < LD_KITS ? LD_KIT_NAME[lane] : "CHANNEL", sizeof t);
    else scpy(t, beat_name[p], sizeof t);
    vg_text(t, x + 6, y + 3, VG_SMALL, hit > 2 ? C_CREAM : C_CREAM, VG_LEFT);
    scpy(t, "P", 24); scat(t, vg_itoa(p + 1, n), 24);
    vg_text(t, x + 106, y + 3, VG_SMALL, run ? c : next ? C_VIOLET : C_MUTED, VG_RIGHT);
    if (!drum_mode() && !loop_mode() && !seq_mode()) {
      int pos = aget(&pad_pos[p]);
      vg_rect(x + 6, y + 25, (int)(100 * pos / 1000), 4, next ? C_VIOLET : c);
    } else {
      vg_rect(x + 6, y + 25, hit > 0 ? 100 : 0, 4, c);
    }
    vibe_led_pad(p, c, run ? 0.55f : next ? 0.25f : 0.0f);
  }
  if (!drum_mode() && !seq_mode() && queued >= 0 && queued < LD_PADS) {
    char t[56], n[12];
    scpy(t, "NEXT: PAD ", sizeof t); scat(t, vg_itoa(queued + 1, n), sizeof t);
    scat(t, " - waits for loop end", sizeof t);
    vg_text(t, 240, 274, VG_SMALL, C_VIOLET, VG_CENTER);
  } else if (loop_mode()) {
    vg_text("BEAT: pads toggle audio loops - select a pad to edit", 240, 274, VG_SMALL, C_MUTED, VG_CENTER);
  } else if (seq_mode()) {
    vg_text("SEQUENCER: pads select lanes - REC records hits", 240, 274, VG_SMALL, C_MUTED, VG_CENTER);
  } else {
    vg_text(drum_mode() ? "SAMPLE: pads / keys / MIDI hit the kit" : "MIDI: press a pad to toggle its MIDI file",
            240, 274, VG_SMALL, C_MUTED, VG_CENTER);
  }
}

static void draw_browser(void)
{
  int i, pathlen;
  char t[128];
  scpy(t, cur[0] ? cur : "MEDIA SOURCES", sizeof t);
  pathlen = (int)strlen(t);
  while (pathlen > 54) { t[53] = '.'; t[54] = 0; pathlen = 54; }
  vg_text(t, 10, 112, VG_SMALL, C_BLUE, VG_LEFT);
  vg_text(ui_page == UI_KIT ? "WAV -> kit slot" :
          ui_page == UI_LOOP ? "audio / ZIP -> deck" : ".mid -> pad",
          470, 112, VG_SMALL, C_MUTED, VG_RIGHT);
  if (sel < top) top = sel;
  if (sel >= top + 6) top = sel - 5;
  for (i = top; i < nlines && i < top + 6; i++) {
    int y = 132 + (i - top) * 22;
    if (i == sel) vg_round(8, y - 2, 464, 21, 4, C_PANEL2);
    {
      const char *mark = "Z";
      const char *nm = name_of(i);
      int nl = 0;
      while (nm[nl]) nl++;
      if (is_dir(i)) mark = ">>";
      else if (nl >= 4 && (!strcmp(nm + nl - 4, ".wav"))) mark = "W";
      else if (nl >= 4 && (!strcmp(nm + nl - 4, ".mid"))) mark = "M";
      else if (nl >= 5 && (!strcmp(nm + nl - 5, ".midi"))) mark = "M";
      vg_text(mark, 14, y, VG_SMALL, C_ACC, VG_LEFT);
    }
    vg_text(name_of(i), 42, y, VG_SMALL, i == sel ? C_CREAM : C_MUTED, VG_LEFT);
  }
  if (!nlines) vg_text(cur[0] ? "empty folder" : "choose a source with ENTER", 20, 160, VG_MED, C_MUTED, VG_LEFT);
  scpy(t, status, sizeof t);
  vg_text(t, 10, 268, VG_SMALL, C_AVO, VG_LEFT);
}

static void draw_knob_page(void)
{
  char t[32], n[12];
  int i, x;
  for (i = 0; i < 4; i++) {
    int p = PAGE_PARAM[ui_page][i];
    float v = q1000(p);
    x = 14 + i * 116;
    vg_round(x, 118, 108, 78, 6, i & 1 ? C_PANEL : C_PANEL2);
    scpy(t, PARAMS[p].name, sizeof t);
    vg_text(t, x + 54, 124, VG_SMALL, C_MUTED, VG_CENTER);
    fmt_param(p, t);
    vg_text(t, x + 54, 144, VG_BIG, C_GOLD, VG_CENTER);
    vg_rect(x + 10, 180, (int)(88 * vd_clamp((v - PARAMS[p].min) / (PARAMS[p].max - PARAMS[p].min), 0.0f, 1.0f)), 5, C_ACC);
  }
  /* animated colour-rack strip, borrowed from BAR-ROCK / BAR-FLY */
  for (i = 0; i < 8; i++) {
    float w = 0.25f + 0.75f * (0.5f + 0.5f * vd_sin((float)draw_tick * 0.035f + (float)i * 0.8f));
    uint32_t c = i < 3 ? C_ACC : i < 5 ? C_VIOLET : i < 7 ? C_BLUE : C_AVO;
    vg_rect(14 + i * 58, 214, (int)(52 * w), 12, c);
    vg_frame(14 + i * 58, 214, 52, 12, 1, 0x3A2B48);
  }
  vg_text("TAPE", 20, 236, VG_SMALL, C_MUTED, VG_LEFT);
  vg_text("PHASE", 132, 236, VG_SMALL, C_MUTED, VG_LEFT);
  vg_text("CHORUS", 248, 236, VG_SMALL, C_MUTED, VG_LEFT);
  vg_text("SPACE", 364, 236, VG_SMALL, C_MUTED, VG_LEFT);
  if (ui_page == UI_MIX) {
    vg_text("L", 20, 258, VG_SMALL, C_CREAM, VG_LEFT);
    vg_rect(34, 259, (int)(170 * (float)meter_l / 1000.0f), 6, meter_l > 850 ? C_RED : C_AVO);
    vg_text("R", 254, 258, VG_SMALL, C_CREAM, VG_LEFT);
    vg_rect(268, 259, (int)(170 * (float)meter_r / 1000.0f), 6, meter_r > 850 ? C_RED : C_AVO);
  } else {
    scpy(t, status, sizeof t);
    vg_text(t, 14, 260, VG_SMALL, C_AVO, VG_LEFT);
  }
  (void)n;
}

static void draw_loop(void)
{
  int i, x;
  char t[48], n[12];
  draw_pad_grid();
  vg_rect(8, 108, 464, 7, C_PANEL);
  if (wave_ready) {
    for (i = 0; i < BN_WAVE_BUCKETS; i++) {
      int lo = hw_wave[i * 4], hi = hw_wave[i * 4 + 1];
      int y0, y1;
      if (hw_wave[i * 4 + 2] < lo) lo = hw_wave[i * 4 + 2];
      if (hw_wave[i * 4 + 3] > hi) hi = hw_wave[i * 4 + 3];
      y0 = 111 - (hi * 3); y1 = 111 - (lo * 3);
      if (y0 < 108) y0 = 108;
      if (y1 > 115) y1 = 115;
      x = 8 + i * 3;
      vg_rect(x, y0, 3, y1 - y0 + 1, C_AVO);
    }
  }
  scpy(t, wave_ready ? "WAVE " : "F4 clears · ", sizeof t);
  if (wave_ready) {
    scat(t, vg_itoa(bn_wave_frames(), n), sizeof t);
    scat(t, "f / ", sizeof t);
    scat(t, vg_itoa(bn_wave_rate(), n), sizeof t);
    scat(t, "Hz", sizeof t);
  }
  vg_text(t, 470, 108, VG_SMALL, C_MUTED, VG_RIGHT);
}

static void draw_seq(void)
{
  static const char *const SHORT_NAME[LD_SEQ_LANES] = {
    "KICK", "KICK2", "SNARE", "RIM", "CLAP", "HAT CL", "HAT PD", "HAT OP",
    "TOM LO", "TOM MD", "TOM HI", "CRASH", "RIDE", "COWBL", "SHAKE", "PERC"
  };
  int pat = param_i(P_SEQ_PATTERN), bank = seq_bank(), bar, row, beat;
  int lane_sel = param_i(P_SEQ_LANE), beat_sel = param_i(P_SEQ_STEP);
  int pos = ld_seq_beat_position();
  char t[96], n[12];

  for (bar = 0; bar < 4; bar++) {
    scpy(t, "BAR ", sizeof t); scat(t, vg_itoa(bar + 1, n), sizeof t);
    vg_text(t, SEQ_X + (bar * 4 + 2) * SEQ_BEAT_W, 110,
            VG_SMALL, C_GOLD, VG_CENTER);
  }
  for (beat = 0; beat < LD_SEQ_BEATS; beat++) {
    int x = SEQ_X + beat * SEQ_BEAT_W;
    vg_text(vg_itoa(beat + 1, n), x + SEQ_BEAT_W / 2, 120, VG_SMALL,
            (beat & 3) == 0 ? C_GOLD : C_MUTED, VG_CENTER);
    if (beat && (beat & 3) == 0)
      vg_rect(x - 1, 110, 1, SEQ_VIEW_LANES * SEQ_LANE_H + 18, C_ACC);
  }
  scpy(t, seq_arm ? "REC ON" : "REC OFF", sizeof t);
  vg_text(t, 8, 110, VG_SMALL, seq_arm ? C_RED : C_MUTED, VG_LEFT);

  for (row = 0; row < SEQ_VIEW_LANES; row++) {
    int lane = bank * SEQ_VIEW_LANES + row;
    int y = SEQ_Y + row * SEQ_LANE_H;
    vg_text(SHORT_NAME[lane], 8, y + 3, VG_SMALL,
            lane == lane_sel ? C_CREAM : C_MUTED, VG_LEFT);
    if (lane == lane_sel)
      vg_rect(SEQ_X, y, LD_SEQ_BEATS * SEQ_BEAT_W, SEQ_LANE_H, C_PANEL2);
    for (beat = 0; beat < LD_SEQ_BEATS; beat++) {
      int x = SEQ_X + beat * SEQ_BEAT_W;
      int vel = ld_seq_beat_get(pat, lane, beat);
      uint32_t c = vel ? (vel > 90 ? C_GOLD : vel > 50 ? C_ACC : C_AVO) :
                  (beat & 3) == 0 ? 0x352842 : 0x281C36;
      if (beat == pos) c = vel ? C_VIOLET : C_BLUE;
      vg_rect(x, y, SEQ_BEAT_W - 1, SEQ_LANE_H - 1, c);
      if (lane == lane_sel && beat == beat_sel)
        vg_frame(x, y, SEQ_BEAT_W - 1, SEQ_LANE_H - 1, 1, C_CREAM);
    }
  }

  scpy(t, "PATTERN ", sizeof t); scat(t, vg_itoa(pat + 1, n), sizeof t);
  scat(t, " ", sizeof t); scat(t, ld_seq_name[pat], sizeof t);
  vg_text(t, 10, 274, VG_SMALL, C_GOLD, VG_LEFT);
  scpy(t, seq_arm ? "REC " : ld_seq_playing() ? "PLAYING " : "STOPPED ", sizeof t);
  scat(t, "BANK ", sizeof t); scat(t, vg_itoa(bank + 1, n), sizeof t);
  scat(t, "/2  LANE ", sizeof t); scat(t, vg_itoa(lane_sel + 1, n), sizeof t);
  scat(t, "  BEAT ", sizeof t); scat(t, vg_itoa(beat_sel + 1, n), sizeof t);
  vg_text(t, 470, 274, VG_SMALL, seq_arm ? C_RED : C_MUTED, VG_RIGHT);
  vg_text(status, 240, 274, VG_SMALL, C_AVO, VG_CENTER);
}

static void draw_footer(void)
{
  int i;
  for (i = 0; i < 6; i++) {
    int x = 8 + i * 78;
    vg_rect(x, 283, 74, 15, C_PANEL2);
    vg_text(f_label(i), x + 37, 285, VG_SMALL,
            i == 0 && param_i(P_PAD_MODE) != 0 ? C_ACC : C_CREAM, VG_CENTER);
    vg_rect(x, 301, 74, 16, i == ui_page ? C_ACC : C_PANEL);
    vg_text(K_LABEL[i], x + 37, 303, VG_SMALL, i == ui_page ? C_BG : C_MUTED, VG_CENTER);
  }
  for (i = 0; i < 4; i++) {
    int p = PAGE_PARAM[ui_page][i];
    float v = q1000(p);
    vibe_led_ring(VE_1 + i, (v - PARAMS[p].min) / (PARAMS[p].max - PARAMS[p].min), v < 0 && PARAMS[p].max > 0);
    {
      char b[24];
      fmt_param(p, b);
      vibe_link_encoder(VE_1 + i, PARAMS[p].name, b);
    }
  }
  vibe_link_page(PAGE_NAME[ui_page]);
}

void vibe_on_draw(uint16_t *fb)
{
  draw_tick++;
  vg_begin(fb);
  if (help) { vg_controls("LITTLE DRUMMER CONTROLS", HELP, sizeof HELP / sizeof HELP[0] / 2); return; }

  vg_clear(C_BG);
  vg_rect(0, 0, 480, 38, C_PANEL);
  vg_rect(0, 38, 480, 2, C_ACC);
  vg_text("LITTLE DRUMMER", 10, 8, VG_MED, C_GOLD, VG_LEFT);
  {
    char t[40];
    scpy(t, PAGE_NAME[ui_page], sizeof t); scat(t, "  ", sizeof t);
    scat(t, seq_mode() ? "SEQ" : loop_mode() ? "BEAT" : drum_mode() ? "SAMPLE" : "MIDI", sizeof t);
    vg_text(t, 470, 10, VG_SMALL, C_MUTED, VG_RIGHT);
  }
  draw_tabs();
  draw_param_row();
  if (ui_page == UI_SOUND) draw_pad_grid();
  else if (ui_page == UI_LOOP) draw_loop();
  else if (ui_page == UI_KIT || ui_page == UI_BEAT) draw_browser();
  else if (ui_page == UI_SEQ) draw_seq();
  else draw_knob_page();
  draw_footer();

  meter_l = meter_l * 0.86f + (float)aget(&peak_l) * 0.14f;
  meter_r = meter_r * 0.86f + (float)aget(&peak_r) * 0.14f;
  for (int i = 0; i < LD_PADS; i++) {
    int h = aget(&pad_hit[i]);
    if (h != last_hit[i] && h > 0) pad_flash[i] = 10;
    last_hit[i] = h;
    if (pad_flash[i] > 0) pad_flash[i]--;
  }
  vibe_led_button(VB_PLAY, C_AVO, 0.35f);
  vibe_led_button(VB_STOP, C_RED, 0.25f);
  vibe_led_button(VB_REC, C_RED, seq_arm ? 1.0f : 0.15f);
  vibe_led_button(VB_F1, param_i(P_PAD_MODE) ? C_ACC : C_BLUE, 0.7f);

  vf_begin();
  for (int i = 0; i < 4; i++) vf_encoder(VE_1 + i, 8 + i * 118, 72, 112, 36);
  if (ui_page == UI_SOUND || ui_page == UI_LOOP) {
    for (int i = 0; i < LD_PADS; i++) vf_button(100 + i, 8 + (i & 3) * 116, 116 + (i >> 2) * 38, 112, 36);
  } else if (ui_page == UI_KIT || ui_page == UI_BEAT) {
    for (int i = 0; i < 6 && i < nlines; i++) vf_button(200 + i, 8, 130 + i * 22, 464, 21);
  } else if (ui_page == UI_SEQ) {
    vf_button(328, 8, 108, 32, 18);
    for (int row = 0; row < SEQ_VIEW_LANES; row++)
      vf_button(320 + row, 8, SEQ_Y + row * SEQ_LANE_H, 32, SEQ_LANE_H - 1);
    for (int beat = 0; beat < LD_SEQ_BEATS; beat++)
      vf_button(300 + beat, SEQ_X + beat * SEQ_BEAT_W, SEQ_Y,
                SEQ_BEAT_W - 1, SEQ_VIEW_LANES * SEQ_LANE_H);
  }
  for (int i = 0; i < 6; i++) vf_key(VB_F1 + i, 8 + i * 78, 283, 74, 34);
  vf_end(C_ACC);

  if (status_pending) {
    build_status();
    if (vibe_editor_post((const uint8_t *)js, js_len) >= 0) status_pending = 0;
  }
  work();
}

/* ---- init ------------------------------------------------------------------------------------------- */
static void init_note_params(void)
{
  int i, lane;
  char num[12];
  for (i = 0; i < LD_PADS; i++) {
    scpy(note_id[i], "pad_note_", sizeof note_id[i]);
    scat(note_id[i], vg_itoa(i + 1, num), sizeof note_id[i]);
    note_id_p[i] = note_id[i];
    scpy(note_name[i], "Pad ", sizeof note_name[i]);
    scat(note_name[i], vg_itoa(i + 1, num), sizeof note_name[i]);
    note_name_p[i] = note_name[i];
    PARAMS[P_PAD_NOTE0 + i].id = note_id_p[i];
    PARAMS[P_PAD_NOTE0 + i].name = note_name_p[i];
    PARAMS[P_PAD_NOTE0 + i].min = 0.0f;
    PARAMS[P_PAD_NOTE0 + i].max = 127.0f;
    PARAMS[P_PAD_NOTE0 + i].def = (float)(36 + i);
    PARAMS[P_PAD_NOTE0 + i].unit = "";
    PARAMS[P_PAD_NOTE0 + i].steps = 0;
    PARAMS[P_PAD_NOTE0 + i].choices = 0;
    GROUPS[P_PAD_NOTE0 + i] = "F · LOOPS";
    aset(&pv[P_PAD_NOTE0 + i], scaled(PARAMS[P_PAD_NOTE0 + i].def));

    scpy(lane_id[i], "pad_lane_", sizeof lane_id[i]);
    scat(lane_id[i], vg_itoa(i + 1, num), sizeof lane_id[i]);
    lane_id_p[i] = lane_id[i];
    scpy(lane_name[i], "Pad ", sizeof lane_name[i]);
    scat(lane_name[i], vg_itoa(i + 1, num), sizeof lane_name[i]);
    scat(lane_name[i], " lane", sizeof lane_name[i]);
    lane_name_p[i] = lane_name[i];
    PARAMS[P_PAD_LANE0 + i].id = lane_id_p[i];
    PARAMS[P_PAD_LANE0 + i].name = lane_name_p[i];
    PARAMS[P_PAD_LANE0 + i].min = 0.0f;
    PARAMS[P_PAD_LANE0 + i].max = (float)(LD_SEQ_LANES - 1);
    lane = ld_kit_slot_for_note(ld_kit_pad_note(i));
    if (lane < 0 || lane >= LD_SEQ_LANES) lane = 0;
    PARAMS[P_PAD_LANE0 + i].def = (float)lane;
    PARAMS[P_PAD_LANE0 + i].unit = "";
    PARAMS[P_PAD_LANE0 + i].steps = LD_SEQ_LANES;
    PARAMS[P_PAD_LANE0 + i].choices = LD_KIT_NAME;
    GROUPS[P_PAD_LANE0 + i] = "G · SEQ";
  }
  for (i = 0; i < LD_SEQ_LANES; i++) {
    scpy(lane_enable_id[i], "seq_lane_enable_", sizeof lane_enable_id[i]);
    scat(lane_enable_id[i], vg_itoa(i + 1, num), sizeof lane_enable_id[i]);
    lane_enable_id_p[i] = lane_enable_id[i];
    scpy(lane_enable_name[i], "Lane ", sizeof lane_enable_name[i]);
    scat(lane_enable_name[i], vg_itoa(i + 1, num), sizeof lane_enable_name[i]);
    scat(lane_enable_name[i], " active", sizeof lane_enable_name[i]);
    lane_enable_name_p[i] = lane_enable_name[i];
    PARAMS[P_SEQ_LANE_ENABLE0 + i].id = lane_enable_id_p[i];
    PARAMS[P_SEQ_LANE_ENABLE0 + i].name = lane_enable_name_p[i];
    PARAMS[P_SEQ_LANE_ENABLE0 + i].min = 0.0f;
    PARAMS[P_SEQ_LANE_ENABLE0 + i].max = 1.0f;
    PARAMS[P_SEQ_LANE_ENABLE0 + i].def = 1.0f;
    PARAMS[P_SEQ_LANE_ENABLE0 + i].unit = "";
    PARAMS[P_SEQ_LANE_ENABLE0 + i].steps = 2;
    PARAMS[P_SEQ_LANE_ENABLE0 + i].choices = ENABLE_CHOICES;
    GROUPS[P_SEQ_LANE_ENABLE0 + i] = "G · SEQ";
  }
}

/* The patch bank is authoritative after a store / media restore. */
static void sync_patch_params(void)
{
  int slot = patch_slot(), src, preset;
  if (slot < 0 || slot >= LD_PATCH_SLOTS) slot = 0;
  src = g_ld_patches[slot].src;
  preset = g_ld_patches[slot].preset;
  if (src < 0 || src >= LD_SRC_N) src = LD_SRC_SAMPLE;
  if (preset < 0 || preset > 15) preset = 0;
  if (param_i(P_PAD_SOURCE) != src) {
    aset(&pv[P_PAD_SOURCE], scaled((float)src));
    vibe_param_set(P_PAD_SOURCE, (float)src);
  }
  if (param_i(P_PAD_PRESET) != preset) {
    aset(&pv[P_PAD_PRESET], scaled((float)preset));
    vibe_param_set(P_PAD_PRESET, (float)preset);
  }
}

void vibe_on_init(float sample_rate)
{
  int i;
  sr = sample_rate > 1000.0f ? sample_rate : 48000.0f;
  init_note_params();
  for (i = 0; i < P_COUNT; i++) aset(&pv[i], scaled(PARAMS[i].def));

  vibe_params(PARAMS, P_COUNT);
  vibe_param_groups(GROUPS);
  vibe_editor_cards(CARDS, sizeof CARDS / sizeof CARDS[0]);
  vibe_editor_accent(C_ACC);
  vibe_editor_tab_color("A", C_ACC);
  vibe_editor_tab_color("B", C_GOLD);
  vibe_editor_tab_color("C", C_BLUE);
  vibe_editor_tab_color("D", C_VIOLET);
  vibe_editor_tab_color("E", C_AVO);
  vibe_editor_tab_color("F", C_BLUE);
  vibe_editor_tab_color("G", C_VIOLET);
  for (i = 0; i < P_COUNT; i++) vibe_editor_control(i, PARAMS[i].steps > 1 ? VIBE_CTL_MENU : VIBE_CTL_KNOB);
  vibe_param_help(P_PAD_MODE, "MIDI toggles a pad's MIDI beat; SAMPLE hits the kit; BEAT toggles an audio loop; SEQUENCER selects a lane.");
  vibe_param_help(P_SELECT_PAD, "The pad shown in the grid; A / B or DATA walk through all 16. A MIDI package maps pad1…pad16.");
  vibe_param_help(P_KIT_SLOT, "Kit slot for uploads and patches. Selecting a pad targets that slot; Editor Source / Preset edit the target.");
  vibe_param_help(P_TEMPO, "Tempo for factory beats and MIDI files without a tempo meta event.");
  vibe_param_help(P_TEMPO_SYNC, "DAW uses the host tempo when one is available; FILE uses each MIDI file's own tempo.");
  vibe_param_help(P_HUMANIZE, "Small, deterministic velocity variations, DrumGizmo-style.");
  vibe_param_help(P_REVERB, "Room reverb after the ping-pong echo.");
  vibe_param_help(P_PAD_SOURCE, "Per kit slot: loaded/generated sample, built-in synth, DX2, DX6 or Nuked OPL3.");
  vibe_param_help(P_PAD_PRESET, "Factory drum recipe for the selected source in the selected kit slot.");
  vibe_param_help(P_LOOP_GAIN, "Level of all BEAT-NICK loop decks before the master bus.");
  vibe_param_help(P_LOOP_SYNC, "OFF runs free; BEAT / BAR start a queued deck on the next host grid line.");
  vibe_param_help(P_SEQ_PATTERN, "One of 16 patterns, 16 beats in four bars and 16 kit lanes shown eight at a time; F2 exports it to the pad.");
  vibe_param_help(P_SEQ_LANE, "Instrument lane 1..16. In the Editor, assign each SEQ pad a lane and toggle its rehearsal on or off.");
  vibe_param_help(P_SEQ_STEP, "Selected beat 1..16. Touch a beat cell or press ENTER to toggle it; REC writes pad notes here.");
  vibe_param_help(P_SEQ_VELOCITY, "Velocity written by a touch, ENTER or a live-recorded pad / MIDI note.");

  vibe_notes(VIBE_NOTES);
  vibe_keys_octave(2);
  vibe_tempo_set(112.0f);
  vf_mode(VF_ON_HOLD);
  vf_clicks(1);
  vf_set_focus(P_VOLUME);
  for (i = 0; i < 6; i++) {
    char b[8];
    scpy(b, K_LABEL[i], sizeof b);
    vibe_label(VB_K1 + i, b);
  }
  label_page = -1;
  refresh_labels();

  ld_kit_init(sr);
  for (i = 0; i < LD_KITS; i++) {
    scpy(kit_file_name[i], "DEFAULT ", sizeof kit_file_name[i]);
    scat(kit_file_name[i], LD_KIT_NAME[i], sizeof kit_file_name[i]);
  }
  ld_fx_init(sr);
  ld_fm_init(sr);
  ld_opl_init(sr);
  bn_loops_init(sr);
  ld_seq_init(sr);
  ld_seq_set_trigger(audio_trigger);
  ld_patch_init();
  ld_patch_store_load();
  ld_patch_media_reload();
  ld_seq_store_load();
  for (i = 0; i < BN_MAX_LOOPS; i++) bn_loop_set_factory(i);
  for (i = 0; i < LD_PADS; i++) {
    ld_beat tmp;
    ld_beat_factory(i & 3, &tmp);
    memcpy(&beats[0][i], &tmp, sizeof tmp);
    __atomic_store_n(&beats[0][i].count, tmp.count, __ATOMIC_RELEASE);
    aset(&active_buf[i], 0);
    aset(&seen_buf[i], 0);
    scpy(beat_name[i], ld_beat_factory_name(i & 3), sizeof beat_name[i]);
    beat_pos[i] = 0.0f;
  }
  load_state();
  sync_patch_params();
  ld_patch_publish();
  aset(&pad_queued, -1);
  set_status("ready - MIDI / SAMPLE / BEAT / SEQ, 16 patterns, DX2 / DX6 / OPL3");
  status_pending = 1;
  dropped_wait = 1;
  src_want = 1;
  vibe_media_dropped(dropped_path, sizeof dropped_path, &dropped_pad, 0, 0);
  work();
  vibe_log("LITTLE DRUMMER 2.1.1 ready - pads target kit slots, beat pads, loops, DX2/DX6/OPL3");
}

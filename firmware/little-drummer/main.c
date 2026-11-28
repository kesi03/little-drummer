/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
/*
 * LITTLE DRUMMER – a drum machine built with VIBE FM SDK 29.
 *
 *   BEAT mode (default): each of the 16 pads holds one Standard MIDI File beat,
 *                        loaded from host media or dropped onto the host window.
 *                        Pressing a pad toggles that beat; a beat plays the kit.
 *   DRUM mode:            pressing a pad (or any MIDI note / keyboard key) hits
 *                        the loaded drum kit directly. Press F1 to switch modes.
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
  P_WIDTH, P_TEMPO_SYNC, P_COUNT
};

static const char *const MODE_CHOICES[2] = { "BEAT", "DRUM" };
static const char *const SYNC_CHOICES[2] = { "FREE", "HOST" };
static const char *const PAD_CHOICES[16] = {
  "PAD 1", "PAD 2", "PAD 3", "PAD 4", "PAD 5", "PAD 6", "PAD 7", "PAD 8",
  "PAD 9", "PAD 10", "PAD 11", "PAD 12", "PAD 13", "PAD 14", "PAD 15", "PAD 16"
};

#define PV(i,n,mi,ma,de,u) { i,n,mi,ma,de,u,0,0 }
#define PE(i,n,mi,ma,de,u,st,ch) { i,n,mi,ma,de,u,st,ch }
static const vibe_param PARAMS[P_COUNT] = {
  PV("volume", "Volume", 0.0f, 1.5f, 0.9f, ""),
  PE("pad_mode", "Pads", 0.0f, 1.0f, 0.0f, "", 2, MODE_CHOICES),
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
  PE("tempo_sync", "Tempo source", 0.0f, 1.0f, 0.0f, "", 2, SYNC_CHOICES)
};

static const char *const GROUPS[P_COUNT] = {
  "A · PADS", "A · PADS", "A · PADS", "B · KIT", "C · BEAT", "C · BEAT", "C · BEAT",
  "B · KIT", "B · KIT", "D · FX", "D · FX", "E · SPACE", "E · SPACE", "D · FX", "C · BEAT"
};

static const vibe_card CARDS[] = {
  { "PADS", 5, "16 beat slots · F1 switches BEAT / DRUM" },
  { "KIT", 4, "Load WAVs from host media onto GM slots" },
  { "BEAT", 7, "Load a .mid onto a pad, then press it" },
  { "FX", 6, "Tape, comp, phase, chorus, tone" },
  { "SPACE", 6, "Room and echo" }
};

static const char *const HELP[] = {
  "KEYS", "hit the drum kit", "MIDI NOTES", "hit the drum kit (GM map)",
  "PADS", "BEAT: toggle beat · DRUM: hit kit", "F1", "BEAT / DRUM mode",
  "F2", "clear pad / load selected file", "F3", "play selected pad",
  "F4", "stop every beat", "F5", "save state", "F6", "next page",
  "K1-K6", "SOUND · KIT · BEAT · FX · MIX · SEQ", "E1-E4", "the four values on screen",
  "A / B", "previous / next pad", "DATA", "choose in a list or a pad",
  "ENTER", "open a file / toggle pad", "RETURN", "up a folder / back to SOUND",
  "PLAY / STOP", "start / stop every beat", "HOME", "this overview"
};

enum { UI_SOUND, UI_KIT, UI_BEAT, UI_FX, UI_MIX, UI_SEQ, UI_N };
static const char *const PAGE_NAME[UI_N] = { "SOUND", "KIT", "BEAT", "FX", "MIX", "SEQ" };
static const char *const K_LABEL[UI_N] = { "SOUND", "KIT", "BEAT", "FX", "MIX", "SEQ" };
static const char *const F_LABEL[6] = { "MODE", "LOAD", "PLAY", "STOP", "SAVE", "NEXT" };
static const int PAGE_PARAM[UI_N][4] = {
  { P_VOLUME, P_PAD_MODE, P_SELECT_PAD, P_TEMPO },
  { P_KIT_SLOT, P_KIT_GAIN, P_BRIGHT, P_VOLUME },
  { P_SELECT_PAD, P_TEMPO, P_SWING, P_HUMANIZE },
  { P_DRIVE, P_COMP, P_BRIGHT, P_WIDTH },
  { P_VOLUME, P_KIT_GAIN, P_REVERB, P_DELAY },
  { P_SELECT_PAD, P_TEMPO, P_SWING, P_TEMPO_SYNC }
};
static const char *const ENC_NAME[4] = { "VALUE 1", "VALUE 2", "VALUE 3", "VALUE 4" };

/* ---- cross-flow, single-writer values -------------------------------------------------------------- */
static float sr;
static volatile int pv[P_COUNT];
static volatile int pad_run[LD_PADS];       /* control -> audio */
static volatile int pad_hit[LD_PADS];       /* audio -> control */
static volatile int pad_pos[LD_PADS];       /* audio -> control, 0..1000 */
static volatile int active_buf[LD_PADS];    /* control -> audio */
static volatile int seen_buf[LD_PADS];      /* audio -> control */
static volatile int peak_l, peak_r;         /* audio -> control */

static ld_beat beats[LD_BEAT_BUFS][LD_PADS];
static int ui_page, help, draw_tick, status_pending;
static int pad_flash[LD_PADS], last_hit[LD_PADS], meter_l, meter_r;
static char beat_name[LD_PADS][44];

/* ---- event queue: control -> audio ------------------------------------------------------------------ */
enum { Q_NOTE = 1, Q_START, Q_STOP, Q_ALLSTOP };
static volatile uint8_t q_type[LD_QUEUE], q_note[LD_QUEUE], q_vel[LD_QUEUE];
static volatile int qw, qr;

static int aget(const volatile int *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void aset(volatile int *p, int v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static int scaled(float v) { return (int)(v * 1000.0f + (v >= 0 ? 0.5f : -0.5f)); }
static float q1000(int i) { return (float)aget(&pv[i]) * 0.001f; }
static int selpad(void) { int p = (int)q1000(P_SELECT_PAD); return p < 0 ? 0 : (p >= LD_PADS ? LD_PADS - 1 : p); }
static int drum_mode(void) { return q1000(P_PAD_MODE) >= 0.5f; }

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
  if (!from_host) vibe_param_set(i, v);
}

/* ---- media browser / loader (control flow only) ---------------------------------------------------- */
enum { R_IDLE, R_MIDI, R_WAV_HEADER, R_WAV_SKIP, R_WAV_DATA };
enum { LOAD_NONE, LOAD_BEAT, LOAD_KIT };
static char srcs[1024], cur[VIBE_MEDIA_PATH], lines[24][128], status[96], dropped_path[VIBE_MEDIA_PATH];
static char load_name[48], rpath[VIBE_MEDIA_PATH];
static int nsrc, nlines, sel, top, src_want, list_want, rstate, parse_wait;
static int load_kind, load_slot, dropped_wait;
static uint64_t roff, wav_skip;
static uint8_t filebuf[LD_MIDI_MAX];
static int file_len;
static uint8_t whead[4096];
static int whead_len, wav_rate, wav_ch, wav_bits, wav_tag, wav_frames, wav_carry_n, dropped_pad;
static uint8_t wav_carry[16];

/* Editor uploads (SDK 16): the custom page unpacks a ZIP and streams each WAV
 * or .mid here in <= 2048-byte chunks.  The staging buffer lives in the control
 * flow; the kit slot itself is handed over with ld_kit_sample_begin/commit. */
#define LD_UPLOAD_MAX   (LD_SAMPLE_MAX * 4 + 8192)  /* 32-bit stereo sample + WAV headers */
#define LD_UPLOAD_CHUNK 2048
enum { UP_NONE = 0, UP_KIT = 1, UP_BEAT = 2 };
static uint8_t up_data[LD_UPLOAD_MAX];
static int up_len, up_off, up_slot, up_kind, up_active, upload_wait;
static char up_name[48];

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

static void set_status(const char *s) { scpy(status, s, sizeof status); }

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
  if (has_ext(rpath, ".mid") || has_ext(rpath, ".midi")) {
    load_kind = LOAD_BEAT; load_slot = selpad(); rstate = R_MIDI; parse_wait = 0;
    file_len = 0; roff = 0; scpy(load_name, name_of(sel), sizeof load_name);
    set_status("reading MIDI beat");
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

static int publish_beat(int slot, const ld_beat *src, const char *name)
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
  aset(&pad_run[slot], 1);
  post(Q_START, slot, 0);
  set_status("beat loaded - pad is playing");
  return 1;
}

static int wav_le16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint32_t wav_le32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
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
  if (parse_wait) {
    ld_beat tmp;
    int slot = load_slot, n;
    if (rstate != R_IDLE) return;
    if (slot < 0 || slot >= LD_PADS) { parse_wait = 0; set_status("bad pad"); return; }
    n = ld_midi_parse(filebuf, file_len, &tmp);
    if (n < 1) { parse_wait = 0; set_status("not a playable .mid"); return; }
    if (!publish_beat(slot, &tmp, load_name)) return;
    parse_wait = 0;
    return;
  }
  if (rstate == R_MIDI) {
    for (k = 0; k < 8 && rstate == R_MIDI; k++) {
      int want = LD_MIDI_MAX - file_len;
      if (want <= 0) { rstate = R_IDLE; set_status("MIDI file too big"); break; }
      if (want > (int)sizeof b) want = sizeof b;
      r = vibe_media_read(rpath, roff, b, want);
      if (r == VIBE_MEDIA_PENDING) break;
      if (r < 0) { rstate = R_IDLE; set_status("MIDI file gone"); break; }
      if (r == 0) { rstate = R_IDLE; parse_wait = 1; break; }
      if (file_len + r <= LD_MIDI_MAX) { memcpy(filebuf + file_len, b, r); file_len += r; }
      roff += (uint64_t)r;
    }
    return;
  }
  if (rstate == R_WAV_HEADER) {
    r = vibe_media_read(rpath, roff, whead + whead_len, sizeof whead - whead_len);
    if (r == VIBE_MEDIA_PENDING) return;
    if (r < 0) { rstate = R_IDLE; set_status("WAV file gone"); return; }
    whead_len += r; roff += (uint64_t)r;
    if (r == 0 || whead_len >= 44 || whead_len >= (int)sizeof whead) {
      if (parse_wav_header(whead, whead_len) < 0) {
        rstate = R_IDLE; ld_kit_sample_abort(load_slot); set_status("unsupported WAV");
        return;
      }
      if (wav_skip > roff) wav_skip -= roff; else wav_skip = 0;
      roff = 0; wav_frames = 0; wav_carry_n = 0;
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
      if (frame < 1) { rstate = R_IDLE; break; }
      if (want > (int)sizeof b) want = (sizeof b / frame) * frame;
      if (want <= 0) { rstate = R_IDLE; break; }
      r = vibe_media_read(rpath, roff, b, want);
      if (r == VIBE_MEDIA_PENDING) break;
      if (r < 0) { rstate = R_IDLE; set_status("WAV file gone"); break; }
      if (r == 0) {
        rstate = R_IDLE;
        ld_kit_sample_commit(load_slot, wav_frames, wav_rate, wav_ch);
        set_status("drum sample loaded");
        break;
      }
      wav_bytes_to_floats(load_slot, b, r);
      roff += (uint64_t)r;
    }
    return;
  }
  if (dropped_wait) {
    char p[VIBE_MEDIA_PATH]; int pad = -1, x = -1, y = -1;
    while (vibe_media_dropped(p, sizeof p, &pad, &x, &y) > 0) {
      int slot = pad >= 0 && pad < LD_PADS ? pad : selpad();
      if (has_ext(p, ".mid") || has_ext(p, ".midi")) {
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
      }
    }
  }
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
    set_status("kit WAV loaded"); status_pending = 1;
  } else if (up_kind == UP_BEAT) {
    ld_beat tmp;
    int n;
    if (up_slot < 0 || up_slot >= LD_PADS) { set_status("bad pad"); status_pending = 1; up_active = 0; return; }
    if (aget(&seen_buf[up_slot]) != aget(&active_buf[up_slot])) { upload_wait = 1; return; }
    n = ld_midi_parse(up_data, up_len, &tmp);
    if (n < 1) { set_status("not a playable .mid"); status_pending = 1; up_active = 0; return; }
    if (!publish_beat(up_slot, &tmp, up_name)) { upload_wait = 1; return; }
    status_pending = 1;
  }
  up_active = 0;
}

static void work(void)
{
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
  if (n < (P_COUNT + 4) * (int)sizeof(int) || buf[0] != 0x4c445231) return;
  for (i = 0; i < P_COUNT; i++) {
    int v = buf[i + 1];
    if (v >= scaled(PARAMS[i].min) && v <= scaled(PARAMS[i].max)) aset(&pv[i], v);
  }
  ui_page = buf[P_COUNT + 1];
  if (ui_page < 0 || ui_page >= UI_N) ui_page = UI_SOUND;
  for (i = 0; i < LD_PADS; i++) pad_run[i] = 0;   /* never auto-start a loaded beat */
}

/* ---- actions ---------------------------------------------------------------------------------------- */
static void pad_action(int pad)
{
  if (pad < 0 || pad >= LD_PADS) return;
  set_param(P_SELECT_PAD, (float)pad, 0);
  if (drum_mode()) {
    post(Q_NOTE, ld_kit_pad_note(pad), 112);
    pad_flash[pad] = 10;
  } else {
    int run = !aget(&pad_run[pad]);
    aset(&pad_run[pad], run);
    post(run ? Q_START : Q_STOP, pad, 0);
    if (run) pad_flash[pad] = 10;
  }
}

static void start_pad(int pad)
{
  if (pad < 0 || pad >= LD_PADS) return;
  aset(&pad_run[pad], 1); post(Q_START, pad, 0); pad_flash[pad] = 10;
}
static void stop_pad(int pad)
{
  if (pad < 0 || pad >= LD_PADS) return;
  aset(&pad_run[pad], 0); post(Q_STOP, pad, 0);
}
static void stop_all(void)
{
  int i;
  for (i = 0; i < LD_PADS; i++) stop_pad(i);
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
static void toggle_mode(void)
{
  set_param(P_PAD_MODE, drum_mode() ? 0.0f : 1.0f, 0);
  set_status(drum_mode() ? "DRUM: pads and MIDI hit the kit" : "BEAT: pads toggle MIDI files");
}
static void next_page(int d)
{
  ui_page += d;
  if (ui_page < 0) ui_page = UI_N - 1;
  if (ui_page >= UI_N) ui_page = 0;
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
      int i, nl;
      if (n < 8) { up_active = 0; set_status("bad upload header"); return; }
      up_len = (int)wav_le32(b + 1); up_slot = b[5]; up_kind = b[6]; nl = b[7];
      if (up_len < 1 || up_len > LD_UPLOAD_MAX || nl < 1 || n < 8 + nl ||
          (up_kind == UP_KIT && up_slot >= LD_KITS) ||
          (up_kind == UP_BEAT && up_slot >= LD_PADS) ||
          (up_kind != UP_KIT && up_kind != UP_BEAT)) {
        up_active = 0; set_status("bad upload header"); return;
      }
      if (nl > (int)sizeof up_name - 1) nl = (int)sizeof up_name - 1;
      for (i = 0; i < nl; i++) {
        char c = (char)b[8 + i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) c = '_';
        up_name[i] = c;
      }
      up_name[nl] = 0;
      up_off = 0; up_active = 1; upload_wait = 0;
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
    case 0x21: store_state(); break;
    case 0x22: stop_all(); break;
    case 0x23: stop_all(); break;
    case 0x60: toggle_mode(); break;
    case 0x61: next_page(1); break;
    case 0x62: next_page(-1); break;
    case 0x63: ui_page = UI_KIT; break;
    case 0x64: ui_page = UI_BEAT; break;
    default:
      if (b[0] >= 0x30 && b[0] < 0x40) pad_action(b[0] - 0x30);
      else if (b[0] >= 0x40 && b[0] < 0x50) set_param(P_SELECT_PAD, (float)(b[0] - 0x40), 0);
      else if (b[0] >= 0x50 && b[0] < 0x60) clear_pad(b[0] - 0x50);
      break;
  }
}

static void build_status(char *out, int max)
{
  int i, n = 0;
  const char *m = drum_mode() ? "DRUM" : "BEAT";
  n += scpy(out, "LITTLE DRUMMER ", max);
  n += scat(out, m, max); n += scat(out, " | KIT ", max);
  n += scat(out, LD_KIT_NAME[(int)q1000(P_KIT_SLOT) & 15], max);
  n += scat(out, " | ", max); n += scat(out, status, max);
  for (i = 0; i < LD_PADS; i++) {
    char t[80], num[12];
    scpy(t, "\nP", sizeof t); scat(t, vg_itoa(i + 1, num), sizeof t);
    scat(t, " ", sizeof t); scat(t, beat_name[i], sizeof t);
    scat(t, aget(&pad_run[i]) ? " PLAY" : " STOP", sizeof t);
    scat(t, " ", sizeof t); scat(t, vg_itoa(aget(&pad_pos[i]) / 10, num), sizeof t);
    scat(t, "%", sizeof t);
    if (n + (int)strlen(t) >= max) break;
    scat(out, t, max); n = (int)strlen(out);
  }
}

/* ---- events ----------------------------------------------------------------------------------------- */
void vibe_on_event(const vibe_event *e)
{
  int id = -1, r = vf_event(e, &id);
  if (r == VF_PRESS && id >= 100 && id < 100 + LD_PADS) { pad_action(id - 100); return; }
  if (r == VF_PRESS && id >= 200 && id < 200 + 24) {
    if (id - 200 < nlines) { sel = id - 200; top = sel; }
    return;
  }
  if (r == VF_CHANGED) return;
  if (r != VF_NO) return;

  switch (e->type) {
    case VIBE_EV_MEDIA:
      if (e->id == VIBE_MEDIA_EV_SOURCES) { src_want = 1; work(); }
      else if (e->id == VIBE_MEDIA_EV_READY) work();
      else if (e->id == VIBE_MEDIA_EV_DROPPED) { dropped_wait = 1; work(); }
      return;
    case VIBE_EV_NOTE:
      if (e->down) post(Q_NOTE, e->id, (int)(e->value * 127.0f));
      return;
    case VIBE_EV_MIDI:
      if ((e->midi[0] & 0xf0) == 0x90 && e->midi[2] > 0)
        post(Q_NOTE, e->midi[1], e->midi[2]);
      return;
    case VIBE_EV_PAD:
      if (e->down) { pad_action(e->id); vibe_led_pad(e->id, C_ACC, 1.0f); }
      return;
    case VIBE_EV_SAVE:
      store_state(); return;
    case VIBE_EV_EDITOR_DATA:
      handle_editor((int)e->value); return;
    case VIBE_EV_PARAM:
      set_param(e->id, e->value, 1); return;
    case VIBE_EV_TOUCH: {
      int x = VIBE_TOUCH_X(e), y = VIBE_TOUCH_Y(e), i;
      if (e->id != VIBE_TOUCH_DOWN || help) return;
      if (y >= 41 && y < 68) {
        for (i = 0; i < UI_N; i++) {
          int tx = 8 + i * 78;
          if (x >= tx && x < tx + 74) { ui_page = i; return; }
        }
      }
      if (ui_page == UI_SOUND && y >= 116 && y < 268) {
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
      return;
    }
    case VIBE_EV_ENCODER:
      if (e->id >= VE_1 && e->id <= VE_4) {
        int p = PAGE_PARAM[ui_page][e->id - VE_1];
        set_param(p, q1000(p) + e->value * (p == P_TEMPO ? 1.0f : 0.02f), 0);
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
        else ui_page = UI_SOUND;
        return;
      }
      if (e->id >= VB_K1 && e->id <= VB_K6) { ui_page = e->id - VB_K1; return; }
      if (e->id >= VB_F1 && e->id <= VB_F6) {
        switch (e->id - VB_F1) {
          case 0: toggle_mode(); break;
          case 1:
            if (ui_page == UI_KIT || ui_page == UI_BEAT) open_sel();
            else clear_pad(selpad());
            break;
          case 2:
            if (drum_mode()) post(Q_NOTE, ld_kit_pad_note(selpad()), 112);
            else start_pad(selpad());
            break;
          case 3: stop_all(); break;
          case 4: store_state(); break;
          case 5: next_page(1); break;
        }
        return;
      }
      if (e->id == VB_ENTER || e->id == VB_DATA_PUSH) {
        if (ui_page == UI_KIT || ui_page == UI_BEAT) open_sel();
        else pad_action(selpad());
        return;
      }
      if (e->id == VB_PLAY) {
        if (drum_mode()) post(Q_NOTE, ld_kit_pad_note(selpad()), 120);
        else for (int i = 0; i < LD_PADS; i++) if (aget(&pad_run[i])) start_pad(i);
        return;
      }
      if (e->id == VB_STOP) { stop_all(); return; }
      if (e->id == VB_REC) { pad_action(selpad()); return; }
      if (e->id == VB_LEFT) { next_page(-1); return; }
      if (e->id == VB_RIGHT) { next_page(1); return; }
      if (e->id == VB_MENU) { toggle_help(); return; }
      return;
    default: return;
  }
}

/* ---- audio ------------------------------------------------------------------------------------------ */
static int audio_run[LD_PADS];
static float beat_pos[LD_PADS];

void vibe_on_audio(const float *in, float *l, float *r, int frames)
{
  ld_kit_ctrl kc;
  ld_fx_ctrl fc;
  float vol, bpm = q1000(P_TEMPO);
  const vibe_transport_info *tr;
  int i, j, head;
  (void)in;
  fc.drive = q1000(P_DRIVE); fc.comp = q1000(P_COMP);
  fc.low = 0.35f; fc.high = q1000(P_BRIGHT); fc.space = q1000(P_REVERB);
  fc.delay = q1000(P_DELAY); fc.width = q1000(P_WIDTH); fc.master = q1000(P_VOLUME);
  kc.gain = q1000(P_KIT_GAIN); kc.tone = q1000(P_BRIGHT);
  kc.decay = 0.5f; kc.humanize = q1000(P_HUMANIZE);
  vol = 0.55f + 0.55f * q1000(P_VOLUME);
  tr = vibe_transport();
  if (tr && tr->has && tr->playing && tr->bpm > 20.0f && q1000(P_TEMPO_SYNC) >= 0.5f) bpm = tr->bpm;

  VIBE_ACQUIRE();
  head = qw;
  for (; qr != head; qr = (qr + 1) % LD_QUEUE) {
    int t = q_type[qr], note = q_note[qr], vel = q_vel[qr];
    if (t == Q_NOTE) ld_kit_trigger(note, vel, ((note % 5) - 2) * 0.22f);
    else if (t == Q_START) { audio_run[note & 15] = 1; beat_pos[note & 15] = 0.0f; }
    else if (t == Q_STOP) { audio_run[note & 15] = 0; beat_pos[note & 15] = 0.0f; }
    else if (t == Q_ALLSTOP) for (j = 0; j < LD_PADS; j++) { audio_run[j] = 0; beat_pos[j] = 0.0f; }
  }

  for (i = 0; i < LD_PADS; i++) {
    int bi, count, tpq, step, notei;
    float start, adv, swing, human;
    ld_beat *b;
    bi = __atomic_load_n(&active_buf[i], __ATOMIC_ACQUIRE);
    if (bi < 0 || bi >= LD_BEAT_BUFS) bi = 0;
    /* Acknowledge every block, running or not: the control flow may swap a
       stopped pad's buffer and needs the handshake to complete. */
    __atomic_store_n(&seen_buf[i], bi, __ATOMIC_RELEASE);
    if (!audio_run[i]) { aset(&pad_pos[i], 0); continue; }
    b = &beats[bi][i];
    count = b->count;
    tpq = b->tpq > 0 ? b->tpq : 96;
    step = tpq / 4; if (step < 1) step = 1;
    if (count < 1) { audio_run[i] = 0; continue; }
    swing = q1000(P_SWING); human = q1000(P_HUMANIZE);
    adv = (bpm / 60.0f) * (float)tpq / sr * (float)frames;
    start = beat_pos[i];
    beat_pos[i] = start + adv;
    for (notei = 0; notei < count && notei < LD_BEAT_NOTES; notei++) {
      ld_note *n = &b->n[notei];
      int tick = n->tick, vel = n->vel, h;
      if (swing > 0.0f && (tick / step) & 1) tick += (int)(swing * (float)tpq * 0.125f);
      if (tick > start && tick <= beat_pos[i]) {
        h = ((i * 71 + n->note * 37 + n->tick * 13) % 17) - 8;
        vel = (int)(vel * (1.0f + human * 0.055f * (float)h));
        if (vel < 1) vel = 1; if (vel > 127) vel = 127;
        ld_kit_trigger(n->note, vel, ((n->note % 5) - 2) * 0.20f);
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
    int x = 8 + i * 78;
    int on = ui_page == i;
    vg_round(x, 41, 74, 26, 5, on ? C_ACC : C_PANEL2);
    vg_text(PAGE_NAME[i], x + 37, 46, VG_BOLD, on ? C_BG : C_MUTED, VG_CENTER);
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
  int p;
  for (p = 0; p < LD_PADS; p++) {
    int col = p & 3, row = p >> 2, x = 8 + col * 116, y = 116 + row * 38;
    int run = aget(&pad_run[p]), hit = pad_flash[p], sel = selpad() == p;
    uint32_t c = PAD_COL[p];
    char t[24], n[12];
    vg_round(x, y, 112, 36, 5, hit > 4 ? c : run ? C_PANEL2 : C_PANEL);
    vg_frame(x, y, 112, 36, sel ? 2 : 1, sel ? C_CREAM : (run ? c : 0x3A2B48));
    scpy(t, drum_mode() ? LD_KIT_NAME[ld_kit_slot_for_note(ld_kit_pad_note(p))] : beat_name[p], sizeof t);
    vg_text(t, x + 6, y + 3, VG_SMALL, hit > 2 ? C_CREAM : C_CREAM, VG_LEFT);
    scpy(t, "P", 24); scat(t, vg_itoa(p + 1, n), 24);
    vg_text(t, x + 106, y + 3, VG_SMALL, run ? c : C_MUTED, VG_RIGHT);
    if (!drum_mode()) {
      int pos = aget(&pad_pos[p]);
      vg_rect(x + 6, y + 25, (int)(100 * pos / 1000), 4, c);
    } else {
      vg_rect(x + 6, y + 25, hit > 0 ? 100 : 0, 4, c);
    }
    vibe_led_pad(p, c, run ? 0.55f : 0.0f);
  }
  vg_text(drum_mode() ? "DRUM: pads / keys / MIDI hit the kit" : "BEAT: press a pad to toggle its MIDI file",
          240, 274, VG_SMALL, C_MUTED, VG_CENTER);
}

static void draw_browser(void)
{
  int i, pathlen;
  char t[128];
  scpy(t, cur[0] ? cur : "MEDIA SOURCES", sizeof t);
  pathlen = (int)strlen(t);
  while (pathlen > 54) { t[53] = '.'; t[54] = 0; pathlen = 54; }
  vg_text(t, 10, 112, VG_SMALL, C_BLUE, VG_LEFT);
  vg_text(ui_page == UI_KIT ? "WAV -> kit slot" : ".mid -> pad", 470, 112, VG_SMALL, C_MUTED, VG_RIGHT);
  if (sel < top) top = sel;
  if (sel >= top + 6) top = sel - 5;
  for (i = top; i < nlines && i < top + 6; i++) {
    int y = 132 + (i - top) * 22;
    if (i == sel) vg_round(8, y - 2, 464, 21, 4, C_PANEL2);
    vg_text(is_dir(i) ? ">>" : ui_page == UI_KIT ? "W" : "M", 14, y, VG_SMALL, C_ACC, VG_LEFT);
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

static void draw_seq(void)
{
  int step, p = selpad(), bi = aget(&active_buf[p]), pos = aget(&pad_pos[p]) / 1000;
  ld_beat *b = &beats[bi][p];
  int count = __atomic_load_n(&b->count, __ATOMIC_ACQUIRE), tpq = b->tpq > 0 ? b->tpq : 96;
  char t[48], n[12];
  for (step = 0; step < 16; step++) {
    int col = step & 7, row = step >> 3, x = 14 + col * 57, y = 120 + row * 46;
    int hit = 0, play = (pos * 16) == step;
    int i;
    for (i = 0; i < count && i < LD_BEAT_NOTES; i++)
      if (b->n[i].tick / (tpq / 4) == step) { hit = b->n[i].vel; break; }
    vg_round(x, y, 52, 38, 5, play ? C_PANEL2 : C_PANEL);
    vg_frame(x, y, 52, 38, play ? 2 : 1, play ? C_ACC : 0x3A2B48);
    if (hit) vg_rect(x + 6, y + 6, (int)(40 * (float)hit / 127.0f), 8, C_GOLD);
    scpy(t, vg_itoa(step + 1, n), sizeof t);
    vg_text(t, x + 26, y + 20, VG_SMALL, C_MUTED, VG_CENTER);
  }
  scpy(t, "PAD ", sizeof t); scat(t, vg_itoa(p + 1, n), sizeof t);
  scat(t, "  ", sizeof t); scat(t, beat_name[p], sizeof t);
  vg_text(t, 14, 218, VG_MED, C_GOLD, VG_LEFT);
  vg_text(drum_mode() ? "DRUM mode - MIDI/keys play kit live" : aget(&pad_run[p]) ? "PLAYING - press pad to stop" : "STOPPED - press pad to play",
          14, 244, VG_SMALL, C_MUTED, VG_LEFT);
  vg_text(status, 14, 266, VG_SMALL, C_AVO, VG_LEFT);
}

static void draw_footer(void)
{
  int i;
  for (i = 0; i < 6; i++) {
    int x = 8 + i * 78;
    vg_rect(x, 283, 74, 15, C_PANEL2);
    vg_text(F_LABEL[i], x + 37, 285, VG_SMALL, i == 0 && drum_mode() ? C_ACC : C_CREAM, VG_CENTER);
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
  char st[1024];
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
    scat(t, drum_mode() ? "DRUM" : "BEAT", sizeof t);
    vg_text(t, 470, 10, VG_SMALL, C_MUTED, VG_RIGHT);
  }
  draw_tabs();
  draw_param_row();
  if (ui_page == UI_SOUND) draw_pad_grid();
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
  vibe_led_button(VB_F1, drum_mode() ? C_ACC : C_BLUE, 0.7f);

  vf_begin();
  for (int i = 0; i < 4; i++) vf_encoder(VE_1 + i, 8 + i * 118, 72, 112, 36);
  if (ui_page == UI_SOUND) {
    for (int i = 0; i < LD_PADS; i++) vf_button(100 + i, 8 + (i & 3) * 116, 116 + (i >> 2) * 38, 112, 36);
  } else if (ui_page == UI_KIT || ui_page == UI_BEAT) {
    for (int i = 0; i < 6 && i < nlines; i++) vf_button(200 + i, 8, 130 + i * 22, 464, 21);
  }
  for (int i = 0; i < 6; i++) vf_key(VB_F1 + i, 8 + i * 78, 283, 74, 34);
  vf_end(C_ACC);

  if (status_pending) {
    build_status(st, sizeof st);
    if (vibe_editor_post((const uint8_t *)st, (int)strlen(st)) >= 0) status_pending = 0;
  }
  work();
}

/* ---- init ------------------------------------------------------------------------------------------- */
void vibe_on_init(float sample_rate)
{
  int i;
  sr = sample_rate > 1000.0f ? sample_rate : 48000.0f;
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
  for (i = 0; i < P_COUNT; i++) vibe_editor_control(i, PARAMS[i].steps > 1 ? VIBE_CTL_MENU : VIBE_CTL_KNOB);
  vibe_param_help(P_PAD_MODE, "BEAT: a pad toggles its loaded MIDI file. DRUM: pads, keys and MIDI hit the kit.");
  vibe_param_help(P_SELECT_PAD, "The pad shown in the grid; A / B or DATA walk through all 16.");
  vibe_param_help(P_KIT_SLOT, "Drop a .wav or a kit .zip onto a GM drum slot from the KIT page, host window or Editor.");
  vibe_param_help(P_TEMPO, "Tempo for beats with no own tempo; use HOST to follow the DAW clock.");
  vibe_param_help(P_HUMANIZE, "Small, deterministic velocity variations, DrumGizmo-style.");
  vibe_param_help(P_REVERB, "Room reverb after the ping-pong echo.");

  vibe_notes(VIBE_NOTES);
  vibe_keys_octave(2);
  vibe_tempo_set(112.0f);
  vf_mode(VF_ON_HOLD);
  vf_clicks(1);
  vf_set_focus(P_VOLUME);
  for (i = 0; i < 6; i++) {
    char b[8];
    scpy(b, F_LABEL[i], sizeof b);
    vibe_label(VB_F1 + i, b);
    scpy(b, K_LABEL[i], sizeof b);
    vibe_label(VB_K1 + i, b);
  }

  ld_kit_init(sr);
  ld_fx_init(sr);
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
  aset(&pad_run[0], 1);
  audio_run[0] = 1;
  set_status("ready - F1 switches pad mode");
  status_pending = 1;
  dropped_wait = 1;
  src_want = 1;
  vibe_media_dropped(dropped_path, sizeof dropped_path, &dropped_pad, 0, 0);
  work();
  vibe_log("LITTLE DRUMMER ready - 16 MIDI beat pads, 16 GM slots, ShittyKit built in");
}

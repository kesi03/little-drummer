/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
/*
 * LITTLE DRUMMER sequencer: 16 patterns x 16 lanes x 16 beats, stored as 64
 * sixteenth slots for ld-seq-v1 compatibility.
 *
 * Control flow: init, clear/set/get, beat helpers, MIDI import/export,
 * start/stop and store.
 * Audio flow:   ld_seq_render() only. It triggers kit hits for due steps from
 *               a sample-accurate, fractional playhead; no host calls, no
 *               allocation, no maths library. The playhead is a published
 *               volatile int, so the display can read it without a lock.
 * Commands cross into audio as <= 32-bit single-writer atomics, committed by
 * a generation counter; the audio flow consumes a whole command per block.
 */
#include "seq.h"
#include "kit.h"
#include "vibe.h"                 /* vibe_store_write/read: control flow only */

#define SEQ_FILE        "ld-seq-v1"     /* SDK names: a-z 0-9 . _ -, <= 31 chars */
#define SEQ_MAGIC       0x4c445331      /* 'LDS1' */
#define SEQ_VERSION     1
#define SEQ_WORD        4               /* int is 32-bit in wasm32 */
#define SEQ_HEADER      (2 * SEQ_WORD)  /* magic + version */
#define SEQ_PAT_BYTES   (LD_SEQ_LANES * LD_SEQ_STEPS) /* 1024 velocity bytes */
#define SEQ_FILE_BYTES  (SEQ_HEADER + LD_SEQ_PATTERNS * \
                         (LD_SEQ_NAME_LEN + SEQ_WORD + SEQ_PAT_BYTES))
#define SEQ_BPM_SCALE   100
#define SEQ_SWING_SCALE 1000

_Static_assert(sizeof(int) == 4, "the sequencer store needs 32-bit ints");

/* Patterns: one velocity byte per lane/step. Byte accesses are atomic; the
 * audio flow reads them with __atomic_load_n(), control flow stores with
 * __atomic_store_n(), so editing while playing cannot tear a value. */
static uint8_t seq_data[LD_SEQ_PATTERNS][LD_SEQ_LANES][LD_SEQ_STEPS];
char ld_seq_name[LD_SEQ_PATTERNS][LD_SEQ_NAME_LEN];
static float seq_bpm[LD_SEQ_PATTERNS];       /* control only: exported beat bpm */
static uint8_t seq_file_buf[SEQ_FILE_BYTES]; /* control only: store scratch */

/* control -> audio command (one writer): pattern < 0 means stop. */
static volatile int cmd_gen;
static volatile int cmd_pat = -1;
static volatile int cmd_bpm100;
static volatile int cmd_swing1000;
static volatile int seq_sr100;             /* init -> audio, sample rate * 100 */

/* audio-owned transport. */
static int a_running, a_pat, a_step, a_fire_now;
static float a_phase, a_bpm, a_swing;       /* a_phase: fraction of a_step */
static int seen_gen;
static volatile int seq_playhead;           /* audio writes, display reads */
static unsigned int enabled_lanes = 0xFFFFu; /* audio flow only */

/* Set once from the control flow in vibe_on_init.  The firmware routes sequencer
 * hits through the same per-slot source selection as keys and MIDI notes. */
static ld_seq_trigger_fn seq_trigger;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void put_u32(uint8_t *d, int v) { memcpy(d, &v, SEQ_WORD); }
static int get_u32(const uint8_t *s) { int v; memcpy(&v, s, SEQ_WORD); return v; }

static void name_copy(char *dst, const char *src, int max)
{
  int i = 0;
  while (i < max - 1 && src[i]) { dst[i] = src[i]; i++; }
  dst[i] = 0;
}

static void name_default(char *dst, int pat)
{
  const char *s = "PATTERN ";
  int i = 0, n = pat + 1;
  while (*s) dst[i++] = *s++;
  if (n >= 10) dst[i++] = (char)('0' + n / 10);
  dst[i++] = (char)('0' + n % 10);
  dst[i] = 0;
}

void ld_seq_clear(int pat)
{
  int lane, step;
  if (pat < 0 || pat >= LD_SEQ_PATTERNS) return;
  for (lane = 0; lane < LD_SEQ_LANES; lane++)
    for (step = 0; step < LD_SEQ_STEPS; step++)
      __atomic_store_n(&seq_data[pat][lane][step], 0, __ATOMIC_RELEASE);
  ld_seq_name[pat][0] = 0;
  seq_bpm[pat] = 0.0f;
}

void ld_seq_set(int pat, int lane, int step, int vel)
{
  if (pat < 0 || pat >= LD_SEQ_PATTERNS ||
      lane < 0 || lane >= LD_SEQ_LANES ||
      step < 0 || step >= LD_SEQ_STEPS) return;
  __atomic_store_n(&seq_data[pat][lane][step],
                   (uint8_t)clampi(vel, 0, 127), __ATOMIC_RELEASE);
}

int ld_seq_get(int pat, int lane, int step)
{
  if (pat < 0 || pat >= LD_SEQ_PATTERNS ||
      lane < 0 || lane >= LD_SEQ_LANES ||
      step < 0 || step >= LD_SEQ_STEPS) return 0;
  return __atomic_load_n(&seq_data[pat][lane][step], __ATOMIC_ACQUIRE);
}

/* One visible beat keeps one hit on the first of its four stored slots. */
void ld_seq_beat_set(int pat, int lane, int beat, int vel)
{
  int first, i;
  if (pat < 0 || pat >= LD_SEQ_PATTERNS ||
      lane < 0 || lane >= LD_SEQ_LANES ||
      beat < 0 || beat >= LD_SEQ_BEATS) return;
  first = beat * LD_SEQ_SUBSTEPS;
  for (i = 0; i < LD_SEQ_SUBSTEPS; i++)
    ld_seq_set(pat, lane, first + i, i == 0 ? vel : 0);
}

/* Older 16th patterns still read correctly: the loudest slot wins. */
int ld_seq_beat_get(int pat, int lane, int beat)
{
  int first, i, best = 0;
  if (pat < 0 || pat >= LD_SEQ_PATTERNS ||
      lane < 0 || lane >= LD_SEQ_LANES ||
      beat < 0 || beat >= LD_SEQ_BEATS) return 0;
  first = beat * LD_SEQ_SUBSTEPS;
  for (i = 0; i < LD_SEQ_SUBSTEPS; i++) {
    int v = ld_seq_get(pat, lane, first + i);
    if (v > best) best = v;
  }
  return best;
}

int ld_seq_beat_position(void)
{
  return ld_seq_position() / LD_SEQ_SUBSTEPS;
}

void ld_seq_import_beat(int pat, const ld_beat *b)
{
  int i, unit, count;
  if (pat < 0 || pat >= LD_SEQ_PATTERNS || !b) return;
  ld_seq_clear(pat);
  unit = b->tpq > 0 ? b->tpq : 96;        /* ticks per beat; 96 TPQ -> 96 */
  if (unit < 1) unit = 1;
  count = b->count < LD_BEAT_NOTES ? b->count : LD_BEAT_NOTES;
  for (i = 0; i < count; i++) {
    const ld_note *n = &b->n[i];
    int beat, lane, vel;
    if (n->vel < 1) continue;
    beat = (int)n->tick / unit;            /* quantise down to a beat */
    if (beat < 0 || beat >= LD_SEQ_BEATS) continue; /* > 4 bars: drop */
    lane = ld_kit_slot_for_note(n->note);
    if (lane < 0 || lane >= LD_SEQ_LANES) continue;
    vel = clampi(n->vel, 1, 127);
    /* Several notes can land on one lane/beat: keep the loudest hit. */
    if (vel > ld_seq_beat_get(pat, lane, beat))
      ld_seq_beat_set(pat, lane, beat, vel);
  }
  name_copy(ld_seq_name[pat], b->name, LD_SEQ_NAME_LEN);
  if (b->bpm > 20.0f && b->bpm <= 400.0f) seq_bpm[pat] = b->bpm;
}

void ld_seq_export_beat(int pat, ld_beat *b)
{
  int lane, beat, i, j;
  if (pat < 0 || pat >= LD_SEQ_PATTERNS || !b) return;
  memset(b, 0, sizeof *b);
  b->tpq = 96;
  b->total = 96 * LD_SEQ_BEATS;            /* 4 bars of quarter notes */
  if (seq_bpm[pat] > 20.0f && seq_bpm[pat] <= 400.0f) b->bpm = seq_bpm[pat];
  if (ld_seq_name[pat][0]) name_copy(b->name, ld_seq_name[pat], (int)sizeof b->name);
  else name_default(b->name, pat);
  for (lane = 0; lane < LD_SEQ_LANES; lane++) {
    int note = (int)LD_KIT_NOTE[lane];     /* GM note for this kit slot */
    for (beat = 0; beat < LD_SEQ_BEATS; beat++) {
      int vel = ld_seq_beat_get(pat, lane, beat);
      ld_note *n;
      if (vel < 1) continue;
      if (b->count >= LD_BEAT_NOTES) break;
      n = &b->n[b->count++];
      n->tick = (uint16_t)(beat * b->tpq);
      n->len = (uint16_t)(b->tpq / 2);     /* half-beat gate */
      n->note = (uint8_t)note;
      n->vel = (uint8_t)vel;
    }
  }
  /* Same tick order as the MIDI parser; playback loops notes linearly. */
  for (i = 1; i < b->count; i++) {
    ld_note x = b->n[i];
    j = i - 1;
    while (j >= 0 && b->n[j].tick > x.tick) { b->n[j + 1] = b->n[j]; j--; }
    b->n[j + 1] = x;
  }
}

void ld_seq_start(int pat, float bpm, float swing)
{
  int gen, b100, s1000;
  if (pat < 0 || pat >= LD_SEQ_PATTERNS) return;
  if (bpm < 20.0f) bpm = 20.0f;
  if (bpm > 400.0f) bpm = 400.0f;
  if (swing < 0.0f) swing = 0.0f;
  if (swing > 1.0f) swing = 1.0f;
  b100 = (int)(bpm * (float)SEQ_BPM_SCALE + 0.5f);
  s1000 = (int)(swing * (float)SEQ_SWING_SCALE + 0.5f);
  seq_bpm[pat] = bpm;                     /* control only: export tempo */
  gen = __atomic_load_n(&cmd_gen, __ATOMIC_RELAXED) + 1;
  __atomic_store_n(&cmd_bpm100, b100, __ATOMIC_RELAXED);
  __atomic_store_n(&cmd_swing1000, s1000, __ATOMIC_RELAXED);
  __atomic_store_n(&cmd_pat, pat, __ATOMIC_RELAXED);
  __atomic_store_n(&cmd_gen, gen, __ATOMIC_RELEASE); /* commit last */
}

void ld_seq_stop(void)
{
  int gen = __atomic_load_n(&cmd_gen, __ATOMIC_RELAXED) + 1;
  __atomic_store_n(&cmd_pat, -1, __ATOMIC_RELAXED);
  __atomic_store_n(&cmd_gen, gen, __ATOMIC_RELEASE);
}

void ld_seq_init(float sr)
{
  float r = sr > 1000.0f ? sr : 48000.0f;
  if (!seq_trigger) seq_trigger = ld_kit_trigger;
  __atomic_store_n(&seq_sr100, (int)(r * 100.0f + 0.5f), __ATOMIC_RELEASE);
  ld_seq_stop();                          /* no beat runs until explicitly started */
}

void ld_seq_set_trigger(ld_seq_trigger_fn fn)
{
  seq_trigger = fn ? fn : ld_kit_trigger;
}

int ld_seq_playing(void)
{
  return __atomic_load_n(&cmd_pat, __ATOMIC_ACQUIRE) >= 0;
}

int ld_seq_position(void)
{
  return __atomic_load_n(&seq_playhead, __ATOMIC_ACQUIRE) & (LD_SEQ_STEPS - 1);
}

/* Fire every set lane on the current step. Called only from ld_seq_render(). */
static void seq_fire(void)
{
  int lane;
  for (lane = 0; lane < LD_SEQ_LANES; lane++) {
    int vel;
    if (!(enabled_lanes & (1u << lane))) continue;
    vel = __atomic_load_n(&seq_data[a_pat][lane][a_step], __ATOMIC_ACQUIRE);
    if (vel < 1 || vel > 127) continue;
    /* Our lanes are kit slots; LD_KIT_NOTE maps a slot back to its GM note. */
    if (seq_trigger) seq_trigger((int)LD_KIT_NOTE[lane], vel, ((lane % 5) - 2) * 0.20f);
    else ld_kit_trigger((int)LD_KIT_NOTE[lane], vel, ((lane % 5) - 2) * 0.20f);
  }
}

void ld_seq_set_enabled_mask(unsigned int mask)
{
  enabled_lanes = mask;
}

/* Sixteenth-note steps per frame. bpm/15 is 16ths per second; swing delays
 * odd 16ths by lengthening the even step and shortening the odd one (pair
 * length stays constant). a_swing is half the caller's 0..1 value. */
static float seq_rate(void)
{
  float sr = (float)__atomic_load_n(&seq_sr100, __ATOMIC_ACQUIRE) * 0.01f;
  float factor = (a_step & 1) ? (1.0f - a_swing) : (1.0f + a_swing);
  return (a_bpm / (15.0f * sr)) * factor;
}

void ld_seq_render(int frames)
{
  int fr, g, tries;
  if (frames <= 0) return;                /* no host work here, ever */

  g = __atomic_load_n(&cmd_gen, __ATOMIC_ACQUIRE);
  if (g != seen_gen) {
    int pat = -1, b100 = 0, s1000 = 0;
    /* Bounded retries: a control-flow start may be writing the fields while
     * we read them. Only a stable generation is applied; never spin in audio. */
    for (tries = 0; tries < 4; tries++) {
      int g1;
      g = __atomic_load_n(&cmd_gen, __ATOMIC_ACQUIRE);
      pat = __atomic_load_n(&cmd_pat, __ATOMIC_ACQUIRE);
      b100 = __atomic_load_n(&cmd_bpm100, __ATOMIC_ACQUIRE);
      s1000 = __atomic_load_n(&cmd_swing1000, __ATOMIC_ACQUIRE);
      g1 = __atomic_load_n(&cmd_gen, __ATOMIC_ACQUIRE);
      if (g1 == g) break;
    }
    seen_gen = g;
    a_step = 0; a_phase = 0.0f;
    __atomic_store_n(&seq_playhead, 0, __ATOMIC_RELEASE);
    if (pat < 0 || pat >= LD_SEQ_PATTERNS) {
      a_running = 0; a_fire_now = 0;
      return;
    }
    a_running = 1; a_pat = pat; a_fire_now = 1;
    a_bpm = clampi(b100, 20 * SEQ_BPM_SCALE, 400 * SEQ_BPM_SCALE) /
            (float)SEQ_BPM_SCALE;
    a_swing = clampi(s1000, 0, SEQ_SWING_SCALE) / (float)SEQ_SWING_SCALE;
    a_swing *= 0.5f;
  }
  if (!a_running) return;

  /* Step 0 fires once at start. Later steps fire only when the fractional
   * phase crosses a boundary, so a block split cannot retrigger the same step. */
  if (a_fire_now) { seq_fire(); a_fire_now = 0; }
  for (fr = 0; fr < frames; fr++) {
    a_phase += seq_rate();
    while (a_phase >= 1.0f) {
      a_phase -= 1.0f;
      a_step++;
      if (a_step >= LD_SEQ_STEPS) a_step = 0;
      seq_fire();
    }
  }
  __atomic_store_n(&seq_playhead, a_step, __ATOMIC_RELEASE);
}

/* ---- storage: control flow only -------------------------------------------------------------- */

int ld_seq_store_save(void)
{
  int off = 0, i, b100;
  put_u32(seq_file_buf, SEQ_MAGIC); off += SEQ_WORD;
  put_u32(seq_file_buf + off, SEQ_VERSION); off += SEQ_WORD;
  for (i = 0; i < LD_SEQ_PATTERNS; i++) {
    memcpy(seq_file_buf + off, ld_seq_name[i], LD_SEQ_NAME_LEN);
    off += LD_SEQ_NAME_LEN;
    b100 = clampi((int)(seq_bpm[i] * (float)SEQ_BPM_SCALE + 0.5f),
                  0, 400 * SEQ_BPM_SCALE);
    put_u32(seq_file_buf + off, b100); off += SEQ_WORD;
    memcpy(seq_file_buf + off, seq_data[i], SEQ_PAT_BYTES);
    off += SEQ_PAT_BYTES;
  }
  if (off != SEQ_FILE_BYTES) return -1;
  return vibe_store_write(SEQ_FILE, seq_file_buf, off);
}

int ld_seq_store_load(void)
{
  int n = vibe_store_read(SEQ_FILE, seq_file_buf, (int)sizeof seq_file_buf);
  int off, i, l, s, b100;
  if (n != SEQ_FILE_BYTES) return -1;
  if (get_u32(seq_file_buf) != SEQ_MAGIC) return -1;
  if (get_u32(seq_file_buf + SEQ_WORD) != SEQ_VERSION) return -1;

  /* Validate the whole image before touching state, so a corrupt store
   * leaves the live patterns untouched. */
  off = SEQ_HEADER;
  for (i = 0; i < LD_SEQ_PATTERNS; i++) {
    b100 = get_u32(seq_file_buf + off + LD_SEQ_NAME_LEN);
    if (b100 < 0 || b100 > 400 * SEQ_BPM_SCALE) return -1;
    for (l = 0; l < SEQ_PAT_BYTES; l++)
      if (seq_file_buf[off + LD_SEQ_NAME_LEN + SEQ_WORD + l] > 127) return -1;
    off += LD_SEQ_NAME_LEN + SEQ_WORD + SEQ_PAT_BYTES;
  }

  off = SEQ_HEADER;
  for (i = 0; i < LD_SEQ_PATTERNS; i++) {
    const uint8_t *steps = seq_file_buf + off + LD_SEQ_NAME_LEN + SEQ_WORD;
    char nm[LD_SEQ_NAME_LEN];
    memcpy(nm, seq_file_buf + off, LD_SEQ_NAME_LEN);
    nm[LD_SEQ_NAME_LEN - 1] = 0;
    name_copy(ld_seq_name[i], nm, LD_SEQ_NAME_LEN);
    seq_bpm[i] = get_u32(seq_file_buf + off + LD_SEQ_NAME_LEN) /
                 (float)SEQ_BPM_SCALE;
    for (l = 0; l < LD_SEQ_LANES; l++)
      for (s = 0; s < LD_SEQ_STEPS; s++)
        __atomic_store_n(&seq_data[i][l][s], steps[l * LD_SEQ_STEPS + s],
                         __ATOMIC_RELEASE);
    off += LD_SEQ_NAME_LEN + SEQ_WORD + SEQ_PAT_BYTES;
  }
  return 0;
}

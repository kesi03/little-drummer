/* SPDX-License-Identifier: Apache-2.0 */
/*
 * LITTLE DRUMMER -- 2-op and 6-op FM drum engines.
 *
 * DX2 is original work by the author, self-derived from the author's own
 * FUNKY-TRAIN synth.c (Apache-2.0): a modulating operator with its own vd_env
 * feeds a carrier's phase, plus carrier self feedback.
 * DX6 is original work by the author, self-derived from the author's own
 * BAR-FLY fm.c (Apache-2.0): six operators in modulator-first order, envelopes
 * advanced with one-pole coefficients, one pass per sample, no recursion.
 * BAR-FLY credits joakimeriksson/fm1-emu (MIT) for the EMU E.PNO / algorithm 5
 * patch-data inspiration; no Dexed or Yamaha code was used.
 *
 * Both engines are percussive: short attacks, fast index/decay envelopes and
 * little or no sustain. Notes are only lightly tracked around a drum anchor
 * so a kit slot keeps its character when a pattern sends a nearby note.
 *
 * Audio flow only: no host calls, no heap, no libc beyond the SDK helpers.
 */
#include "ld_fm.h"

#define LD_DX6_OPS 6
#define LD_FLUSH   1.0e-8f
#define LD_PAN_GAIN 1.4142f

typedef struct {
  int on, engine, slot, note, age;
  float vel, gain, pan_l, pan_r;

  /* DX2 state */
  float dx2_ph[2], dx2_dt[2], dx2_prev, dx2_index, dx2_fb;
  vd_env em, ec;

  /* DX6 state */
  int nops;
  int dest[LD_DX6_OPS], wave[LD_DX6_OPS], st[LD_DX6_OPS];
  float phase[LD_DX6_OPS], prev[LD_DX6_OPS], env[LD_DX6_OPS], sus[LD_DX6_OPS];
  float inc[LD_DX6_OPS], coef_a[LD_DX6_OPS], coef_d[LD_DX6_OPS], coef_r[LD_DX6_OPS];
  float level[LD_DX6_OPS], fb[LD_DX6_OPS];
} ld_fm_voice;

static float s_sr = 48000.0f;
static ld_fm_voice voices[LD_FM_VOICES];
static unsigned int age_ctr;

/* ------------------------------------------------------------------ factory patches */

static const char *const DX2_NAMES[LD_DX2_COUNT] = {
  "DX KICK", "DX KICK 808", "DX SNARE", "DX SNARE 909",
  "DX HAT CLOSED", "DX HAT OPEN", "DX CLAP", "DX RIM",
  "DX TOM LOW", "DX TOM HI", "DX BELL", "DX COWBELL",
  "DX PERC", "DX SHAKER", "DX CRASH", "DX RIDE"
};

/* ratio, index, fb, m_ar,m_dr,m_sl,m_rr, c_ar,c_dr,c_sl,c_rr, level, octave */
static const ld_dx2_patch DX2[LD_DX2_COUNT] = {
  {2.0f,  3.5f, 0.12f, 0.001f,0.035f,0.0f,0.02f, 0.002f,0.28f,0.0f,0.05f, 0.95f, -1},
  {1.0f,  5.0f, 0.20f, 0.001f,0.060f,0.0f,0.03f, 0.002f,0.52f,0.0f,0.08f, 1.00f, -1},
  {3.0f,  4.0f, 0.15f, 0.001f,0.050f,0.0f,0.02f, 0.001f,0.16f,0.0f,0.04f, 0.90f,  1},
  {5.0f,  6.0f, 0.25f, 0.001f,0.030f,0.0f,0.02f, 0.001f,0.22f,0.0f,0.05f, 0.88f,  1},
  {7.0f,  8.0f, 0.30f, 0.0005f,0.012f,0.0f,0.01f, 0.0005f,0.045f,0.0f,0.02f, 0.65f, 4},
  {7.0f,  8.0f, 0.30f, 0.0005f,0.060f,0.0f,0.02f, 0.0005f,0.35f,0.0f,0.06f, 0.60f, 4},
  {2.5f,  5.0f, 0.40f, 0.001f,0.020f,0.0f,0.015f, 0.001f,0.09f,0.0f,0.03f, 0.85f, 1},
  {9.0f,  7.0f, 0.35f, 0.0005f,0.008f,0.0f,0.01f, 0.0005f,0.025f,0.0f,0.015f, 0.80f, 3},
  {1.5f,  3.0f, 0.10f, 0.001f,0.060f,0.0f,0.02f, 0.002f,0.30f,0.0f,0.06f, 0.90f, -1},
  {2.0f,  3.5f, 0.12f, 0.001f,0.040f,0.0f,0.02f, 0.002f,0.22f,0.0f,0.05f, 0.85f,  1},
  {3.5f,  6.0f, 0.20f, 0.001f,0.120f,0.0f,0.03f, 0.001f,0.60f,0.0f,0.09f, 0.70f,  3},
  {1.5f,  9.0f, 0.50f, 0.0005f,0.020f,0.0f,0.01f, 0.001f,0.12f,0.0f,0.03f, 0.70f,  4},
  {4.0f,  5.0f, 0.20f, 0.001f,0.030f,0.0f,0.02f, 0.001f,0.14f,0.0f,0.04f, 0.80f,  2},
  {11.0f, 4.0f, 0.10f, 0.0005f,0.006f,0.0f,0.01f, 0.0005f,0.022f,0.0f,0.015f, 0.55f, 5},
  {8.0f, 10.0f, 0.45f, 0.001f,0.250f,0.0f,0.06f, 0.002f,1.10f,0.0f,0.15f, 0.60f,  5},
  {6.0f,  7.0f, 0.30f, 0.001f,0.180f,0.0f,0.05f, 0.002f,0.80f,0.0f,0.12f, 0.55f,  5}
};

static const char *const DX6_NAMES[LD_DX6_COUNT] = {
  "DX6 KICK", "DX6 SUB KICK", "DX6 SNARE", "DX6 CLAP",
  "DX6 HAT", "DX6 OPEN HAT", "DX6 TOM", "DX6 RIM",
  "DX6 BELL", "DX6 COWBELL", "DX6 PERC", "DX6 SHAKER",
  "DX6 CRASH", "DX6 RIDE", "DX6 TIMBALE", "DX6 BLOCK"
};

/* DX7-style percussive recipes, inspired by the EMU E.PNO / algorithm 5 idea
 * credited by BAR-FLY to joakimeriksson/fm1-emu (MIT). No code was copied.
 * ratio x100, detune cents, level x100, ar/dr/rr ms, sl x100,
 * dest (-1 = output), fb x100, wave 0..3 */
#define O6(R,D,L,A,DC,S,RL,DEST,FB,W) { R,D,L,A,DC,S,RL,DEST,FB,W }
#define O0 O6(100,0,0,1,1,0,1,-1,0,0)
#define P6(N,A,B,C,D,E,F) { N, { A,B,C,D,E,F } }

static const ld_dx6_patch DX6[LD_DX6_COUNT] = {
  P6(2, O6(250,0,86,1,40,0,15,1,8,0),   O6(100,0,100,1,300,0,40,-1,0,0),  O0,O0,O0,O0),
  P6(2, O6(150,0,70,1,90,0,25,1,0,0),   O6(100,0,100,1,520,0,70,-1,0,0),  O0,O0,O0,O0),
  P6(4, O6(900,0,80,1,22,0,8,1,0,2),    O6(400,0,92,1,110,0,25,-1,0,0),
          O6(1800,5,40,1,14,0,8,3,0,0),  O6(600,-5,55,1,75,0,20,-1,0,0),  O0,O0),
  P6(4, O6(1200,0,70,1,16,0,8,1,0,2),   O6(500,0,90,1,90,0,25,-1,0,0),
          O6(2400,8,35,1,12,0,8,3,0,2),  O6(700,-8,50,1,60,0,20,-1,0,0),  O0,O0),
  P6(4, O6(9500,0,70,1,12,0,8,1,0,0),   O6(12800,0,85,1,40,0,12,-1,0,0),
          O6(15200,7,40,1,9,0,6,3,0,0),  O6(11000,-7,50,1,30,0,10,-1,0,0), O0,O0),
  P6(4, O6(9500,0,70,1,60,0,15,1,0,0),  O6(12800,0,85,1,320,0,60,-1,0,0),
          O6(15200,7,40,1,50,0,12,3,0,0),O6(11000,-7,50,1,260,0,50,-1,0,0),O0,O0),
  P6(2, O6(300,0,80,1,55,0,20,1,10,0),  O6(200,0,95,1,260,0,40,-1,0,0),  O0,O0,O0,O0),
  P6(2, O6(14000,0,90,1,8,0,5,1,0,2),   O6(7000,0,80,1,18,0,8,-1,0,0),   O0,O0,O0,O0),
  P6(4, O6(1400,0,80,1,120,0,30,1,12,0),O6(1000,0,85,1,500,0,80,-1,0,0),
          O6(3700,9,45,1,90,0,25,3,0,0), O6(2600,-9,55,1,350,0,60,-1,0,0),O0,O0),
  P6(4, O6(1700,0,95,1,20,0,8,1,20,0),  O6(1100,0,85,1,110,0,25,-1,0,0),
          O6(2500,6,60,1,16,0,8,3,0,0),  O6(1500,-6,70,1,85,0,20,-1,0,0), O0,O0),
  P6(4, O6(500,0,80,1,25,0,10,1,0,0),   O6(300,0,90,1,130,0,30,-1,0,0),
          O6(900,5,40,1,18,0,8,3,0,0),   O6(600,-5,55,1,90,0,20,-1,0,0),  O0,O0),
  P6(2, O6(12000,0,85,1,6,0,4,1,0,2),   O6(9000,0,70,1,16,0,8,-1,0,0),   O0,O0,O0,O0),
  P6(6, O6(8200,0,75,1,180,0,60,1,0,0), O6(11000,0,80,1,900,0,150,-1,0,0),
          O6(13700,7,55,1,140,0,50,3,0,0),O6(9600,-7,65,1,750,0,130,-1,0,0),
          O6(17300,11,30,1,110,0,45,5,0,0),O6(12500,-11,45,1,600,0,110,-1,0,0)),
  P6(4, O6(6200,0,70,1,150,0,50,1,0,0), O6(8800,0,78,1,650,0,110,-1,0,0),
          O6(10500,9,45,1,120,0,45,3,0,0),O6(7200,-9,55,1,500,0,90,-1,0,0),O0,O0),
  P6(4, O6(1400,0,85,1,12,0,6,1,0,0),   O6(700,0,90,1,90,0,22,-1,0,0),
          O6(2600,8,50,1,10,0,6,3,0,0),  O6(1200,-8,60,1,70,0,20,-1,0,0), O0,O0),
  P6(2, O6(2000,0,90,1,10,0,5,1,0,0),   O6(1000,0,85,1,55,0,15,-1,0,0),  O0,O0,O0,O0)
};

#undef P6
#undef O0
#undef O6

/* ------------------------------------------------------------------ small helpers */

static int ld_clampi(int x, int a, int b) { return x < a ? a : (x > b ? b : x); }

/* A drum note keeps its kit identity: only 35% of the note offset is used. */
static float ld_pitch(int note)
{
  return 36.0f + 0.35f * ((float)ld_clampi(note, 0, 127) - 36.0f);
}

/* Bar-fly's coefficient: e += (target - e) * coef, t in samples. */
static float ld_coef_ms(int ms)
{
  float t;
  ms = ld_clampi(ms, 1, 20000);
  t = (float)ms * 0.001f * s_sr;
  if (t < 1.0f) t = 1.0f;
  return 1.0f - vd_exp2(-1.442695f / t);
}

static float ld_wrap(float ph)
{
  ph -= (float)(int)ph;
  if (ph < 0.0f) ph += 1.0f;
  return ph;
}

/* OPL3-style waveform ROM: sine, half sine, abs sine, quarter pulse. */
static float ld_osc(float ph, int wave)
{
  float s;
  if (wave <= 0) return vd_sin(ph);
  if (wave == 3) return ph < 0.25f ? vd_sin(ph * 4.0f) : 0.0f;
  s = vd_sin(ph);
  if (wave == 1) return ph < 0.5f ? s : 0.0f;
  return s < 0.0f ? -s : s;
}

static float ld_finish(float x)
{
  if (x != x) return 0.0f;              /* never let a NaN reach the host */
  x = vd_tanh(x * 0.8f);
  return vd_clamp(x, -1.0f, 1.0f);
}

/* Free slot first, then a voice already in its release tail, then the oldest. */
static ld_fm_voice *ld_alloc(int slot)
{
  int i, best = -1, tail = -1;
  unsigned int best_age = 0xFFFFFFFFu, tail_age = 0xFFFFFFFFu;

  (void)slot;
  for (i = 0; i < LD_FM_VOICES; i++) {
    ld_fm_voice *v = &voices[i];
    int releasing;
    if (!v->on) return v;
    releasing = (v->engine == 0) ? (v->ec.stage == 3) : (v->st[0] == 4);
    if (releasing) {
      if (v->age < tail_age) { tail_age = v->age; tail = i; }
    } else if (v->age < best_age) { best_age = v->age; best = i; }
  }
  if (tail >= 0) return &voices[tail];
  if (best >= 0) return &voices[best];
  return &voices[0];
}

/* ------------------------------------------------------------------ voice setup */

static void ld_set_dx2(ld_fm_voice *v, const ld_dx2_patch *p, int note, int vel)
{
  float hz, ratio, va, vm;
  float v01 = (float)vel * (1.0f / 127.0f);

  ratio = vd_clamp(p->ratio, 0.25f, 24.0f);
  hz = vd_mtof(ld_pitch(note) + (float)ld_clampi(p->octave, -24, 24) * 12.0f);
  if (hz < 8.0f) hz = 8.0f;

  v->dx2_dt[0] = vd_clamp(hz / s_sr, 0.0f, 0.45f);
  v->dx2_dt[1] = vd_clamp(hz * ratio / s_sr, 0.0f, 0.45f);
  v->dx2_ph[0] = 0.0f;
  v->dx2_ph[1] = 0.0f;
  v->dx2_prev = 0.0f;
  v->dx2_fb = vd_clamp(p->fb, -0.7f, 0.7f);

  va = 0.25f + 0.75f * v01;
  vm = 0.35f + 0.65f * v01;
  v->vel = va * vd_clamp(p->level, 0.0f, 1.5f);
  v->dx2_index = vd_clamp(p->index, 0.0f, 16.0f) * vm;
  v->gain = 0.85f;

  vd_env_set(&v->em, vd_clamp(p->m_ar, 0.0002f, 2.0f),
             vd_clamp(p->m_dr, 0.002f, 4.0f), vd_clamp(p->m_sl, 0.0f, 1.0f),
             vd_clamp(p->m_rr, 0.002f, 2.0f), s_sr);
  vd_env_set(&v->ec, vd_clamp(p->c_ar, 0.0002f, 2.0f),
             vd_clamp(p->c_dr, 0.002f, 4.0f), vd_clamp(p->c_sl, 0.0f, 1.0f),
             vd_clamp(p->c_rr, 0.002f, 2.0f), s_sr);
  vd_env_gate(&v->em, 1);
  vd_env_gate(&v->ec, 1);
  v->nops = 0;
}

static void ld_set_dx6(ld_fm_voice *v, const ld_dx6_patch *p, int note, int vel)
{
  int i, dest, n;
  float hz, va, vm, v01 = (float)vel * (1.0f / 127.0f);

  n = ld_clampi(p->nops, 1, LD_DX6_OPS);
  hz = vd_mtof(ld_pitch(note));
  va = 0.25f + 0.75f * v01;
  vm = 0.35f + 0.65f * v01;
  v->nops = n;
  v->gain = 0.55f;

  for (i = 0; i < LD_DX6_OPS; i++) {
    float ratio, level;
    v->level[i] = 0.0f;
    v->inc[i] = 0.0f;
    v->env[i] = 0.0f;
    v->phase[i] = 0.0f;
    v->prev[i] = 0.0f;
    v->fb[i] = 0.0f;
    v->dest[i] = -1;
    v->st[i] = 0;
    if (i >= n) continue;

    ratio = (float)ld_clampi(p->op[i].ratio, 1, 25600) * 0.01f;
    level = (float)ld_clampi(p->op[i].level, 0, 100) * 0.01f;
    dest = p->op[i].dest;
    if (dest < -1 || dest >= i) dest = -1;   /* keep modulator-first order */
    if (level <= 0.0f) continue;

    v->dest[i] = dest;
    v->level[i] = level * (dest < 0 ? va : vm);
    v->wave[i] = ld_clampi(p->op[i].wave, 0, 3);
    v->inc[i] = vd_clamp(hz / s_sr * ratio *
                 vd_exp2((float)ld_clampi(p->op[i].detune, -2400, 2400) *
                         0.00028818585f), 0.0f, 0.45f);
    v->fb[i] = (float)ld_clampi(p->op[i].fb, 0, 100) * 0.01f;
    if (v->fb[i] > 0.7f) v->fb[i] = 0.7f;
    v->sus[i] = (float)ld_clampi(p->op[i].sl, 0, 100) * 0.01f;
    if (dest >= 0) v->sus[i] *= 0.35f;       /* index dies before the body */
    v->coef_a[i] = ld_coef_ms(p->op[i].ar);
    v->coef_d[i] = ld_coef_ms(p->op[i].dr);
    v->coef_r[i] = ld_coef_ms(p->op[i].rr);
    v->st[i] = 1;
  }
}

/* ------------------------------------------------------------------ per-sample engines */

static float ld_tick_dx2(ld_fm_voice *v)
{
  float menv, cenv, mod, ph, s;

  cenv = vd_env_next(&v->ec);
  if (v->ec.stage == 0) { v->on = 0; return 0.0f; }
  menv = vd_env_next(&v->em);

  mod = vd_sin(v->dx2_ph[1]) * v->dx2_index * menv;
  ph = v->dx2_ph[0] + v->dx2_fb * v->dx2_prev + mod;
  s = vd_sin(ph);
  if (vd_absf(s) < LD_FLUSH) s = 0.0f;       /* flush denormals in the loop */
  v->dx2_prev = s;

  v->dx2_ph[0] = ld_wrap(v->dx2_ph[0] + v->dx2_dt[0]);
  v->dx2_ph[1] = ld_wrap(v->dx2_ph[1] + v->dx2_dt[1]);
  return s * cenv * v->vel;
}

static void ld_tick_dx6(ld_fm_voice *v, float *out_l, float *out_r)
{
  float mod[LD_DX6_OPS];
  float ol = 0.0f, or = 0.0f;
  int i, live = 0;

  for (i = 0; i < LD_DX6_OPS; i++) mod[i] = 0.0f;

  for (i = 0; i < v->nops; i++) {
    float e, fbv, ph, out;
    if (v->level[i] <= 0.0f) continue;

    e = v->env[i];
    if (v->st[i] == 1) {
      e += (1.0f - e) * v->coef_a[i];
      if (e > 0.998f) { e = 1.0f; v->st[i] = 2; }
    } else if (v->st[i] == 2) {
      float target = v->sus[i];
      e += (target - e) * v->coef_d[i];
      if (vd_absf(e - target) < 0.008f) { e = target; v->st[i] = 3; }
    } else if (v->st[i] == 4) {
      e += (0.0f - e) * v->coef_r[i];
      if (e < 0.0015f) { e = 0.0f; v->st[i] = 0; }
    }
    v->env[i] = e;
    if (e <= 0.0f) continue;
    live = 1;

    fbv = v->prev[i] * v->fb[i];
    if (vd_absf(fbv) < LD_FLUSH) fbv = 0.0f;
    ph = ld_wrap(v->phase[i] + v->inc[i] + mod[i] + fbv);
    v->phase[i] = ph;

    out = ld_osc(ph, v->wave[i]) * e * v->level[i];
    if (vd_absf(out) < LD_FLUSH) out = 0.0f;
    v->prev[i] = out;

    if (v->dest[i] >= 0) mod[v->dest[i]] += out;
    else {
      ol += out * LD_PAN_GAIN * v->pan_l;
      or += out * LD_PAN_GAIN * v->pan_r;
    }
  }
  if (!live) v->on = 0;
  *out_l = ol;
  *out_r = or;
}

/* ------------------------------------------------------------------ public API */

void ld_fm_init(float sr)
{
  int i;
  s_sr = sr > 1000.0f ? sr : 48000.0f;
  age_ctr = 0;
  for (i = 0; i < LD_FM_VOICES; i++) {
    voices[i].on = 0;
    voices[i].age = (unsigned int)i;
  }
}

void ld_fm_reset(void)
{
  int i;
  for (i = 0; i < LD_FM_VOICES; i++) voices[i].on = 0;
}

void ld_fm_trigger(int slot, int note, int vel, int engine, const void *patch)
{
  ld_fm_voice *v;
  int n, vv, pan;
  float p;

  slot = ld_clampi(slot, 0, 15);
  n = ld_clampi(note, 0, 127);
  vv = ld_clampi(vel, 0, 127);

  if (engine == 0) {
    if (!patch) patch = &DX2[0];
  } else if (engine == 1) {
    if (!patch) patch = &DX6[0];
  } else return;

  v = ld_alloc(slot);
  if (engine == 0) ld_set_dx2(v, (const ld_dx2_patch *)patch, n, vv);
  else ld_set_dx6(v, (const ld_dx6_patch *)patch, n, vv);

  v->on = 1;
  v->engine = engine;
  v->slot = slot;
  v->note = n;
  v->age = ++age_ctr;

  /* A small, deterministic spread: kit slots stay mostly centred. */
  pan = ((slot & 1) ? 18 : -18) + ((n % 12) - 5) * 2;
  p = (float)pan * 0.01f;
  p = vd_clamp(p, -0.8f, 0.8f);
  v->pan_l = vd_sqrt(0.5f * (1.0f - p));
  v->pan_r = vd_sqrt(0.5f * (1.0f + p));
}

void ld_fm_release(int slot)
{
  int i, k;
  slot = ld_clampi(slot, 0, 15);
  for (i = 0; i < LD_FM_VOICES; i++) {
    ld_fm_voice *v = &voices[i];
    if (!v->on || v->slot != slot) continue;
    if (v->engine == 0) {
      vd_env_gate(&v->em, 0);
      vd_env_gate(&v->ec, 0);
    } else {
      for (k = 0; k < v->nops; k++)
        if (v->level[k] > 0.0f && v->st[k] != 0) v->st[k] = 4;
    }
  }
}

void ld_fm_render(float *l, float *r, int n)
{
  int i, k;
  if (!l || !r) return;
  if (n < 0) n = 0;
  else if (n > 256) n = 256;

  for (i = 0; i < n; i++) {
    float out_l = 0.0f, out_r = 0.0f;
    for (k = 0; k < LD_FM_VOICES; k++) {
      ld_fm_voice *v = &voices[k];
      float s;
      if (!v->on) continue;
      if (v->engine == 0) {
        s = ld_tick_dx2(v) * v->gain;
        out_l += s * v->pan_l;
        out_r += s * v->pan_r;
      } else {
        float a = 0.0f, b = 0.0f;
        ld_tick_dx6(v, &a, &b);
        out_l += a * v->gain;
        out_r += b * v->gain;
      }
    }
    l[i] = ld_finish(out_l);
    r[i] = ld_finish(out_r);
  }
}

int ld_fm_dx2_count(void) { return LD_DX2_COUNT; }
int ld_fm_dx6_count(void) { return LD_DX6_COUNT; }

const char *ld_fm_dx2_name(int i) { return DX2_NAMES[ld_clampi(i, 0, LD_DX2_COUNT - 1)]; }
const char *ld_fm_dx6_name(int i) { return DX6_NAMES[ld_clampi(i, 0, LD_DX6_COUNT - 1)]; }

const ld_dx2_patch *ld_fm_dx2_factory(int i) { return &DX2[ld_clampi(i, 0, LD_DX2_COUNT - 1)]; }
const ld_dx6_patch *ld_fm_dx6_factory(int i) { return &DX6[ld_clampi(i, 0, LD_DX6_COUNT - 1)]; }

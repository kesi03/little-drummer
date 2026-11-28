/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
/*
 * Effects borrowed from BAR-FLY / BAR-ROCK / FUNKY-TRAIN:
 * tape saturation -> bus comp -> tone -> phase -> chorus -> ping-pong delay
 * -> room reverb -> stereo width -> soft limiter.
 * All buffers are static; coefficients are set once per block.
 */
#include "fx.h"
#include "vibe_dsp.h"

#define FX_CHORUS 4096
#define FX_DELAY  96000
#define FX_COMB   12000
#define FX_AP     1600

static float sr, ratio;
static float chL[FX_CHORUS], chR[FX_CHORUS];
static float dl[FX_DELAY], dr[FX_DELAY];
static float cbL[4][FX_COMB], cbR[4][FX_COMB];
static float apL[2][FX_AP], apR[2][FX_AP];
static int chp, dp, cbp[4], app[2];
static float env, gain_s, drive_s, low_s, high_s, space_s, delay_s, width_s, master_s, ph;
static const int COMB[4] = { 673, 761, 937, 1151 };

void ld_fx_init(float sample_rate)
{
  sr = sample_rate > 1000.0f ? sample_rate : 48000.0f;
  ratio = sr / 48000.0f;
  memset(chL, 0, sizeof chL); memset(chR, 0, sizeof chR);
  memset(dl, 0, sizeof dl); memset(dr, 0, sizeof dr);
  memset(cbL, 0, sizeof cbL); memset(cbR, 0, sizeof cbR);
  memset(apL, 0, sizeof apL); memset(apR, 0, sizeof apR);
  chp = dp = 0; cbp[0] = cbp[1] = cbp[2] = cbp[3] = 0; app[0] = app[1] = 0;
  env = gain_s = 0.0f; drive_s = low_s = high_s = space_s = delay_s = width_s = 0.0f;
  master_s = 0.9f; ph = 0.0f;
}

static float approach(float x, float target, float k)
{
  x += (target - x) * k;
  return vd_absf(x) < 1e-7f ? 0.0f : x;
}

void ld_fx_process(float *l, float *r, int n, const ld_fx_ctrl *c)
{
  float k = vd_coef(0.02f, sr);
  float aLow = vd_coef(0.06f + 0.10f * vd_clamp(c->low, 0.0f, 1.0f), sr);
  float att = vd_coef(0.008f, sr), rel = vd_coef(0.16f, sr);
  int dl_len = (int)(0.34f * sr);
  int ch_len = (int)(0.0125f * sr * ratio);
  int pb[4], ab[2], i, j;
  float fb = 0.24f + 0.48f * vd_clamp(c->delay, 0.0f, 1.0f);
  float wet = 0.55f * vd_clamp(c->space, 0.0f, 1.0f);
  float carr = 0.55f + 0.35f * vd_clamp(c->space, 0.0f, 1.0f);
  if (dl_len > FX_DELAY - 4) dl_len = FX_DELAY - 4;
  if (ch_len > FX_CHORUS - 8) ch_len = FX_CHORUS - 8;
  drive_s = approach(drive_s, c->drive, k);
  low_s = approach(low_s, c->low, k);
  high_s = approach(high_s, c->high, k);
  space_s = approach(space_s, c->space, k);
  delay_s = approach(delay_s, c->delay, k);
  width_s = approach(width_s, c->width, k);
  master_s = approach(master_s, c->master, k);
  wet = 0.55f * space_s;
  fb = 0.24f + 0.48f * delay_s;
  for (i = 0; i < 4; i++) pb[i] = (int)(COMB[i] * ratio * (0.85f + 0.30f * space_s));
  for (i = 0; i < 2; i++) ab[i] = (int)((i ? 441 : 556) * ratio);

  for (i = 0; i < n; i++) {
    float x = l[i], y = r[i], mon, peak, comp, lp, hp, g, s, wetl = 0, wetr = 0;
    float a, b, f;
    /* saturation, asymmetric like a valve stage */
    mon = 0.5f * (x + y);
    x = vd_tanh(x * (1.0f + 4.0f * drive_s) + 0.10f * drive_s * mon * mon);
    y = vd_tanh(y * (1.0f + 4.0f * drive_s) + 0.10f * drive_s * mon * mon);
    /* linked bus compressor */
    peak = vd_maxf(vd_absf(x), vd_absf(y));
    env += (peak - env) * (peak > env ? att : rel);
    comp = 1.0f / (1.0f + 2.4f * vd_clamp(c->comp, 0.0f, 1.0f) * vd_maxf(0.0f, env - 0.22f));
    gain_s = approach(gain_s, comp, k);
    x *= gain_s; y *= gain_s;
    /* tone: low shelf + high shelf from a simple split */
    {
      static float sl, sh;
      sl += (x - sl) * aLow; sh += (y - sh) * aLow;
      lp = sl; s = sh;
      hp = x - lp; b = y - s;
      x = lp * (1.0f + 1.1f * low_s) + hp * (0.75f + 0.50f * high_s);
      y = s * (1.0f + 1.1f * low_s) + b * (0.75f + 0.50f * high_s);
    }
    /* four-stage phaser (the BAR-ROCK colour rack) */
    ph += 0.0018f * ratio; if (ph >= 1.0f) ph -= 1.0f;
    g = 0.22f + 0.42f * (0.5f + 0.5f * vd_sin(ph));
    {
      static float p0, p1, p2, p3, q0, q1, q2, q3;
      float in = x, out = g * in + p0; p0 = in - g * out;
      in = out; out = g * in + p1; p1 = in - g * out;
      in = out; out = g * in + p2; p2 = in - g * out;
      in = out; out = g * in + p3; p3 = in - g * out;
      x = out;
      in = y; out = g * in + q0; q0 = in - g * out;
      in = out; out = g * in + q1; q1 = in - g * out;
      in = out; out = g * in + q2; q2 = in - g * out;
      in = out; out = g * in + q3; q3 = in - g * out;
      y = out;
    }
    /* stereo chorus */
    {
      int p = chp, t1, t2;
      float l1 = vd_sin(ph * 1.7f) * (8.0f + 24.0f * space_s) * ratio;
      float l2 = vd_sin(ph * 1.7f + 0.5f) * (8.0f + 24.0f * space_s) * ratio;
      t1 = p - (int)(ch_len + l1); if (t1 < 0) t1 += FX_CHORUS;
      t2 = p - (int)(ch_len + l2); if (t2 < 0) t2 += FX_CHORUS;
      a = chL[t1]; b = chR[t2];
      chL[p] = x; chR[p] = y;
      x = x * 0.78f + a * 0.22f;
      y = y * 0.78f + b * 0.22f;
      chp = (p + 1) % FX_CHORUS;
    }
    /* ping-pong echo */
    {
      int p = dp, t = p - dl_len; if (t < 0) t += FX_DELAY;
      a = dl[t]; b = dr[t];
      dl[p] = x + b * fb; dr[p] = y + a * fb;
      x = x + a * (0.18f + 0.38f * delay_s);
      y = y + b * (0.18f + 0.38f * delay_s);
      dp = (p + 1) % FX_DELAY;
    }
    /* room reverb: four damped combs + two allpasses per side */
    for (j = 0; j < 4; j++) {
      int p = cbp[j], t = p - pb[j]; if (t < 0) t += FX_COMB;
      a = cbL[j][t]; b = cbR[j][t];
      a += (cbL[j][(t - 1 + FX_COMB) % FX_COMB] - a) * (0.26f + 0.22f * space_s);
      b += (cbR[j][(t - 1 + FX_COMB) % FX_COMB] - b) * (0.26f + 0.22f * space_s);
      cbL[j][p] = x + a * carr; cbR[j][p] = y + b * carr;
      wetl += a; wetr += b;
      cbp[j] = (p + 1) % FX_COMB;
    }
    for (j = 0; j < 2; j++) {
      int p = app[j], t = p - ab[j]; if (t < 0) t += FX_AP;
      a = apL[j][t]; b = apR[j][t];
      /* A true allpass: out = delayed - g * in, state = in + g * out.
         The old state = delayed - g * out integrated DC and ran away. */
      a -= 0.5f * wetl; b -= 0.5f * wetr;
      apL[j][p] = wetl + 0.5f * a; apR[j][p] = wetr + 0.5f * b;
      wetl = a; wetr = b;
      app[j] = (p + 1) % FX_AP;
    }
    x = x * (1.0f - 0.22f * space_s) + wetl * wet * 0.22f;
    y = y * (1.0f - 0.22f * space_s) + wetr * wet * 0.22f;
    /* mid / side stereo width */
    a = 0.5f * (x + y); b = 0.5f * (x - y) * (0.75f + 0.90f * width_s);
    x = a + b; y = a - b;
    f = master_s * (0.55f + 0.75f * vd_clamp(c->master, 0.0f, 1.2f));
    l[i] = vd_tanh(x * f * 0.95f) * 0.96f;
    r[i] = vd_tanh(y * f * 0.95f) * 0.96f;
  }
}

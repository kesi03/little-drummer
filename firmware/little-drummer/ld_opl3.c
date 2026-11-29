/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
/*
 * LITTLE DRUMMER: OPL3 drum engine, audio flow only.
 *
 * One Nuked OPL3 (YMF262) chip renders all 16 kit slots. Each slot owns one
 * 2-op FM channel; CLAP and COWBELL can take a second layered channel. The
 * register programmer below is the BAR-FLY fm.c mapping, kept field for field:
 * 0x20 (avekm/mult), 0x40 (tl + ksl), 0x60 (ar/dr), 0x80 (sl/rr), 0xe0 (wave),
 * 0xa0 (f-num low), 0xc0 (fb/con/pan) and 0xb0 (key on + f-num high + block).
 *
 * The chip is left in 18-channel melodic mode: native rhythm channels 6-8 are
 * never reserved, so no melodic voice is taken away by the drum engine.
 */
#include "ld_opl3.h"
#include "opl3.h"
#include "vibe_dsp.h"

#define LD_OPL_CHANS      18
#define LD_OPL_TAIL_SEC   2
#define LD_OPL_GAIN       4.0f   /* chip samples are quiet; keep a drum-level output */

typedef struct {
  int8_t owner;        /* -1 = free, otherwise kit slot 0..15 */
  int8_t pass;         /* 0 = first voice, 1 = layered voice */
  int active;          /* key-on bit currently set */
  int fnum, block;     /* needed to key off without retriggering */
  uint32_t age;
} ld_opl_voice;

static opl3_chip g_chip;
static float g_sr = 48000.0f;
static ld_opl_voice g_ch[LD_OPL_CHANS];
static int8_t g_slot_ch[LD_OPL3_SLOTS][2];
static uint32_t g_age;
static int g_idle;
static int g_idle_limit;

/* First operator slot of each chip channel, from the YMF262 register map. */
static const uint8_t LD_CH_SLOT[LD_OPL_CHANS] = {
  0, 1, 2, 6, 7, 8, 12, 13, 14, 18, 19, 20, 24, 25, 26, 30, 31, 32
};

static int clampi(int v, int lo, int hi)
{
  return v < lo ? lo : (v > hi ? hi : v);
}

/* Chip slot number (0..35) to the register address used by Nuked. */
static uint16_t slot_reg(int slot, int base)
{
  int local = slot % 18, off;
  if (local < 6) off = local;
  else if (local < 12) off = local + 2;
  else off = local + 4;
  return (uint16_t)(base + off + (slot >= 18 ? 0x100 : 0));
}

/* Channels 9..17 live in the second register bank. */
static uint16_t chan_reg(int ch, int base)
{
  return (uint16_t)(ch < 9 ? base + ch : 0x100 + base + (ch - 9));
}

/* Convert a MIDI note to the chip's f-num/block pair. The OPL3 runs at 49716
 * Hz internally; Nuked resamples to the host rate. */
static void note_freq(int note, int *fnum, int *block)
{
  float hz = vd_mtof((float)clampi(note, 0, 127));
  int b = 4, fn = 0, i;
  for (i = 0; i < 12; i++) {
    float denom = 49716.0f * (float)(1 << (b - 1));
    fn = (int)(hz * 524288.0f / denom + 0.5f);
    if (fn > 1023 && b < 7) { b++; continue; }
    if (fn < 64 && b > 1) { b--; continue; }
    break;
  }
  *fnum = clampi(fn, 0, 1023);
  *block = b;
}

/* Key off one channel and hand it back to the allocator. */
static void key_off_channel(int ch)
{
  int slot, b0, i;
  if (ch < 0 || ch >= LD_OPL_CHANS) return;

  b0 = ((g_ch[ch].fnum >> 8) & 3) | ((g_ch[ch].block & 7) << 2);
  OPL3_WriteReg(&g_chip, chan_reg(ch, 0xb0), (uint8_t)b0);
  /* Nuked only rearms the envelope on a key-on if the generator has seen the
   * key-off first. Two discard frames put the operators into release state,
   * so an immediate retrigger on this channel attacks properly. */
  {
    int16_t sink[2];
    OPL3_GenerateResampled(&g_chip, sink);
    OPL3_GenerateResampled(&g_chip, sink);
  }

  slot = g_ch[ch].owner;
  if (slot >= 0 && slot < LD_OPL3_SLOTS) {
    for (i = 0; i < 2; i++)
      if (g_slot_ch[slot][i] == (int8_t)ch) g_slot_ch[slot][i] = -1;
  }
  g_ch[ch].owner = -1;
  g_ch[ch].pass = 0;
  g_ch[ch].active = 0;
  g_ch[ch].fnum = 0;
  g_ch[ch].block = 4;
  g_ch[ch].age = 0;
}

static int release_slot(int slot)
{
  int pass, n = 0;
  if (slot < 0 || slot >= LD_OPL3_SLOTS) return 0;
  for (pass = 0; pass < 2; pass++) {
    int ch = g_slot_ch[slot][pass];
    if (ch >= 0) { key_off_channel(ch); n++; }
  }
  return n;
}

/* Take a free channel, or steal the oldest voice (both halves of a layered
 * voice go together so no slot is left with a dangling second channel). */
static int alloc_channel(int slot, int pass)
{
  int i, best = -1, victim;
  for (i = 0; i < LD_OPL_CHANS; i++)
    if (g_ch[i].owner < 0) break;
  if (i == LD_OPL_CHANS) {
    for (i = 0; i < LD_OPL_CHANS; i++) {
      if (!g_ch[i].active) continue;
      if (best < 0 || g_ch[i].age < g_ch[best].age) best = i;
    }
    if (best < 0) {
      for (i = 0; i < LD_OPL_CHANS; i++)
        if (g_ch[i].owner >= 0 && (best < 0 || g_ch[i].age < g_ch[best].age)) best = i;
    }
    if (best < 0) return -1;
    victim = g_ch[best].owner;
    if (victim >= 0) release_slot(victim);
    else key_off_channel(best);
    for (i = 0; i < LD_OPL_CHANS; i++)
      if (g_ch[i].owner < 0) break;
    if (i == LD_OPL_CHANS) return -1;
  }
  g_ch[i].owner = (int8_t)slot;
  g_ch[i].pass = (int8_t)pass;
  g_ch[i].active = 1;
  g_ch[i].age = ++g_age;
  g_slot_ch[slot][pass] = (int8_t)i;
  return i;
}

/* Program one 2-op voice and key it on. */
static void program_voice(int ch, int note, int vel, const ld_opl_patch *p, int pass)
{
  const ld_opl_op *mod = &p->op[pass][0];
  const ld_opl_op *car = &p->op[pass][1];
  int ms = LD_CH_SLOT[ch], cs = ms + 3;
  int vtl = clampi((127 - clampi(vel, 0, 127)) * 24 / 127, 0, 24);
  int data, note2, fn, blk;
  float fine;

  OPL3_WriteReg(&g_chip, chan_reg(ch, 0xb0), 0);  /* silent while rewriting */

  OPL3_WriteReg(&g_chip, slot_reg(ms, 0x20),
                (uint8_t)(mod->avekm ? mod->avekm : (0x10 | (mod->mult & 0x0f))));
  OPL3_WriteReg(&g_chip, slot_reg(cs, 0x20),
                (uint8_t)(car->avekm ? car->avekm : (0x10 | (car->mult & 0x0f))));

  data = clampi((int)mod->tl + vtl, 0, 63) | ((int)(mod->ksl & 3) << 6);
  OPL3_WriteReg(&g_chip, slot_reg(ms, 0x40), (uint8_t)data);
  data = clampi((int)car->tl + vtl, 0, 63) | ((int)(car->ksl & 3) << 6);
  OPL3_WriteReg(&g_chip, slot_reg(cs, 0x40), (uint8_t)data);

  OPL3_WriteReg(&g_chip, slot_reg(ms, 0x60), (uint8_t)((mod->ar << 4) | mod->dr));
  OPL3_WriteReg(&g_chip, slot_reg(cs, 0x60), (uint8_t)((car->ar << 4) | car->dr));
  OPL3_WriteReg(&g_chip, slot_reg(ms, 0x80), (uint8_t)((mod->sl << 4) | mod->rr));
  OPL3_WriteReg(&g_chip, slot_reg(cs, 0x80), (uint8_t)((car->sl << 4) | car->rr));
  OPL3_WriteReg(&g_chip, slot_reg(ms, 0xe0), (uint8_t)(mod->wave & 7));
  OPL3_WriteReg(&g_chip, slot_reg(cs, 0xe0), (uint8_t)(car->wave & 7));

  note2 = clampi(note + p->ko[pass], 0, 127);
  note_freq(note2, &fn, &blk);
  fine = vd_exp2((float)p->fine[pass] / 384.0f);   /* 1/32 semitone */
  fn = clampi((int)((float)fn * fine + 0.5f), 0, 1023);

  OPL3_WriteReg(&g_chip, chan_reg(ch, 0xa0), (uint8_t)(fn & 0xff));
  data = 0xf0 | ((p->fb[pass] & 7) << 1) | (p->con[pass] & 1);
  OPL3_WriteReg(&g_chip, chan_reg(ch, 0xc0), (uint8_t)data);

  g_ch[ch].fnum = fn;
  g_ch[ch].block = blk;
  g_ch[ch].age = ++g_age;
  data = 0x20 | ((fn >> 8) & 3) | ((blk & 7) << 2);
  OPL3_WriteReg(&g_chip, chan_reg(ch, 0xb0), (uint8_t)data);
}

/* ------------------------------------------------------------------ factory
 * Raw YMF262 register recipes, original designs for General MIDI drum slots.
 * All envelopes decay to silence (sl = 15); short dr/rr nibbles make them
 * percussive. avekm values with 0x80/0x40 set use the chip's tremolo/vibrato
 * on hats and cymbals (globally enabled by ld_opl_reset()).
 */
#define LD_OP(m, t, a, d, s, r, w, ak, ks) { (m), (t), (a), (d), (s), (r), (w), (ak), (ks) }

static const ld_opl_patch LD_FACTORY[LD_OPL3_FACTORY_COUNT] = {
  { /* 0  OPL3 KICK: sine body with a short pitch-dropping FM transient */
    1,
    { { LD_OP(1, 22, 15, 9, 15, 7, 0, 0, 0), LD_OP(1, 12, 15, 8, 15, 7, 0, 0, 0) },
      { LD_OP(1, 20, 15, 9, 15, 7, 0, 0, 0), LD_OP(1, 14, 15, 8, 15, 7, 0, 0, 0) } },
    { 6, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }
  },
  { /* 1  OPL3 KICK 2: tighter, a little higher and drier */
    1,
    { { LD_OP(2, 24, 15, 12, 15, 5, 0, 0, 0), LD_OP(1, 14, 15, 10, 15, 5, 0, 0, 0) },
      { LD_OP(2, 24, 15, 12, 15, 5, 0, 0, 0), LD_OP(1, 14, 15, 10, 15, 5, 0, 0, 0) } },
    { 7, 0 }, { 0, 0 }, { 2, 0 }, { 0, 0 }
  },
  { /* 2  OPL3 SNARE: buzzy pulse modulator over abs-sine body */
    1,
    { { LD_OP(7, 26, 15, 11, 15, 7, 3, 0, 0), LD_OP(5, 18, 15, 10, 15, 6, 2, 0, 0) },
      { LD_OP(7, 26, 15, 11, 15, 7, 3, 0, 0), LD_OP(5, 18, 15, 10, 15, 6, 2, 0, 0) } },
    { 4, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }
  },
  { /* 3  OPL3 RIM: very short metallic click */
    1,
    { { LD_OP(9, 28, 15, 14, 15, 4, 3, 0, 0), LD_OP(7, 20, 15, 13, 15, 4, 3, 0, 0) },
      { LD_OP(9, 28, 15, 14, 15, 4, 3, 0, 0), LD_OP(7, 20, 15, 13, 15, 4, 3, 0, 0) } },
    { 2, 0 }, { 0, 0 }, { 7, 0 }, { 0, 0 }
  },
  { /* 4  OPL3 CLAP: two layered noise bursts, the second slightly detuned */
    2,
    { { LD_OP(5, 28, 15, 13, 15, 5, 3, 0, 0), LD_OP(3, 22, 15, 12, 15, 5, 2, 0, 0) },
      { LD_OP(4, 30, 14, 8, 15, 8, 2, 0, 0), LD_OP(3, 24, 14, 7, 15, 8, 2, 0, 0) } },
    { 3, 2 }, { 0, 0 }, { 0, 0 }, { 0, 3 }
  },
  { /* 5  OPL3 HAT CLOSED: tremolo metallic burst */
    1,
    { { LD_OP(15, 32, 15, 14, 15, 3, 2, 0x9f, 0), LD_OP(7, 28, 15, 13, 15, 3, 3, 0x97, 0) },
      { LD_OP(15, 32, 15, 14, 15, 3, 2, 0x9f, 0), LD_OP(7, 28, 15, 13, 15, 3, 3, 0x97, 0) } },
    { 5, 0 }, { 0, 0 }, { 12, 0 }, { 0, 0 }
  },
  { /* 6  OPL3 HAT PEDAL: tighter and quieter than the closed hat */
    1,
    { { LD_OP(12, 34, 15, 15, 15, 2, 2, 0x9c, 0), LD_OP(6, 30, 15, 14, 15, 2, 3, 0x96, 0) },
      { LD_OP(12, 34, 15, 15, 15, 2, 2, 0x9c, 0), LD_OP(6, 30, 15, 14, 15, 2, 3, 0x96, 0) } },
    { 4, 0 }, { 0, 0 }, { 12, 0 }, { 0, 0 }
  },
  { /* 7  OPL3 HAT OPEN: long metallic decay */
    1,
    { { LD_OP(15, 32, 15, 6, 15, 8, 2, 0x9f, 0), LD_OP(7, 28, 15, 5, 15, 8, 3, 0x97, 0) },
      { LD_OP(15, 32, 15, 6, 15, 8, 2, 0x9f, 0), LD_OP(7, 28, 15, 5, 15, 8, 3, 0x97, 0) } },
    { 5, 0 }, { 0, 0 }, { 12, 0 }, { 0, 0 }
  },
  { /* 8  OPL3 TOM LOW: tuned sine shell */
    1,
    { { LD_OP(1, 26, 15, 8, 15, 8, 0, 0, 0), LD_OP(2, 14, 15, 7, 15, 8, 0, 0, 0) },
      { LD_OP(1, 26, 15, 8, 15, 8, 0, 0, 0), LD_OP(2, 14, 15, 7, 15, 8, 0, 0, 0) } },
    { 3, 0 }, { 0, 0 }, { -5, 0 }, { 0, 0 }
  },
  { /* 9  OPL3 TOM MID */
    1,
    { { LD_OP(2, 26, 15, 7, 15, 7, 0, 0, 0), LD_OP(3, 16, 15, 6, 15, 7, 0, 0, 0) },
      { LD_OP(2, 26, 15, 7, 15, 7, 0, 0, 0), LD_OP(3, 16, 15, 6, 15, 7, 0, 0, 0) } },
    { 3, 0 }, { 0, 0 }, { -4, 0 }, { 0, 0 }
  },
  { /* 10 OPL3 TOM HI */
    1,
    { { LD_OP(3, 26, 15, 6, 15, 6, 0, 0, 0), LD_OP(4, 18, 15, 5, 15, 6, 0, 0, 0) },
      { LD_OP(3, 26, 15, 6, 15, 6, 0, 0, 0), LD_OP(4, 18, 15, 5, 15, 6, 0, 0, 0) } },
    { 2, 0 }, { 0, 0 }, { -3, 0 }, { 0, 0 }
  },
  { /* 11 OPL3 CRASH: long vibrato wash */
    1,
    { { LD_OP(14, 34, 15, 3, 15, 12, 2, 0x5e, 0), LD_OP(11, 30, 15, 2, 15, 12, 2, 0x5b, 0) },
      { LD_OP(14, 34, 15, 3, 15, 12, 2, 0x5e, 0), LD_OP(11, 30, 15, 2, 15, 12, 2, 0x5b, 0) } },
    { 6, 0 }, { 0, 0 }, { 12, 0 }, { 0, 0 }
  },
  { /* 12 OPL3 RIDE: metallic wash with a clearer ping */
    1,
    { { LD_OP(12, 32, 15, 4, 15, 10, 2, 0x5c, 0), LD_OP(9, 26, 15, 3, 15, 10, 0, 0x59, 0) },
      { LD_OP(12, 32, 15, 4, 15, 10, 2, 0x5c, 0), LD_OP(9, 26, 15, 3, 15, 10, 0, 0x59, 0) } },
    { 4, 0 }, { 0, 0 }, { 12, 0 }, { 0, 0 }
  },
  { /* 13 OPL3 COWBELL: two additive square voices, ~3:2 partials */
    2,
    { { LD_OP(5, 28, 15, 14, 15, 4, 3, 0, 0), LD_OP(7, 20, 15, 13, 15, 4, 3, 0, 0) },
      { LD_OP(6, 26, 15, 14, 15, 4, 3, 0, 0), LD_OP(9, 22, 15, 13, 15, 4, 3, 0, 0) } },
    { 0, 0 }, { 1, 1 }, { -12, -12 }, { 0, 1 }
  },
  { /* 14 OPL3 SHAKER: tiny tremolo noise tick */
    1,
    { { LD_OP(15, 34, 15, 15, 15, 2, 2, 0x9f, 0), LD_OP(10, 30, 15, 14, 15, 2, 3, 0x9a, 0) },
      { LD_OP(15, 34, 15, 15, 15, 2, 2, 0x9f, 0), LD_OP(10, 30, 15, 14, 15, 2, 3, 0x9a, 0) } },
    { 4, 0 }, { 0, 0 }, { 12, 0 }, { 0, 0 }
  },
  { /* 15 OPL3 PERC: woody click */
    1,
    { { LD_OP(6, 30, 15, 12, 15, 5, 3, 0, 0), LD_OP(4, 22, 15, 10, 15, 5, 2, 0, 0) },
      { LD_OP(6, 30, 15, 12, 15, 5, 3, 0, 0), LD_OP(4, 22, 15, 10, 15, 5, 2, 0, 0) } },
    { 3, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }
  }
};

static const char *const LD_FACTORY_NAME[LD_OPL3_FACTORY_COUNT] = {
  "OPL3 KICK", "OPL3 KICK 2", "OPL3 SNARE", "OPL3 RIM",
  "OPL3 CLAP", "OPL3 HAT CLOSED", "OPL3 HAT PEDAL", "OPL3 HAT OPEN",
  "OPL3 TOM LOW", "OPL3 TOM MID", "OPL3 TOM HI", "OPL3 CRASH",
  "OPL3 RIDE", "OPL3 COWBELL", "OPL3 SHAKER", "OPL3 PERC"
};

void ld_opl_init(float sr)
{
  g_sr = sr > 1000.0f ? sr : 48000.0f;
  ld_opl_reset();
}

void ld_opl_reset(void)
{
  int i, slot;

  OPL3_Reset(&g_chip, (uint32_t)g_sr);
  OPL3_WriteReg(&g_chip, 0x105, 0x01);  /* OPL3 mode: 8 waveforms + stereo */
  OPL3_WriteReg(&g_chip, 0x104, 0x00);  /* all 18 channels in 2-op mode */
  OPL3_WriteReg(&g_chip, 0x08, 0x00);   /* normal note select */
  OPL3_WriteReg(&g_chip, 0xbd, 0xc0);   /* tremolo + vibrato on, rhythm off */

  for (i = 0; i < LD_OPL_CHANS; i++) {
    g_ch[i].owner = -1;
    g_ch[i].pass = 0;
    g_ch[i].active = 0;
    g_ch[i].fnum = 0;
    g_ch[i].block = 4;
    g_ch[i].age = 0;
  }
  for (slot = 0; slot < LD_OPL3_SLOTS; slot++) {
    g_slot_ch[slot][0] = -1;
    g_slot_ch[slot][1] = -1;
  }
  g_age = 0;
  g_idle_limit = (int)(g_sr * (float)LD_OPL_TAIL_SEC);
  g_idle = g_idle_limit;   /* nothing to render until the first trigger */
}

void ld_opl_trigger(int slot, int note, int vel, const ld_opl_patch *p)
{
  int need, ch0, ch1;

  if (slot < 0 || slot >= LD_OPL3_SLOTS || p == 0) return;
  ld_opl_release(slot);   /* a retrigger chokes the previous hit in this slot */

  need = clampi(p->nch, 1, 2);
  ch0 = alloc_channel(slot, 0);
  if (ch0 < 0) return;
  program_voice(ch0, note, vel, p, 0);

  if (need == 2) {
    ch1 = alloc_channel(slot, 1);
    if (ch1 >= 0) program_voice(ch1, note, vel, p, 1);
  }
  g_idle = 0;
}

void ld_opl_release(int slot)
{
  if (release_slot(slot)) g_idle = 0;   /* keep rendering the release tail */
}

void ld_opl_all_off(void)
{
  int slot, n = 0;
  for (slot = 0; slot < LD_OPL3_SLOTS; slot++) n += release_slot(slot);
  if (n) g_idle = 0;
}

void ld_opl_render(float *l, float *r, int n)
{
  int i, active;
  int16_t s[2];

  if (l == 0 || r == 0 || n <= 0) return;
  active = ld_opl_count();
  if (!active && g_idle >= g_idle_limit) {
    for (i = 0; i < n; i++) { l[i] = 0.0f; r[i] = 0.0f; }
    return;
  }
  if (g_idle >= g_idle_limit) {
    /* Wake from a long idle stretch: let the resampler forget stale samples. */
    OPL3_GenerateResampled(&g_chip, s);
    OPL3_GenerateResampled(&g_chip, s);
  }
  g_idle = 0;

  for (i = 0; i < n; i++) {
    float a, b;
    OPL3_GenerateResampled(&g_chip, s);
    a = (float)s[0] * (1.0f / 32768.0f) * LD_OPL_GAIN;
    b = (float)s[1] * (1.0f / 32768.0f) * LD_OPL_GAIN;
    l[i] = a < -1.0f ? -1.0f : (a > 1.0f ? 1.0f : a);
    r[i] = b < -1.0f ? -1.0f : (b > 1.0f ? 1.0f : b);
  }
  if (!active && g_idle < g_idle_limit) g_idle += n;
}

int ld_opl_count(void)
{
  int i, n = 0;
  for (i = 0; i < LD_OPL_CHANS; i++) if (g_ch[i].active) n++;
  return n;
}

const char *ld_opl_name(int i)
{
  if (i < 0 || i >= LD_OPL3_FACTORY_COUNT) i = 0;
  return LD_FACTORY_NAME[i];
}

const ld_opl_patch *ld_opl_factory(int i)
{
  if (i < 0 || i >= LD_OPL3_FACTORY_COUNT) i = 0;
  return &LD_FACTORY[i];
}

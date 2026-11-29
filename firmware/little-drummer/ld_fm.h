/* SPDX-License-Identifier: Apache-2.0 */
/*
 * LITTLE DRUMMER -- two FM drum engines, audio flow only.
 *
 * DX2 is original work by the author, self-derived from FUNKY-TRAIN's 2-op
 * voice in firmware/funky-train/synth.c (Apache-2.0): carrier and modulator
 * use the SDK's vd_sin / vd_env pattern. FUNKY-TRAIN lists only the VIBE FM
 * SDK as third-party.
 * DX6 is original work by the author, self-derived from BAR-FLY's six-op
 * engine in firmware/bar-fly/fm.c (Apache-2.0): modulator-first operator
 * ordering, one pass over the operators per sample. Its DX7-style patch ideas
 * follow the EMU E.PNO / algorithm 5 recipe credited by BAR-FLY to
 * joakimeriksson/fm1-emu (MIT, Copyright 2026 Joakim Eriksson). No Dexed or
 * Yamaha code was used.
 *
 * No host calls, no heap: every voice and all state live in this module.
 */
#ifndef LD_FM_H
#define LD_FM_H

#include "vibe.h"
#include "vibe_dsp.h"

#define LD_FM_VOICES 24
#define LD_DX2_COUNT 16
#define LD_DX6_COUNT 16

/* 2-op FM. Times are seconds, levels 0..1, octave shifts the drum's base note. */
typedef struct { float ratio,index,fb,m_ar,m_dr,m_sl,m_rr,c_ar,c_dr,c_sl,c_rr,level; int octave; } ld_dx2_patch;

/* 6-op DX7-style patch. Operators are stored modulator-first: op i may only
 * modulate a later operator, so one pass per sample is enough.
 *   ratio  = frequency multiplier x100 (e.g. 250 = 2.50)
 *   detune = cents, level/sl = x100, ar/dr/rr = milliseconds
 *   dest   = -1 for an output carrier, else the operator index to modulate
 *   fb     = self feedback x100, wave = 0 sine, 1 half sine, 2 abs sine, 3 pulse
 */
typedef struct { int nops; struct { int ratio,detune,level,ar,dr,sl,rr,dest,fb,wave; } op[6]; } ld_dx6_patch;

void ld_fm_init(float sr);
void ld_fm_reset(void);
void ld_fm_trigger(int slot,int note,int vel,int engine,const void *patch);
void ld_fm_release(int slot);
void ld_fm_render(float *l,float *r,int n);

int ld_fm_dx2_count(void);
int ld_fm_dx6_count(void);
const char *ld_fm_dx2_name(int i);
const char *ld_fm_dx6_name(int i);
const ld_dx2_patch *ld_fm_dx2_factory(int i);
const ld_dx6_patch *ld_fm_dx6_factory(int i);

#endif

/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
/*
 * LITTLE DRUMMER: OPL3 drum engine.
 *
 * Audio-flow only wrapper around one Nuked OPL3 (YMF262) chip. Recipes are raw
 * chip register fields, using the same 0x20/0x40/0x60/0x80/0xa0/0xb0/0xc0/0xe0
 * mapping as BAR-FLY's fm.c. Each of the 16 kit slots owns up to two chip
 * channels (2-op voices); the chip has 18 channels in total.
 */
#ifndef LD_OPL3_H
#define LD_OPL3_H

#include "vibe.h"

#define LD_OPL3_SLOTS 16
#define LD_OPL3_FACTORY_COUNT 16

/* One YMF262 operator as raw register fields. tl is 6-bit (higher = quieter),
 * envelopes are 4-bit, sl is inverted (0 = full sustain, 15 = silence). When
 * avekm is 0 the 0x20 register defaults to KSR + mult; ksl is the 0x40 high
 * bits. */
typedef struct {
  uint8_t mult, tl, ar, dr, sl, rr, wave, avekm, ksl;
} ld_opl_op;

/* nch = 1: one 2-op FM voice; nch = 2: two layered 2-op voices. ko and fine
 * are per-voice note (semitones) and fine tune (1/32 semitone) offsets. */
typedef struct {
  int nch;
  ld_opl_op op[2][2];   /* [voice][0 = modulator, 1 = carrier] */
  uint8_t fb[2], con[2];/* feedback 0..7, connection 0 = FM, 1 = additive */
  int8_t ko[2], fine[2];
} ld_opl_patch;

void ld_opl_init(float sr);
void ld_opl_reset(void);
void ld_opl_trigger(int slot, int note, int vel, const ld_opl_patch *p);
void ld_opl_release(int slot);
void ld_opl_all_off(void);
void ld_opl_render(float *l, float *r, int n);
int ld_opl_count(void);
const char *ld_opl_name(int i);
const ld_opl_patch *ld_opl_factory(int i);

#endif

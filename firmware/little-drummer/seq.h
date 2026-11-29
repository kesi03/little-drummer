/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
#ifndef LD_SEQ_H
#define LD_SEQ_H

#include "ld.h"

/*
 * LITTLE DRUMMER step sequencer: 16 patterns x 16 lanes x 64 sixteenth steps
 * (4 bars). A lane is a kit slot (LD_KIT_NAME / LD_KIT_NOTE); a step holds one
 * velocity byte: 0 = off, 1..127 = hit.
 *
 * Two flows: everything here except ld_seq_render() is control flow (init,
 * events, draw). ld_seq_render() is audio flow only: it calls ld_kit_trigger()
 * for due steps and never calls a host service. In vibe_on_audio(), call
 * ld_seq_render(frames) before ld_kit_render(...) as usual.
 */
#define LD_SEQ_PATTERNS 16
#define LD_SEQ_LANES   16
#define LD_SEQ_STEPS   64
#define LD_SEQ_NAME_LEN 16              /* 15 characters plus NUL */

/* Pattern names, char[16] each. Edit from the control flow; stored with the
 * patterns by ld_seq_store_save(). */
extern char ld_seq_name[LD_SEQ_PATTERNS][LD_SEQ_NAME_LEN];

void ld_seq_init(float sr);             /* control: remember the sample rate */

void ld_seq_clear(int pat);             /* control: clear steps, name and tempo */
void ld_seq_set(int pat, int lane, int step, int vel); /* 0 clears, 1..127 sets */
int  ld_seq_get(int pat, int lane, int step);          /* 0..127 */

/* Quantise MIDI ticks to 16ths (tick / (tpq/4)), drop notes past 4 bars and
 * map GM notes to lanes with ld_kit_slot_for_note(). */
void ld_seq_import_beat(int pat, const ld_beat *b);

/* One ld_note per set step at tick = step * (96/4), tpq 96, total 96*64.
 * b->name comes from the pattern name; b->bpm from the last import or start.
 * A fully dense pattern exceeds LD_BEAT_NOTES, so export stops there. */
void ld_seq_export_beat(int pat, ld_beat *b);

/* control -> audio: start / stop (bpm in 20..400, swing 0..1). */
void ld_seq_start(int pat, float bpm, float swing);
void ld_seq_stop(void);
int  ld_seq_playing(void);              /* as requested by the last command */
int  ld_seq_position(void);             /* 0..63 playhead, updated each render */

void ld_seq_render(int frames);         /* audio flow only */

/* Control flow: choose where sequencer hits go.  The firmware installs its
 * patch-aware trigger here; the default is the plain kit trigger. */
typedef void (*ld_seq_trigger_fn)(int note, int vel, float pan);
void ld_seq_set_trigger(ld_seq_trigger_fn fn);

/* Storage ("ld-seq-v1", versioned 'LDS1' magic). Control flow only.
 * save: 0 = ok, -1 = host error. load: 0 = ok, -1 = missing / invalid file. */
int  ld_seq_store_save(void);
int  ld_seq_store_load(void);

#endif

/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
#ifndef LD_SEQ_H
#define LD_SEQ_H

#include "ld.h"

/*
 * LITTLE DRUMMER beat sequencer: 16 patterns x 16 lanes x 16 quarter-note
 * beats (4 bars). The stored grid is still 16 patterns x 16 lanes x 64
 * sixteenth slots for compatibility with ld-seq-v1; one visible beat merges
 * its four slots and a beat edit writes the first slot only. A lane is a kit
 * slot (LD_KIT_NAME / LD_KIT_NOTE); a velocity byte is 0 = off, 1..127 = hit.
 *
 * Two flows: everything here except ld_seq_render() is control flow (init,
 * events, draw). ld_seq_render() is audio flow only: it calls ld_kit_trigger()
 * for due sixteenths and never calls a host service. In vibe_on_audio(), call
 * ld_seq_render(frames) before ld_kit_render(...) as usual.
 */
#define LD_SEQ_PATTERNS 16
#define LD_SEQ_LANES   16
#define LD_SEQ_BEATS   16
#define LD_SEQ_SUBSTEPS 4
#define LD_SEQ_STEPS   (LD_SEQ_BEATS * LD_SEQ_SUBSTEPS)
#define LD_SEQ_NAME_LEN 16              /* 15 characters plus NUL */

/* Pattern names, char[16] each. Edit from the control flow; stored with the
 * patterns by ld_seq_store_save(). */
extern char ld_seq_name[LD_SEQ_PATTERNS][LD_SEQ_NAME_LEN];

void ld_seq_init(float sr);             /* control: remember the sample rate */

void ld_seq_clear(int pat);             /* control: clear steps, name and tempo */
void ld_seq_set(int pat, int lane, int step, int vel); /* 0 clears, 1..127 sets */
int  ld_seq_get(int pat, int lane, int step);          /* 0..127 */

/* Beat view over the compatible sixteenth storage. A beat reads as the
 * loudest of its four slots; writing a beat keeps one hit on its first slot
 * and clears the other three, so a visible cell always means one hit. */
void ld_seq_beat_set(int pat, int lane, int beat, int vel);
int  ld_seq_beat_get(int pat, int lane, int beat);     /* 0..127 */
int  ld_seq_beat_position(void);                       /* 0..15 playhead beat */

/* Quantise MIDI ticks to quarter-note beats (tick / tpq), drop notes past 4
 * bars and map GM notes to lanes with ld_kit_slot_for_note(). */
void ld_seq_import_beat(int pat, const ld_beat *b);

/* One ld_note per set beat at tick = beat * 96, tpq 96, total 96*16.
 * b->name comes from the pattern name; b->bpm from the last import or start.
 * A fully dense pattern exceeds LD_BEAT_NOTES, so export stops there. */
void ld_seq_export_beat(int pat, ld_beat *b);

/* control -> audio: start / stop (bpm in 20..400, swing 0..1). */
void ld_seq_start(int pat, float bpm, float swing);
void ld_seq_stop(void);
int  ld_seq_playing(void);              /* as requested by the last command */
int  ld_seq_position(void);             /* 0..63 playhead, updated each render */

void ld_seq_render(int frames);         /* audio flow only */
void ld_seq_set_enabled_mask(unsigned int mask); /* audio flow only; bit per instrument lane */

/* Control flow: choose where sequencer hits go.  The firmware installs its
 * patch-aware trigger here; the default is the plain kit trigger. */
typedef void (*ld_seq_trigger_fn)(int note, int vel, float pan);
void ld_seq_set_trigger(ld_seq_trigger_fn fn);

/* Storage ("ld-seq-v1", versioned 'LDS1' magic). Control flow only.
 * save: 0 = ok, -1 = host error. load: 0 = ok, -1 = missing / invalid file. */
int  ld_seq_store_save(void);
int  ld_seq_store_load(void);

#endif

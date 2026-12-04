/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
#ifndef LD_PATCHES_H
#define LD_PATCHES_H

#include "ld.h"

/* The FM engines live in their own headers (created alongside this module).
 * They define ld_dx2_patch, ld_dx6_patch and ld_opl_patch plus their factory()
 * helpers.  The __has_include guards keep this bank compilable on its own: with
 * the real headers present we store their exact parameter blocks; without them
 * the small stand-ins below still give every slot a fixed-size editable blob.
 * A bank written with stand-ins is rejected by the layout tag in the file
 * header, so the two builds never silently share incompatible patches. */
#if defined(__has_include)
#  if __has_include("ld_fm.h")
#    define LD_PATCH_HAVE_LD_FM 1
#    include "ld_fm.h"
#  endif
#  if __has_include("ld_opl3.h")
#    define LD_PATCH_HAVE_LD_OPL3 1
#    include "ld_opl3.h"
#  endif
#endif

#ifndef LD_PATCH_HAVE_LD_FM
typedef struct { uint8_t data[96]; } ld_dx2_patch;
typedef struct { uint8_t data[128]; } ld_dx6_patch;
#endif
#ifndef LD_PATCH_HAVE_LD_OPL3
typedef struct { uint8_t data[64]; } ld_opl_patch;
#endif

/* One patch per kit slot.  `src` picks what makes a hit: a loaded/generated
 * sample, the built-in synth, or one of the three FM engines.  `preset` is the
 * factory index, or -1 when `user` is set and the parameter block below is the
 * sound.  All three FM blocks are kept for every slot so switching an engine
 * never destroys the other edits. */
#define LD_PATCH_SLOTS 16
enum { LD_SRC_SAMPLE=0, LD_SRC_SYNTH, LD_SRC_DX2, LD_SRC_DX6, LD_SRC_OPL3, LD_SRC_N };
typedef struct { int src,preset,user; char name[24]; ld_dx2_patch dx2; ld_dx6_patch dx6; ld_opl_patch opl; } ld_slot_patch;
extern ld_slot_patch g_ld_patches[LD_PATCH_SLOTS];

/* Control flow only.  Save/load go through vibe_store_write/read; media work
 * is an asynchronous state machine driven from the draw/event flow. */
void ld_patch_init(void);                    /* fill factory defaults; call in vibe_on_init */
void ld_patch_set_factory(int slot,int src,int preset);
void ld_patch_set_factory_all(int src,int preset);
void ld_patch_set_source_all(int src);
int  ld_patch_store_save(void);              /* vibe_store_write, control flow */
int  ld_patch_store_load(void);              /* vibe_store_read, control flow; returns 1 if loaded */
void ld_patch_media_export(void);            /* start async export, control flow */
void ld_patch_media_poll(void);              /* drive import/export state machine; call each draw, bounded work */
int  ld_patch_media_busy(void);

/* Extra: start (or restart) the media import scan.  Call once from
 * vibe_on_init (for an automatic "newest .ldp wins" restore) or from a UI
 * action.  Each call asks vibe_media_sources once; VIBE_MEDIA_PENDING is
 * retried on later polls.  Ignoring the call while an export is running keeps
 * one state machine in charge of the shared blob. */
void ld_patch_media_reload(void);

/* Audio-safe snapshot.  Control-flow edits go into g_ld_patches, then
 * ld_patch_publish() copies the bank into the inactive audio buffer and swaps
 * it with one atomic index.  The audio flow reads only ld_patch_audio_bank()
 * and acknowledges each block with ld_patch_audio_ack(); the control flow
 * finishes the swap in ld_patch_poll() (call it from vibe_on_draw). */
const ld_slot_patch *ld_patch_audio_bank(void);
void ld_patch_audio_ack(void);
void ld_patch_publish(void);
void ld_patch_poll(void);

#endif

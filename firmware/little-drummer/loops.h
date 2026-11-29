/* BEAT-NICK -- 16 toggle loop decks (reduced-memory LITTLE DRUMMER port).
 *
 * Supported sources: WAV, MP3, FLAC, AIFF/AIF and REX/REX2, either directly,
 * from host media, or inside a ZIP archive with a manifest.  There is no
 * synthesised fallback: an empty deck is silence.
 *
 * Decoding is incremental in the control flow.  Each finished loop is copied
 * once into its own single buffer and published with one atomic flag.  The
 * audio flow never decodes, allocates or sees a half-written buffer.
 *
 * Memory budget for this module (~24.9 MB static, down from ~47 MB upstream):
 *   BN_LOOP_FRAMES 256000  -> loop_mem 16 x 2 x frames x int16 = 15.625 MiB
 *   BN_UPLOAD_MAX  4194304 -> 4 MiB host upload / source buffer
 *   BN_ZIP_MAX     2097152 -> 2 MiB extracted ZIP entry
 *   BN_ZIP_ENTRIES 32      -> central-directory table (was 64)
 *   scratch        2 x frames x int16 = 1 MiB (was 2 x float = 2 MiB;
 *                   the decoder quantises to int16 as it writes, so the
 *                   publish/crop results are unchanged)
 *   factory PCM    16 x 2 x 8192 x int16 = 0.5 MiB
 *   FLAC arena     640 KiB (was 2 MiB; dr_flac's bump allocator, see flacdec.c)
 *   plus small decoder/ZIP/waveform state (< 100 KiB).
 * The 16-slot x 2 (L/R) stereo int16 loop_mem and the publish/ack handshake
 * are unchanged.  Total with LITTLE DRUMMER's kit/MIDI buffers (~15 MB) is
 * about 40 MB, within the shared 64 MB firmware memory.
 *
 * Two internal fixes (no API/semantic change): ID3 detection uses a 3-byte
 * magic, and the dr_flac stream user-data is static so it outlives open().
 *
 * SPDX-License-Identifier: Apache-2.0 (beat-nick derivation); vendored
 * decoders keep their own licences (minimp3 CC0, dr_flac public domain,
 * miniz Unlicense) -- see the file headers and THIRD-PARTY-NOTICES.md.
 */
#ifndef BN_LOOPS_H
#define BN_LOOPS_H

#include "vibe.h"

#define BN_MAX_LOOPS  16
#define BN_LOOP_FRAMES 256000               /* 5.3 s at 48 kHz */
#define BN_UPLOAD_MAX 4194304               /* 4 MB source / ZIP */
#define BN_ZIP_MAX    2097152               /* one extracted loop */
#define BN_ZIP_ENTRIES 32                   /* ZIP central-directory entries */
#define BN_WAVE_BUCKETS 128                 /* Editor waveform, 4 bytes per bucket */

typedef struct {
  float gain;
  float rate[BN_MAX_LOOPS];   /* effective rate per deck, after BPM following */
  float fade;
  int sync;                   /* 0 = off, 1 = next beat, 2 = next bar */
} bn_loop_ctrl;

void bn_loops_init(float sr);
void bn_loops_reset(void);

/* Control flow only.  src must stay valid until decode_finish or zip_step
 * reports completion; the Editor upload buffer and ZIP scratch buffer do. */
uint8_t *bn_upload_buffer(void);
int bn_upload_capacity(void);
int bn_decode_begin(int slot, const char *name, const uint8_t *src, int bytes);
int bn_decode_step(void);       /* 0 = more work, 1 = finished, -1 = failed */
int bn_decode_finish(int slot, const char *name);
int bn_decode_upload(int slot, const char *name, const uint8_t *src, int bytes);
/* Finishing a decode stages the loop; this publishes it once the audio flow
 * has acknowledged that it is not reading that slot.  1 = nothing pending. */
int bn_loops_publish_step(void);

int bn_zip_begin(const uint8_t *src, int bytes);
int bn_zip_step(void);          /* 0 = more work, 1 = finished, -1 = failed */
int bn_zip_loaded_count(void);

void bn_loop_clear(int slot);
void bn_loop_clear_all(void);
/* Installs one of the baked-in PCM loops.  Control flow / init only. */
void bn_loop_set_factory(int slot);
int bn_loop_valid(int slot);
int bn_loop_frames(int slot);
int bn_loop_rate(int slot);
const char *bn_loop_name(int slot);

/* Control flow only.  A compact waveform for the custom Editor: 128 buckets,
 * each four int8_t values (L min, L max, R min, R max) scaled by 1/128.
 * bn_wave_step() spreads the scan over draws; 1 means the data is ready. */
int bn_wave_begin(int slot);            /* 0 = started, -1 = no published loop */
int bn_wave_step(void);                 /* 0 = idle/more, 1 = ready, -1 = cancelled */
void bn_wave_cancel(void);
const int8_t *bn_wave_data(void);
int bn_wave_slot(void);
int bn_wave_frames(void);
int bn_wave_rate(void);
/* Destructive crop of a published loop.  Control flow only; stages a normal
 * publish so the audio flow lets go of the slot before the buffers change. */
int bn_loop_crop(int slot, int start, int end);   /* new frame count, or -1 */

/* Audio flow only.  A pad press toggles: pressing the playing pad fades it
 * out now; another pad waits for the current loop to reach its end, then
 * starts from frame zero.  bn_loop_fire() is the immediate takeover used to
 * start that queued deck at the boundary. */
void bn_loop_fire(int slot);
void bn_loop_release(int slot);
void bn_loop_toggle(int slot);
void bn_loop_stop_all(void);
/* A DAW/MIDI-clock START: restart the queued deck, else the playing one,
 * else the fallback pad, from frame zero. */
void bn_loop_transport_start(int fallback_slot);
int bn_loop_playing(int slot);
int bn_loop_queued(void);   /* slot waiting for the loop end or beat/bar, or -1 */
/* buses[slot][frame][0/1] receives one stereo sample per frame. */
void bn_loops_render(float buses[BN_MAX_LOOPS][VIBE_MAX_BLOCK][2], int n, const bn_loop_ctrl *c);

#endif

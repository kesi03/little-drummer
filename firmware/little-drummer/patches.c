/* SPDX-License-Identifier: Apache-2.0 – Copyright 2026 keste. VIBE FM SDK, see sdk/LICENSE and sdk/NOTICE. */
/*
 * LITTLE DRUMMER patch bank: one editable sound-source/preset per kit slot.
 *
 * ---------------------------------------------------------------------------
 * FILE FORMAT (vibe_store and "patches.ldp" media files are the same bytes)
 * ---------------------------------------------------------------------------
 * All integers are little-endian.  There are no pointers and no host-specific
 * data, so the file can be copied between the VIBE, the browser and the VST.
 *
 *   offset  size  field
 *        0     4  magic: 'LDP1' (bytes 4C 44 50 31)
 *        4     4  format version: 1
 *        8     4  payload length (must equal 16 * sizeof(ld_slot_patch))
 *       12     4  layout tag: derived from the struct/type sizes, so a bank
 *                  built with different FM headers is rejected, not misread
 *       16     4  CRC-32 of the payload (polynomial EDB88320, init/invert ~0)
 *       20     4  reserved, must be 0
 *       24     n  raw memory image of g_ld_patches, made with a single memcpy
 *
 * The whole thing lives in one static byte buffer; there is no heap and no
 * libc beyond memset/memcpy.  vibe_store_write/read are synchronous control-
 * flow calls.  Media import/export is a small state machine driven once per
 * draw call: each poll makes at most one sources/list/stat/read/append/close
 * call, honours VIBE_MEDIA_PENDING by retrying later, and treats -1 (source
 * pulled, file gone) as "nothing to do".  Nothing here is called from audio.
 *
 * Import picks the first writable media source, lists
 * "<key>/VIBE FM/little-drummer/", stats each *.ldp and uses the file with the
 * newest mtime.  Export writes "patches.ldp" into that same host-chosen folder
 * via vibe_media_create/append/close(handle, 1).
 */
#include "patches.h"

#define LD_PATCH_STORE_NAME   "ld-patches-v1"
#define LD_PATCH_MAGIC        0x4C445031u      /* 'LDP1' */
#define LD_PATCH_VERSION      1u
#define LD_PATCH_HDR          24
#define LD_PATCH_MEDIA_NAME   "patches.ldp"
#define LD_PATCH_MEDIA_FOLDER "VIBE FM/little-drummer/"
#define LD_PATCH_CHUNK        1024            /* bounded media/stat read size */
#define LD_PATCH_CAND_MAX     12              /* newest *.ldp candidates kept */
#define LD_PATCH_CAND_NAME    96

#define LD_PATCH_PAYLOAD      ((int)sizeof g_ld_patches)
#define LD_PATCH_TOTAL        (LD_PATCH_HDR + LD_PATCH_PAYLOAD)

enum {
  PM_IDLE = 0, PM_SOURCES, PM_LIST, PM_STAT, PM_READ,
  PM_CREATE, PM_APPEND, PM_CLOSE
};

ld_slot_patch g_ld_patches[LD_PATCH_SLOTS];

static uint8_t blob[LD_PATCH_HDR + sizeof g_ld_patches];
static char textbuf[2048];
static char src_key[64];
static char folder[VIBE_MEDIA_PATH];
static char cand_path[VIBE_MEDIA_PATH];
static char best_path[VIBE_MEDIA_PATH];
static char export_path[VIBE_MEDIA_PATH];
static char cand[LD_PATCH_CAND_MAX][LD_PATCH_CAND_NAME];
static int ncand, cand_i, cand_wrap, list_skip;
static int best_valid, best_index;
static int64_t best_mtime;
static int media_state, export_handle, export_off, read_pos;

/* Two complete banks for the two flows.  Only the control flow writes g_ld_patches
 * and the inactive half of audio_bank; only the audio flow reads the active half
 * and updates bank_seen.  Publishing one whole bank keeps the source, preset and
 * every parameter block consistent for a note-on. */
static ld_slot_patch audio_bank[2][LD_PATCH_SLOTS];
static volatile int bank_active;
static volatile int bank_seen;
static volatile int bank_pending;
static volatile int bank_dirty;

/* ---- tiny byte/CRC helpers -------------------------------------------------- */

static uint32_t ld_le32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void ld_put32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t ld_crc32(const uint8_t *p, int n)
{
  uint32_t c = 0xFFFFFFFFu;
  int i, k;
  for (i = 0; i < n; i++) {
    c ^= (uint32_t)p[i];
    for (k = 0; k < 8; k++) {
      uint32_t mask = 0u - (c & 1u);
      c = (c >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return ~c;
}

static uint32_t ld_layout_tag(void)
{
  return (uint32_t)sizeof(ld_slot_patch) * 131u +
         (uint32_t)sizeof(ld_dx2_patch) * 17u +
         (uint32_t)sizeof(ld_dx6_patch) * 7u +
         (uint32_t)sizeof(ld_opl_patch) * 3u +
         (uint32_t)LD_PATCH_SLOTS;
}

static void ld_blob_build(void)
{
  memset(blob, 0, sizeof blob);
  ld_put32(blob + 0, LD_PATCH_MAGIC);
  ld_put32(blob + 4, LD_PATCH_VERSION);
  ld_put32(blob + 8, (uint32_t)LD_PATCH_PAYLOAD);
  ld_put32(blob + 12, ld_layout_tag());
  memcpy(blob + LD_PATCH_HDR, g_ld_patches, (size_t)LD_PATCH_PAYLOAD);
  ld_put32(blob + 16, ld_crc32(blob + LD_PATCH_HDR, LD_PATCH_PAYLOAD));
  ld_put32(blob + 20, 0);
}

static int ld_blob_valid(void)
{
  if (ld_le32(blob + 0) != LD_PATCH_MAGIC) return 0;
  if (ld_le32(blob + 4) != LD_PATCH_VERSION) return 0;
  if (ld_le32(blob + 8) != (uint32_t)LD_PATCH_PAYLOAD) return 0;
  if (ld_le32(blob + 12) != ld_layout_tag()) return 0;
  if (ld_le32(blob + 20) != 0) return 0;
  return ld_le32(blob + 16) == ld_crc32(blob + LD_PATCH_HDR, LD_PATCH_PAYLOAD);
}

/* ---- factory defaults ------------------------------------------------------- */

static void ld_copy_name(char *dst, const char *src)
{
  int i = 0;
  while (src && src[i] && i < 23) { dst[i] = src[i]; i++; }
  for (; i < 24; i++) dst[i] = 0;
}

static void ld_copy_path(char *dst, const char *src, int max)
{
  int i = 0;
  while (src[i] && i < max - 1) { dst[i] = src[i]; i++; }
  dst[i] = 0;
}

static void ld_build_path(const char *base, const char *leaf, char *out, int max)
{
  int i = 0, j;
  while (base[i] && i < max - 1) { out[i] = base[i]; i++; }
  if (i > 0 && out[i - 1] != '/' && i < max - 1) out[i++] = '/';
  for (j = 0; leaf[j] && i < max - 1; j++) out[i++] = leaf[j];
  out[i] = 0;
}

static void ld_src_name(char *dst, int src, int preset)
{
  const char *tag = src == LD_SRC_SAMPLE ? "SMP" :
                    src == LD_SRC_SYNTH  ? "SYN" :
                    src == LD_SRC_DX2    ? "DX2" :
                    src == LD_SRC_DX6    ? "DX6" : "OPL";
  char digits[3];
  int i = 0, n = 0, j;
  int v = preset > 999 ? 999 : preset;
  while (i < 23 && tag[i]) { dst[i] = tag[i]; i++; }
  if (preset >= 0) {
    if (v >= 100) { digits[n++] = (char)('0' + v / 100); v %= 100; }
    if (v >= 10 || n) { digits[n++] = (char)('0' + v / 10); v %= 10; }
    digits[n++] = (char)('0' + v);
    if (i < 23) dst[i++] = ' ';
    for (j = 0; j < n && i < 23; j++) dst[i++] = digits[j];
  }
  for (; i < 24; i++) dst[i] = 0;
}

/* The engines expose factories as `const patch *`; copy them into the bank's
 * own value storage.  With no engine header, a zeroed block is the default. */
static ld_dx2_patch ld_patch_default_dx2(int preset)
{
  ld_dx2_patch p;
#if defined(LD_PATCH_HAVE_LD_FM)
  const ld_dx2_patch *f = ld_fm_dx2_factory(preset);
  memcpy(&p, f, sizeof p);
#else
  memset(&p, 0, sizeof p);
  (void)preset;
#endif
  return p;
}

static ld_dx6_patch ld_patch_default_dx6(int preset)
{
  ld_dx6_patch p;
#if defined(LD_PATCH_HAVE_LD_FM)
  const ld_dx6_patch *f = ld_fm_dx6_factory(preset);
  memcpy(&p, f, sizeof p);
#else
  memset(&p, 0, sizeof p);
  (void)preset;
#endif
  return p;
}

static ld_opl_patch ld_patch_default_opl(int preset)
{
  ld_opl_patch p;
#if defined(LD_PATCH_HAVE_LD_OPL3)
  const ld_opl_patch *f = ld_opl_factory(preset);
  memcpy(&p, f, sizeof p);
#else
  memset(&p, 0, sizeof p);
  (void)preset;
#endif
  return p;
}

void ld_patch_init(void)
{
  int i;
  memset(g_ld_patches, 0, sizeof g_ld_patches);
  for (i = 0; i < LD_PATCH_SLOTS; i++) {
    ld_slot_patch *p = &g_ld_patches[i];
    p->src = LD_SRC_SAMPLE;
    p->preset = i;               /* the matching factory kit slot */
    p->user = 0;
    ld_copy_name(p->name, LD_KIT_NAME[i]);
    p->dx2 = ld_patch_default_dx2(0);
    p->dx6 = ld_patch_default_dx6(0);
    p->opl = ld_patch_default_opl(0);
  }
  memset(blob, 0, sizeof blob);
  memcpy(audio_bank[0], g_ld_patches, sizeof g_ld_patches);
  memcpy(audio_bank[1], g_ld_patches, sizeof g_ld_patches);
  __atomic_store_n(&bank_active, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&bank_seen, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&bank_pending, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&bank_dirty, 0, __ATOMIC_RELEASE);
}

/* ---- publication: control edits -> audio snapshot --------------------------- */

const ld_slot_patch *ld_patch_audio_bank(void)
{
  int i = __atomic_load_n(&bank_active, __ATOMIC_ACQUIRE) & 1;
  return audio_bank[i];
}

void ld_patch_audio_ack(void)
{
  int active = __atomic_load_n(&bank_active, __ATOMIC_ACQUIRE) & 1;
  __atomic_store_n(&bank_seen, active, __ATOMIC_RELEASE);
}

void ld_patch_poll(void)
{
  int active, next;
  if (__atomic_load_n(&bank_pending, __ATOMIC_ACQUIRE)) {
    active = __atomic_load_n(&bank_active, __ATOMIC_ACQUIRE) & 1;
    if ((__atomic_load_n(&bank_seen, __ATOMIC_ACQUIRE) & 1) != active) return;
    __atomic_store_n(&bank_pending, 0, __ATOMIC_RELEASE);
  }
  if (!__atomic_load_n(&bank_dirty, __ATOMIC_ACQUIRE)) return;
  active = __atomic_load_n(&bank_active, __ATOMIC_ACQUIRE) & 1;
  next = active ^ 1;
  memcpy(audio_bank[next], g_ld_patches, sizeof g_ld_patches);
  __atomic_store_n(&bank_active, next, __ATOMIC_RELEASE);
  __atomic_store_n(&bank_pending, 1, __ATOMIC_RELEASE);
  __atomic_store_n(&bank_dirty, 0, __ATOMIC_RELEASE);
}

void ld_patch_publish(void)
{
  __atomic_store_n(&bank_dirty, 1, __ATOMIC_RELEASE);
  ld_patch_poll();
}

static void ld_patch_assign_factory(ld_slot_patch *p, int src, int preset)
{
  if (src < 0 || src >= LD_SRC_N) src = LD_SRC_SAMPLE;
  if (preset < 0) preset = 0;
  if (preset > 15) preset = 15;
  p->src = src;
  p->preset = preset;
  p->user = 0;
  ld_src_name(p->name, src, preset);
#if defined(LD_PATCH_HAVE_LD_FM)
  if (src == LD_SRC_DX2) ld_copy_name(p->name, ld_fm_dx2_name(preset));
  else if (src == LD_SRC_DX6) ld_copy_name(p->name, ld_fm_dx6_name(preset));
#endif
#if defined(LD_PATCH_HAVE_LD_OPL3)
  if (src == LD_SRC_OPL3) ld_copy_name(p->name, ld_opl_name(preset));
#endif
  /* Loading the matching factory block makes an engine switch audible at
   * once; the other engines keep whatever the user edited for them. */
  if (src == LD_SRC_DX2) p->dx2 = ld_patch_default_dx2(preset);
  else if (src == LD_SRC_DX6) p->dx6 = ld_patch_default_dx6(preset);
  else if (src == LD_SRC_OPL3) p->opl = ld_patch_default_opl(preset);
}

void ld_patch_set_factory(int slot, int src, int preset)
{
  if (slot < 0 || slot >= LD_PATCH_SLOTS) return;
  ld_patch_assign_factory(&g_ld_patches[slot], src, preset);
  ld_patch_publish();
}

void ld_patch_set_factory_all(int src, int preset)
{
  int i;
  for (i = 0; i < LD_PATCH_SLOTS; i++)
    ld_patch_assign_factory(&g_ld_patches[i], src, preset);
  ld_patch_publish();
}

void ld_patch_set_source_all(int src)
{
  int i;
  if (src < 0 || src >= LD_SRC_N) src = LD_SRC_SAMPLE;
  for (i = 0; i < LD_PATCH_SLOTS; i++) {
    int preset = g_ld_patches[i].preset;
    if (preset < 0 || preset > 15) preset = 0;
    ld_patch_assign_factory(&g_ld_patches[i], src, preset);
  }
  ld_patch_publish();
}

/* ---- synchronous vibe_store ------------------------------------------------- */

static int ld_is_exporting(void)
{
  return media_state == PM_CREATE || media_state == PM_APPEND || media_state == PM_CLOSE;
}

int ld_patch_store_save(void)
{
  /* One owner of the shared blob at a time.  A save cancels a pending import;
   * it cannot interrupt an export that is streaming that same buffer. */
  if (ld_is_exporting()) return 0;
  if (media_state != PM_IDLE) media_state = PM_IDLE;
  ld_blob_build();
  return vibe_store_write(LD_PATCH_STORE_NAME, blob, LD_PATCH_TOTAL) == 0 ? 1 : 0;
}

int ld_patch_store_load(void)
{
  int n;
  if (ld_is_exporting()) return 0;
  if (media_state != PM_IDLE) media_state = PM_IDLE;  /* cancel an old scan */
  n = vibe_store_read(LD_PATCH_STORE_NAME, blob, (int)sizeof blob);
  if (n != LD_PATCH_TOTAL || !ld_blob_valid()) return 0;
  memcpy(g_ld_patches, blob + LD_PATCH_HDR, (size_t)LD_PATCH_PAYLOAD);
  ld_patch_publish();
  return 1;
}

/* ---- media scanning helpers ------------------------------------------------- */

static int ld_is_ldp(const char *name, int len)
{
  static const char ext[4] = { 'l', 'd', 'p', 0 };
  int i;
  if (len < 4) return 0;
  name += len - 4;
  for (i = 0; i < 4; i++) {
    char c = name[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    if (c != ext[i]) return 0;
  }
  return 1;
}

static void ld_add_candidate(const char *name, int len)
{
  int i, at;
  if (len < 1) return;
  if (len >= LD_PATCH_CAND_NAME) len = LD_PATCH_CAND_NAME - 1;
  if (ncand < LD_PATCH_CAND_MAX) at = ncand++;
  else at = cand_wrap++ % LD_PATCH_CAND_MAX;   /* keep the last N names */
  for (i = 0; i < len; i++) cand[at][i] = name[i];
  cand[at][len] = 0;
}

/* sources: "<key>\t<flags>\t<label>\n" -- take the first writable key. */
static int ld_parse_sources(void)
{
  const char *p = textbuf;
  while (*p) {
    const char *e = p, *t1, *t2, *c;
    while (*e && *e != '\n') e++;
    t1 = p;
    while (t1 < e && *t1 != '\t') t1++;
    t2 = t1;
    if (t2 < e) t2++;
    while (t2 < e && *t2 != '\t') t2++;
    if (t1 < e && t2 < e) {
      for (c = t1 + 1; c < t2; c++) {
        if (*c == 'w') {
          int i = 0;
          for (c = p; c < t1 && i < 63; c++) src_key[i++] = *c;
          src_key[i] = 0;
          return 1;
        }
      }
    }
    p = *e ? e + 1 : e;
  }
  return 0;
}

/* list: "f\t<bytes>\t<name>\n" (folders are "d\t\t<name>"). */
static int ld_parse_list(void)
{
  const char *p = textbuf;
  int lines = 0;
  while (*p) {
    const char *e = p, *t1, *t2, *name;
    int len;
    while (*e && *e != '\n') e++;
    lines++;
    if (*p == 'f') {
      t1 = p + 1;
      while (t1 < e && *t1 != '\t') t1++;
      t2 = t1;
      if (t2 < e) t2++;
      while (t2 < e && *t2 != '\t') t2++;
      if (t2 < e) {
        name = t2 + 1;
        len = (int)(e - name);
        if (ld_is_ldp(name, len)) ld_add_candidate(name, len);
      }
    }
    p = *e ? e + 1 : e;
  }
  return lines;
}

void ld_patch_media_reload(void)
{
  /* An export owns the shared blob until its close() is done. */
  if (ld_is_exporting()) return;
  ncand = 0; cand_i = 0; cand_wrap = 0; list_skip = 0;
  best_valid = 0; best_index = 0; best_mtime = 0;
  media_state = PM_SOURCES;
}

/* ---- asynchronous import / export ------------------------------------------ */

void ld_patch_media_poll(void)
{
  int r, want;
  switch (media_state) {
    case PM_SOURCES:
      r = vibe_media_sources(textbuf, (int)sizeof textbuf - 1);
      if (r == VIBE_MEDIA_PENDING) return;
      if (r < 0) { media_state = PM_IDLE; return; }
      textbuf[r > 0 ? r : 0] = 0;
      if (!ld_parse_sources()) { media_state = PM_IDLE; return; }
      ld_build_path(src_key, LD_PATCH_MEDIA_FOLDER, folder, (int)sizeof folder);
      ncand = 0; cand_i = 0; cand_wrap = 0; list_skip = 0;
      best_valid = 0; best_index = 0; best_mtime = 0;
      media_state = PM_LIST;
      return;

    case PM_LIST:
      r = vibe_media_list(folder, list_skip, textbuf, (int)sizeof textbuf - 1);
      if (r == VIBE_MEDIA_PENDING) return;
      if (r < 0) { media_state = PM_IDLE; return; }   /* folder gone */
      textbuf[r > 0 ? r : 0] = 0;
      {
        int lines = ld_parse_list();
        list_skip += lines;
        /* A full page may mean more entries: fetch the next page on a later
         * poll.  One list call per poll keeps draw time bounded. */
        if (r >= (int)sizeof textbuf - 1 && lines > 0 && list_skip < 512) return;
      }
      cand_i = 0;
      media_state = ncand > 0 ? PM_STAT : PM_IDLE;
      return;

    case PM_STAT:
      if (cand_i >= ncand) {
        if (best_valid) { read_pos = 0; media_state = PM_READ; }
        else media_state = PM_IDLE;
        return;
      }
      ld_build_path(folder, cand[cand_i], cand_path, (int)sizeof cand_path);
      {
        uint64_t sz = 0;
        int64_t mt = 0;
        r = vibe_media_stat(cand_path, &sz, &mt);
        if (r == VIBE_MEDIA_PENDING) return;
        if (r == 1 && sz == (uint64_t)LD_PATCH_TOTAL &&
            (!best_valid || mt > best_mtime ||
             (mt == best_mtime && cand_i >= best_index))) {
          ld_copy_path(best_path, cand_path, (int)sizeof best_path);
          best_valid = 1; best_mtime = mt; best_index = cand_i;
        }
      }
      cand_i++;
      return;

    case PM_READ:
      want = LD_PATCH_TOTAL - read_pos;
      if (want > LD_PATCH_CHUNK) want = LD_PATCH_CHUNK;
      if (want <= 0) { media_state = PM_IDLE; return; }
      r = vibe_media_read(best_path, (uint64_t)read_pos, blob + read_pos, want);
      if (r == VIBE_MEDIA_PENDING) return;
      if (r <= 0) { media_state = PM_IDLE; return; }   /* file gone / short */
      read_pos += r;
      if (read_pos >= LD_PATCH_TOTAL) {
        if (ld_blob_valid()) {
          memcpy(g_ld_patches, blob + LD_PATCH_HDR, (size_t)LD_PATCH_PAYLOAD);
          ld_patch_publish();
        }
        media_state = PM_IDLE;
      }
      return;

    case PM_CREATE: {
      char p[VIBE_MEDIA_PATH];
      r = vibe_media_create(LD_PATCH_MEDIA_NAME, p, (int)sizeof p);
      if (r <= 0) { media_state = PM_IDLE; return; }
      export_handle = r;
      export_off = 0;
      ld_copy_path(export_path, p, (int)sizeof export_path);
      media_state = PM_APPEND;
      return;
    }

    case PM_APPEND:
      if (export_off >= LD_PATCH_TOTAL) { media_state = PM_CLOSE; return; }
      want = LD_PATCH_TOTAL - export_off;
      if (want > LD_PATCH_CHUNK) want = LD_PATCH_CHUNK;
      r = vibe_media_append(export_handle, blob + export_off, want);
      if (r == VIBE_MEDIA_PENDING) return;            /* offer the same bytes again */
      if (r < 0) { vibe_media_close(export_handle, 0); media_state = PM_IDLE; return; }
      export_off += want;
      return;

    case PM_CLOSE:
      vibe_media_close(export_handle, 1);
      media_state = PM_IDLE;
      return;

    default:
      media_state = PM_IDLE;
      return;
  }
}

void ld_patch_media_export(void)
{
  if (ld_is_exporting()) return;
  ld_blob_build();                 /* a snapshot: edits after this stay in RAM */
  media_state = PM_CREATE;
}

int ld_patch_media_busy(void)
{
  return media_state != PM_IDLE;
}

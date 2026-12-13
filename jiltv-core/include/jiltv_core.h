/*
 * jiltv-core C ABI. Copyright 2026 JilTV (https://jiltv.app), Apache-2.0;
 * keep the attribution in NOTICE.
 * Pointers are borrowed for the call only, except JiltvEmoteIndex handles
 * (release with jiltv_emote_index_free).
 */
#ifndef JILTV_CORE_H
#define JILTV_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JILTV_CORE_ABI_VERSION 1u

uint32_t jiltv_core_abi_version(void);

/* ---- IRC ---------------------------------------------------------------- */

#define JILTV_OK 0
#define JILTV_ERR_CAPACITY 1
#define JILTV_ERR_INVALID (-1)

typedef struct JiltvSpan {
    uint32_t start;
    uint32_t len;
} JiltvSpan;

typedef struct JiltvIrcTag {
    JiltvSpan key;
    JiltvSpan value; /* still escaped */
    uint8_t has_value; /* 0: "key" without '=' */
} JiltvIrcTag;

typedef struct JiltvIrcLine {
    JiltvSpan prefix;  /* keeps its ':' */
    JiltvSpan command;
    uint32_t tag_count;   /* may exceed tag_cap */
    uint32_t param_count; /* may exceed param_cap */
} JiltvIrcLine;

/* Same result as libcommuni's IrcMessageData::fromData, without copying. */
int32_t jiltv_irc_scan(const uint8_t *data, size_t len, JiltvIrcLine *out,
                       JiltvIrcTag *tags, uint32_t tag_cap, JiltvSpan *params,
                       uint32_t param_cap);

/* ---- Emotes --------------------------------------------------------------- */

typedef struct JiltvEmoteIndex JiltvEmoteIndex;

/* Name i = names[offsets[i] .. offsets[i + 1]], id i. Immutable, thread-safe. */
JiltvEmoteIndex *jiltv_emote_index_new(const uint16_t *names,
                                       const uint32_t *offsets, size_t count);
void jiltv_emote_index_free(JiltvEmoteIndex *index);

int64_t jiltv_emote_index_find(const JiltvEmoteIndex *index,
                               const uint16_t *name, size_t len);

/* First hit across indices in order; *which gets its position. */
int64_t jiltv_emote_index_find_first(const JiltvEmoteIndex *const *indices,
                                     size_t count, const uint16_t *name,
                                     size_t len, uint32_t *which);

size_t jiltv_emote_index_len(const JiltvEmoteIndex *index);
size_t jiltv_emote_index_memory(const JiltvEmoteIndex *index);

#ifdef __cplusplus
}  // extern "C"
#endif

#endif  // JILTV_CORE_H

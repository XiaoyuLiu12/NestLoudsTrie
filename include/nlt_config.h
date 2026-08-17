#ifndef NLT_CONFIG_H
#define NLT_CONFIG_H

#include "utils.h"
#include "nlt_types.h"
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NLT_OPT_SEARCH_DELIM_FORWARD = (1 << 1),
    NLT_OPT_CUT_FRAG_ON_PUNCT = (1 << 2),
    NLT_OPT_USE_DAWG_STR_POOL = (1 << 3)
} t_nlt_opt_flags;

typedef struct nlt_config t_nlt_config;
struct nlt_config {
    t_int32 nestLevel;
    t_int32 nestScale;

    t_int32 maxFragLen;
    t_int32 minFragLen;

    t_int32 minLinkStrLen;
    t_int32 corestrCompressLevel;

    /* Suffix-array matching and bestZip length matching are intentionally
     * unsupported in this C port. Non-zero values are rejected at build time. */
    t_int32 saFragMinFreq;
    t_int32 bzMinLen;

    t_uint32 flags;
    t_uint8 bestDelimBits[32];

    char tmpDir[256];
    t_int32 tmpLevel;

    t_bool isInputSorted;
    t_bool useMixedCoreLink;
    t_bool enableQueueCompression;
    t_bool speedupNestTrieBuild;
    t_bool fastLabel;

    t_uint8 debugLevel;

    t_uint8 commonPrefix[256];
    t_size commonPrefixLen;

    t_uint8 *isHiFreqFrag;
    t_size isHiFreqFragSize;
    t_size isHiFreqFragCap;
};

t_nlt_config *nlt_config_create(t_void);
t_void nlt_config_destroy(t_nlt_config *config);
t_void nlt_config_init_from_env(t_nlt_config *config);
t_void nlt_config_set_best_delims(t_nlt_config *config, char *delims);
t_int32 nlt_config_set_common_prefix(t_nlt_config *config, const t_void *prefix, t_size len);

static inline
t_bool nlt_config_is_delimiter(t_nlt_config *config, t_uint8 ch) {
    return (config->bestDelimBits[ch / 8] >> (ch % 8)) & 1;
}

t_int32 nlt_config_alloc_hi_freq_frag(t_nlt_config *config, t_size size);

static inline
t_void nlt_config_set_hi_freq(t_nlt_config *config, t_size seq_id) {
    if (config->isHiFreqFrag && seq_id < config->isHiFreqFragSize)
        config->isHiFreqFrag[seq_id / 8] |= (t_uint8)(1 << (seq_id % 8));
}

static inline
t_bool nlt_config_is_hi_freq(t_nlt_config *config, t_size seq_id) {
    if (!config->isHiFreqFrag || seq_id >= config->isHiFreqFragSize)
        return 0;
    return (config->isHiFreqFrag[seq_id / 8] >> (seq_id % 8)) & 1;
}

static inline
t_int32 nlt_config_push_hi_freq(t_nlt_config *config, t_bool val) {
    if (!config) return -1;
    t_size seq_id = config->isHiFreqFragSize;
    t_size byte_idx = seq_id / 8;
    t_size new_byte_count = byte_idx + 1;

    if (new_byte_count > config->isHiFreqFragCap) {
        t_size new_cap = config->isHiFreqFragCap ? config->isHiFreqFragCap * 2 : 8;
        if (new_cap < new_byte_count) new_cap = new_byte_count;
        t_uint8 *nb = (t_uint8 *)realloc(config->isHiFreqFrag, new_cap);
        if (!nb) return -1;
        if (new_cap > config->isHiFreqFragCap)
            memset(nb + config->isHiFreqFragCap, 0, new_cap - config->isHiFreqFragCap);
        config->isHiFreqFrag = nb;
        config->isHiFreqFragCap = new_cap;
    }

    if (val)
        config->isHiFreqFrag[byte_idx] |= (t_uint8)(1 << (seq_id % 8));
    else
        config->isHiFreqFrag[byte_idx] &= (t_uint8)~(1 << (seq_id % 8));
    config->isHiFreqFragSize++;
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif /* NLT_CONFIG_H */

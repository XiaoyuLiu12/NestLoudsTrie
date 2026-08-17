/**
 * @file nlt_fullkv_store.h
 * @brief Public C ABI for a NestLoudsTrie-backed full key/value store.
 *
 * The caller provides strictly bytewise-sorted, duplicate-free keys and raw
 * value bytes. The implementation stores keys in a compressed NestLoudsTrie
 * and values in a contiguous value pool addressed by trie dictionary rank.
 */

#ifndef NLT_FULLKV_STORE_H
#define NLT_FULLKV_STORE_H

#include "nlt_api_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NLT_FULLKV_NIL NLT_API_NIL

typedef struct nlt_fullkv_store nlt_fullkv_store_t;
typedef struct nlt_fullkv_iter nlt_fullkv_iter_t;

typedef struct nlt_fullkv_entry {
    const uint8_t *key;
    size_t key_len;
    const uint8_t *value;
    size_t value_len;
} nlt_fullkv_entry_t;

typedef struct nlt_fullkv_result {
    int found;
    size_t state;
    size_t dict_rank;
    const uint8_t *value;
    size_t value_len;
} nlt_fullkv_result_t;

typedef struct nlt_fullkv_build_options {
    int is_input_sorted;
    int fast_label;

    int nest_level;
    int nest_scale;
    int min_frag_len;
    int max_frag_len;
    int min_link_str_len;
    int corestr_compress_level;

    int sa_frag_min_freq;
    int bz_min_len;
    int speedup_nest_trie_build;
} nlt_fullkv_build_options_t;

void nlt_fullkv_build_options_init(nlt_fullkv_build_options_t *options);

nlt_fullkv_store_t *nlt_fullkv_store_create(int fast_label);
void nlt_fullkv_store_destroy(nlt_fullkv_store_t *store);
void nlt_fullkv_store_clear(nlt_fullkv_store_t *store);

nlt_status_t nlt_fullkv_store_build(
    nlt_fullkv_store_t *store,
    const nlt_fullkv_entry_t *entries,
    size_t count,
    const nlt_fullkv_build_options_t *options);

nlt_status_t nlt_fullkv_store_get(
    nlt_fullkv_store_t *store,
    const uint8_t *key,
    size_t key_len,
    nlt_fullkv_result_t *out);

nlt_status_t nlt_fullkv_store_lower_bound(
    nlt_fullkv_store_t *store,
    const uint8_t *key,
    size_t key_len,
    nlt_fullkv_result_t *out);

size_t nlt_fullkv_store_size(const nlt_fullkv_store_t *store);
int nlt_fullkv_store_empty(const nlt_fullkv_store_t *store);
size_t nlt_fullkv_store_max_key_len(const nlt_fullkv_store_t *store);
size_t nlt_fullkv_store_value_pool_size(const nlt_fullkv_store_t *store);

nlt_status_t nlt_fullkv_store_value_at(
    nlt_fullkv_store_t *store,
    size_t dict_rank,
    const uint8_t **out_value,
    size_t *out_len);

nlt_fullkv_iter_t *nlt_fullkv_iter_create(nlt_fullkv_store_t *store);
void nlt_fullkv_iter_destroy(nlt_fullkv_iter_t *iter);

nlt_status_t nlt_fullkv_iter_seek_to_first(nlt_fullkv_iter_t *iter);
nlt_status_t nlt_fullkv_iter_seek_to_last(nlt_fullkv_iter_t *iter);
nlt_status_t nlt_fullkv_iter_seek(
    nlt_fullkv_iter_t *iter,
    const uint8_t *key,
    size_t key_len);
nlt_status_t nlt_fullkv_iter_next(nlt_fullkv_iter_t *iter);
nlt_status_t nlt_fullkv_iter_prev(nlt_fullkv_iter_t *iter);

int nlt_fullkv_iter_valid(const nlt_fullkv_iter_t *iter);
size_t nlt_fullkv_iter_rank(const nlt_fullkv_iter_t *iter);
nlt_status_t nlt_fullkv_iter_value(
    const nlt_fullkv_iter_t *iter,
    const uint8_t **out_value,
    size_t *out_len);
nlt_status_t nlt_fullkv_iter_key(
    const nlt_fullkv_iter_t *iter,
    uint8_t *buf,
    size_t cap,
    size_t *out_len);

nlt_status_t nlt_fullkv_store_serialize(
    nlt_fullkv_store_t *store,
    FILE *fp,
    uint64_t *bytes_written);

nlt_status_t nlt_fullkv_store_deserialize(
    nlt_fullkv_store_t *store,
    FILE *fp,
    uint64_t *bytes_read);

#ifdef __cplusplus
}
#endif

#endif /* NLT_FULLKV_STORE_H */

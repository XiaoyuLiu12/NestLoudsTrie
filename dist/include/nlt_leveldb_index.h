/**
 * @file nlt_leveldb_index.h
 * @brief Public C ABI for a NestLoudsTrie-backed LevelDB index.
 *
 * The caller provides strictly bytewise-sorted, duplicate-free index keys and
 * their SSTable block handles. The implementation stores the keys in a
 * compressed NestLoudsTrie and maps each trie dictionary rank to the matching
 * block handle.
 *
 * This header intentionally does not expose nlt_trie.h or other internal
 * structures. LevelDB integration code must use the same order-preserving key
 * encoding for build, lookup, lower_bound, and iterator seek.
 */

#ifndef NLT_LEVELDB_INDEX_H
#define NLT_LEVELDB_INDEX_H

#include "nlt_api_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NLT_LEVELDB_NIL NLT_API_NIL

typedef struct nlt_leveldb_index nlt_leveldb_index_t;
typedef struct nlt_leveldb_iter nlt_leveldb_iter_t;

typedef struct nlt_block_handle {
    uint64_t offset;
    uint64_t size;
} nlt_block_handle_t;

typedef struct nlt_index_entry {
    const uint8_t *key;
    size_t key_len;
    nlt_block_handle_t block;
} nlt_index_entry_t;

typedef struct nlt_lookup_result {
    int found;
    size_t state;
    size_t dict_rank;
    nlt_block_handle_t block;
} nlt_lookup_result_t;

typedef struct nlt_leveldb_build_options {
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
} nlt_leveldb_build_options_t;

void nlt_leveldb_build_options_init(nlt_leveldb_build_options_t *options);

nlt_leveldb_index_t *nlt_leveldb_index_create(int fast_label);
void nlt_leveldb_index_destroy(nlt_leveldb_index_t *index);
void nlt_leveldb_index_clear(nlt_leveldb_index_t *index);

/*
 * Build an index over strictly bytewise-sorted, duplicate-free index keys.
 *
 * For LevelDB, callers must pass key bytes whose bytewise order is identical
 * to the order used for LevelDB lookup. If raw InternalKey bytes are not
 * bytewise comparable for the selected comparator, the LevelDB adapter must
 * pass an order-preserving encoded index key instead. Key bytes are
 * length-delimited and may contain embedded zero bytes.
 */
nlt_status_t nlt_leveldb_index_build(
    nlt_leveldb_index_t *index,
    const nlt_index_entry_t *entries,
    size_t count,
    const nlt_leveldb_build_options_t *options);

nlt_status_t nlt_leveldb_index_get(
    nlt_leveldb_index_t *index,
    const uint8_t *key,
    size_t key_len,
    nlt_lookup_result_t *out);

nlt_status_t nlt_leveldb_index_lower_bound(
    nlt_leveldb_index_t *index,
    const uint8_t *key,
    size_t key_len,
    nlt_lookup_result_t *out);

size_t nlt_leveldb_index_size(const nlt_leveldb_index_t *index);
int nlt_leveldb_index_empty(const nlt_leveldb_index_t *index);

nlt_leveldb_iter_t *nlt_leveldb_iter_create(nlt_leveldb_index_t *index);
void nlt_leveldb_iter_destroy(nlt_leveldb_iter_t *iter);

nlt_status_t nlt_leveldb_iter_seek_to_first(nlt_leveldb_iter_t *iter);
nlt_status_t nlt_leveldb_iter_seek_to_last(nlt_leveldb_iter_t *iter);
nlt_status_t nlt_leveldb_iter_seek(
    nlt_leveldb_iter_t *iter,
    const uint8_t *key,
    size_t key_len);
nlt_status_t nlt_leveldb_iter_next(nlt_leveldb_iter_t *iter);
nlt_status_t nlt_leveldb_iter_prev(nlt_leveldb_iter_t *iter);

int nlt_leveldb_iter_valid(const nlt_leveldb_iter_t *iter);
size_t nlt_leveldb_iter_rank(const nlt_leveldb_iter_t *iter);
nlt_block_handle_t nlt_leveldb_iter_block(const nlt_leveldb_iter_t *iter);

nlt_status_t nlt_leveldb_index_serialize(
    nlt_leveldb_index_t *index,
    FILE *fp,
    uint64_t *bytes_written);

nlt_status_t nlt_leveldb_index_deserialize(
    nlt_leveldb_index_t *index,
    FILE *fp,
    uint64_t *bytes_read);

#ifdef __cplusplus
}
#endif

#endif /* NLT_LEVELDB_INDEX_H */

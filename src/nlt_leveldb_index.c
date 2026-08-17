#include "nlt_leveldb_index.h"

#include "nlt_trie.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct nlt_leveldb_index {
    t_nlt_trie *trie;
    nlt_block_handle_t *blocks;
    size_t count;
    int fast_label;
};

struct nlt_leveldb_iter {
    nlt_leveldb_index_t *index;
    size_t state;
    size_t dict_rank;
};

static const uint8_t k_nlt_leveldb_magic[8] = {
    'N', 'L', 'T', 'L', 'D', 'B', '1', 0
};

static nlt_status_t nlt_status_from_internal(int rc)
{
    switch (rc) {
    case NLT_OK:
        return NLT_STATUS_OK;
    case NLT_ERR_UNSUPPORTED:
        return NLT_STATUS_UNSUPPORTED;
    case NLT_ERR_OOM:
        return NLT_STATUS_NOMEM;
    case NLT_ERR_INVALID:
        return NLT_STATUS_INVALID_ARGUMENT;
    case NLT_ERR:
    default:
        return NLT_STATUS_ERROR;
    }
}

static void nlt_lookup_result_reset(nlt_lookup_result_t *out)
{
    if (!out) return;
    out->found = 0;
    out->state = NLT_LEVELDB_NIL;
    out->dict_rank = NLT_LEVELDB_NIL;
    out->block.offset = 0;
    out->block.size = 0;
}

static int nlt_leveldb_index_ready(const nlt_leveldb_index_t *index)
{
    return index && index->trie && index->blocks && index->count > 0;
}

static int nlt_bytewise_compare(const uint8_t *a, size_t alen,
                                const uint8_t *b, size_t blen)
{
    size_t min_len = alen < blen ? alen : blen;
    if (min_len != 0) {
        int cmp = memcmp(a, b, min_len);
        if (cmp != 0)
            return cmp;
    }
    if (alen < blen)
        return -1;
    if (alen > blen)
        return 1;
    return 0;
}

static nlt_status_t nlt_validate_leveldb_entries(
    const nlt_index_entry_t *entries,
    size_t count)
{
    if (!entries || count == 0)
        return NLT_STATUS_INVALID_ARGUMENT;

    for (size_t i = 0; i < count; ++i) {
        if (!entries[i].key && entries[i].key_len != 0)
            return NLT_STATUS_INVALID_ARGUMENT;
        if (i > 0) {
            int cmp = nlt_bytewise_compare(entries[i - 1].key,
                                           entries[i - 1].key_len,
                                           entries[i].key,
                                           entries[i].key_len);
            if (cmp >= 0)
                return NLT_STATUS_INVALID_ARGUMENT;
        }
    }

    return NLT_STATUS_OK;
}

static nlt_status_t nlt_leveldb_block_at(nlt_leveldb_index_t *index,
                                         size_t dict_rank,
                                         nlt_block_handle_t *out)
{
    if (!index || !out || dict_rank >= index->count)
        return NLT_STATUS_INVALID_ARGUMENT;
    *out = index->blocks[dict_rank];
    return NLT_STATUS_OK;
}

static nlt_status_t nlt_leveldb_fill_result(nlt_leveldb_index_t *index,
                                            size_t state,
                                            size_t dict_rank,
                                            int exact,
                                            nlt_lookup_result_t *out)
{
    nlt_lookup_result_reset(out);
    if (!index || !out)
        return NLT_STATUS_INVALID_ARGUMENT;
    if (state == NLT_NIL_STATE || dict_rank == NLT_NIL_STATE)
        return NLT_STATUS_OK;
    if (dict_rank >= index->count)
        return NLT_STATUS_CORRUPTION;

    out->found = exact ? 1 : 0;
    out->state = state;
    out->dict_rank = dict_rank;
    out->block = index->blocks[dict_rank];
    return NLT_STATUS_OK;
}

static nlt_status_t nlt_leveldb_iter_set_state(nlt_leveldb_iter_t *iter,
                                               size_t state)
{
    if (!iter || !iter->index)
        return NLT_STATUS_INVALID_ARGUMENT;
    iter->state = NLT_LEVELDB_NIL;
    iter->dict_rank = NLT_LEVELDB_NIL;
    if (state == NLT_NIL_STATE)
        return NLT_STATUS_OK;

    size_t rank = nlt_trie_state_to_dict_rank(iter->index->trie, state);
    if (rank == NLT_NIL_STATE || rank >= iter->index->count)
        return NLT_STATUS_CORRUPTION;
    iter->state = state;
    iter->dict_rank = rank;
    return NLT_STATUS_OK;
}

static nlt_status_t nlt_write_exact(FILE *fp, const void *data, size_t len)
{
    if (len == 0) return NLT_STATUS_OK;
    if (!fp || !data) return NLT_STATUS_INVALID_ARGUMENT;
    return fwrite(data, 1, len, fp) == len ? NLT_STATUS_OK
                                           : NLT_STATUS_ERROR;
}

static nlt_status_t nlt_read_exact(FILE *fp, void *data, size_t len)
{
    if (len == 0) return NLT_STATUS_OK;
    if (!fp || !data) return NLT_STATUS_INVALID_ARGUMENT;
    return fread(data, 1, len, fp) == len ? NLT_STATUS_OK
                                          : NLT_STATUS_CORRUPTION;
}

static nlt_status_t nlt_write_u32_le(FILE *fp, uint32_t v)
{
    uint8_t b[4];
    b[0] = (uint8_t)(v);
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
    return nlt_write_exact(fp, b, sizeof(b));
}

static nlt_status_t nlt_read_u32_le(FILE *fp, uint32_t *out)
{
    uint8_t b[4];
    nlt_status_t st = nlt_read_exact(fp, b, sizeof(b));
    if (st != NLT_STATUS_OK) return st;
    *out = ((uint32_t)b[0]) |
           ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) |
           ((uint32_t)b[3] << 24);
    return NLT_STATUS_OK;
}

static nlt_status_t nlt_write_u64_le(FILE *fp, uint64_t v)
{
    uint8_t b[8];
    for (size_t i = 0; i < sizeof(b); ++i)
        b[i] = (uint8_t)(v >> (i * 8));
    return nlt_write_exact(fp, b, sizeof(b));
}

static nlt_status_t nlt_read_u64_le(FILE *fp, uint64_t *out)
{
    uint8_t b[8];
    nlt_status_t st = nlt_read_exact(fp, b, sizeof(b));
    if (st != NLT_STATUS_OK) return st;
    *out = 0;
    for (size_t i = 0; i < sizeof(b); ++i)
        *out |= ((uint64_t)b[i]) << (i * 8);
    return NLT_STATUS_OK;
}

static nlt_status_t nlt_add_u64(uint64_t *total, uint64_t n)
{
    if (UINT64_MAX - *total < n)
        return NLT_STATUS_ERROR;
    *total += n;
    return NLT_STATUS_OK;
}

static nlt_status_t nlt_copy_file(FILE *dst, FILE *src, uint64_t *copied)
{
    uint8_t buf[8192];
    uint64_t total = 0;
    while (1) {
        size_t n = fread(buf, 1, sizeof(buf), src);
        if (n > 0) {
            if (fwrite(buf, 1, n, dst) != n)
                return NLT_STATUS_ERROR;
            if (nlt_add_u64(&total, (uint64_t)n) != NLT_STATUS_OK)
                return NLT_STATUS_ERROR;
        }
        if (n < sizeof(buf)) {
            if (ferror(src))
                return NLT_STATUS_ERROR;
            break;
        }
    }
    if (copied) *copied = total;
    return NLT_STATUS_OK;
}

static nlt_status_t nlt_copy_exact_bytes(FILE *dst, FILE *src, uint64_t bytes)
{
    uint8_t buf[8192];
    while (bytes > 0) {
        size_t chunk = bytes < sizeof(buf) ? (size_t)bytes : sizeof(buf);
        nlt_status_t st = nlt_read_exact(src, buf, chunk);
        if (st != NLT_STATUS_OK)
            return st;
        st = nlt_write_exact(dst, buf, chunk);
        if (st != NLT_STATUS_OK)
            return st;
        bytes -= chunk;
    }
    return NLT_STATUS_OK;
}

void nlt_leveldb_build_options_init(nlt_leveldb_build_options_t *options)
{
    if (!options) return;
    memset(options, 0, sizeof(*options));
    t_nlt_config *config = nlt_config_create();
    if (config) {
        options->is_input_sorted = config->isInputSorted ? 1 : 0;
        options->fast_label = config->fastLabel ? 1 : 0;
        options->nest_level = config->nestLevel;
        options->nest_scale = config->nestScale;
        options->min_frag_len = config->minFragLen;
        options->max_frag_len = config->maxFragLen;
        options->min_link_str_len = config->minLinkStrLen;
        options->corestr_compress_level = config->corestrCompressLevel;
        options->sa_frag_min_freq = config->saFragMinFreq;
        options->bz_min_len = config->bzMinLen;
        options->speedup_nest_trie_build =
            config->speedupNestTrieBuild ? 1 : 0;
        nlt_config_destroy(config);
        return;
    }

    options->nest_level = 4;
    options->nest_scale = 8;
    options->min_frag_len = 8;
    options->max_frag_len = 512;
    options->min_link_str_len = 3;
    options->corestr_compress_level = 1;
}

static nlt_status_t nlt_options_to_config(
    const nlt_leveldb_build_options_t *options,
    t_nlt_config **out)
{
    if (!options || !out)
        return NLT_STATUS_INVALID_ARGUMENT;

    t_nlt_config *config = nlt_config_create();
    if (!config)
        return NLT_STATUS_NOMEM;

    config->isInputSorted = options->is_input_sorted ? 1 : 0;
    config->fastLabel = options->fast_label ? 1 : 0;
    config->nestLevel = options->nest_level;
    config->nestScale = options->nest_scale;
    config->minFragLen = options->min_frag_len;
    config->maxFragLen = options->max_frag_len;
    config->minLinkStrLen = options->min_link_str_len;
    config->corestrCompressLevel = options->corestr_compress_level;
    config->saFragMinFreq = options->sa_frag_min_freq;
    config->bzMinLen = options->bz_min_len;
    config->speedupNestTrieBuild =
        options->speedup_nest_trie_build ? 1 : 0;

    memset(config->bestDelimBits, 0, sizeof(config->bestDelimBits));
    config->flags &= ~(t_uint32)(NLT_OPT_SEARCH_DELIM_FORWARD |
                                 NLT_OPT_CUT_FRAG_ON_PUNCT);

    *out = config;
    return NLT_STATUS_OK;
}

nlt_leveldb_index_t *nlt_leveldb_index_create(int fast_label)
{
    nlt_leveldb_index_t *index =
        (nlt_leveldb_index_t *)calloc(1, sizeof(nlt_leveldb_index_t));
    if (!index)
        return NULL;
    index->trie = nlt_trie_create(fast_label ? 1 : 0);
    if (!index->trie) {
        free(index);
        return NULL;
    }
    index->fast_label = fast_label ? 1 : 0;
    return index;
}

void nlt_leveldb_index_clear(nlt_leveldb_index_t *index)
{
    if (!index) return;
    if (index->trie)
        nlt_trie_clear(index->trie);
    free(index->blocks);
    index->blocks = NULL;
    index->count = 0;
}

void nlt_leveldb_index_destroy(nlt_leveldb_index_t *index)
{
    if (!index) return;
    nlt_trie_destroy(index->trie);
    free(index->blocks);
    free(index);
}

nlt_status_t nlt_leveldb_index_build(
    nlt_leveldb_index_t *index,
    const nlt_index_entry_t *entries,
    size_t count,
    const nlt_leveldb_build_options_t *options)
{
    if (!index || !index->trie || !entries || !options || count == 0)
        return NLT_STATUS_INVALID_ARGUMENT;
    if (!options->is_input_sorted)
        return NLT_STATUS_INVALID_ARGUMENT;
    if (count > SIZE_MAX / sizeof(nlt_block_handle_t))
        return NLT_STATUS_NOMEM;

    nlt_status_t st = nlt_validate_leveldb_entries(entries, count);
    if (st != NLT_STATUS_OK)
        return st;

    t_uint8 **keys = (t_uint8 **)calloc(count, sizeof(t_uint8 *));
    t_size *lens = (t_size *)calloc(count, sizeof(t_size));
    nlt_block_handle_t *blocks =
        (nlt_block_handle_t *)malloc(count * sizeof(nlt_block_handle_t));
    if (!keys || !lens || !blocks) {
        free(keys);
        free(lens);
        free(blocks);
        return NLT_STATUS_NOMEM;
    }

    for (size_t i = 0; i < count; ++i) {
        keys[i] = (t_uint8 *)entries[i].key;
        lens[i] = (t_size)entries[i].key_len;
        blocks[i] = entries[i].block;
    }

    t_nlt_config *config = NULL;
    st = nlt_options_to_config(options, &config);
    if (st != NLT_STATUS_OK) {
        free(keys);
        free(lens);
        free(blocks);
        return st;
    }

    nlt_leveldb_index_clear(index);
    int rc = nlt_trie_build_patricia(index->trie, keys, lens, (t_size)count,
                                     config, NULL);
    nlt_config_destroy(config);
    free(keys);
    free(lens);
    if (rc != NLT_OK) {
        free(blocks);
        nlt_leveldb_index_clear(index);
        return nlt_status_from_internal(rc);
    }

    if (!index->trie->m_is_term ||
        rs_max_rank1(index->trie->m_is_term) != (t_size)count) {
        free(blocks);
        nlt_leveldb_index_clear(index);
        return NLT_STATUS_CORRUPTION;
    }

    index->blocks = blocks;
    index->count = count;
    index->fast_label = index->trie->m_use_fast_label ? 1 : 0;
    return NLT_STATUS_OK;
}

nlt_status_t nlt_leveldb_index_get(
    nlt_leveldb_index_t *index,
    const uint8_t *key,
    size_t key_len,
    nlt_lookup_result_t *out)
{
    nlt_lookup_result_reset(out);
    if (!nlt_leveldb_index_ready(index) || !out || (!key && key_len != 0))
        return NLT_STATUS_INVALID_ARGUMENT;

    t_size state = NLT_NIL_STATE;
    t_size dict_rank = NLT_NIL_STATE;
    int rc = nlt_trie_exact_match(index->trie, key, (t_size)key_len,
                                  &state, NULL, &dict_rank);
    if (rc < 0)
        return nlt_status_from_internal(rc);
    if (rc == 0)
        return NLT_STATUS_OK;
    return nlt_leveldb_fill_result(index, state, dict_rank, 1, out);
}

nlt_status_t nlt_leveldb_index_lower_bound(
    nlt_leveldb_index_t *index,
    const uint8_t *key,
    size_t key_len,
    nlt_lookup_result_t *out)
{
    nlt_lookup_result_reset(out);
    if (!nlt_leveldb_index_ready(index) || !out || (!key && key_len != 0))
        return NLT_STATUS_INVALID_ARGUMENT;

    t_size state = NLT_NIL_STATE;
    t_size dict_rank = NLT_NIL_STATE;
    t_bool found = 0;
    int rc = nlt_trie_lower_bound(index->trie, key, (t_size)key_len,
                                  &state, NULL, &dict_rank, &found);
    if (rc != NLT_OK)
        return nlt_status_from_internal(rc);
    return nlt_leveldb_fill_result(index, state, dict_rank, found, out);
}

size_t nlt_leveldb_index_size(const nlt_leveldb_index_t *index)
{
    return index ? index->count : 0;
}

int nlt_leveldb_index_empty(const nlt_leveldb_index_t *index)
{
    return !index || index->count == 0;
}

nlt_leveldb_iter_t *nlt_leveldb_iter_create(nlt_leveldb_index_t *index)
{
    if (!index)
        return NULL;
    nlt_leveldb_iter_t *iter =
        (nlt_leveldb_iter_t *)calloc(1, sizeof(nlt_leveldb_iter_t));
    if (!iter)
        return NULL;
    iter->index = index;
    iter->state = NLT_LEVELDB_NIL;
    iter->dict_rank = NLT_LEVELDB_NIL;
    return iter;
}

void nlt_leveldb_iter_destroy(nlt_leveldb_iter_t *iter)
{
    free(iter);
}

nlt_status_t nlt_leveldb_iter_seek_to_first(nlt_leveldb_iter_t *iter)
{
    if (!iter || !nlt_leveldb_index_ready(iter->index))
        return NLT_STATUS_INVALID_ARGUMENT;
    return nlt_leveldb_iter_set_state(iter,
                                      nlt_trie_state_begin(iter->index->trie));
}

nlt_status_t nlt_leveldb_iter_seek_to_last(nlt_leveldb_iter_t *iter)
{
    if (!iter || !nlt_leveldb_index_ready(iter->index))
        return NLT_STATUS_INVALID_ARGUMENT;
    return nlt_leveldb_iter_set_state(iter,
                                      nlt_trie_state_end(iter->index->trie));
}

nlt_status_t nlt_leveldb_iter_seek(
    nlt_leveldb_iter_t *iter,
    const uint8_t *key,
    size_t key_len)
{
    if (!iter || !nlt_leveldb_index_ready(iter->index) ||
        (!key && key_len != 0))
        return NLT_STATUS_INVALID_ARGUMENT;
    nlt_lookup_result_t result;
    nlt_status_t st = nlt_leveldb_index_lower_bound(iter->index, key, key_len,
                                                    &result);
    if (st != NLT_STATUS_OK)
        return st;
    return nlt_leveldb_iter_set_state(iter, result.state);
}

nlt_status_t nlt_leveldb_iter_next(nlt_leveldb_iter_t *iter)
{
    if (!iter || !nlt_leveldb_index_ready(iter->index))
        return NLT_STATUS_INVALID_ARGUMENT;
    if (!nlt_leveldb_iter_valid(iter))
        return NLT_STATUS_OK;
    return nlt_leveldb_iter_set_state(
        iter, nlt_trie_state_next(iter->index->trie, iter->state));
}

nlt_status_t nlt_leveldb_iter_prev(nlt_leveldb_iter_t *iter)
{
    if (!iter || !nlt_leveldb_index_ready(iter->index))
        return NLT_STATUS_INVALID_ARGUMENT;
    if (!nlt_leveldb_iter_valid(iter))
        return NLT_STATUS_OK;
    return nlt_leveldb_iter_set_state(
        iter, nlt_trie_state_prev(iter->index->trie, iter->state));
}

int nlt_leveldb_iter_valid(const nlt_leveldb_iter_t *iter)
{
    return iter && iter->state != NLT_LEVELDB_NIL &&
           iter->dict_rank != NLT_LEVELDB_NIL &&
           iter->index && iter->dict_rank < iter->index->count;
}

size_t nlt_leveldb_iter_rank(const nlt_leveldb_iter_t *iter)
{
    return nlt_leveldb_iter_valid(iter) ? iter->dict_rank : NLT_LEVELDB_NIL;
}

nlt_block_handle_t nlt_leveldb_iter_block(const nlt_leveldb_iter_t *iter)
{
    nlt_block_handle_t block = {0, 0};
    if (nlt_leveldb_iter_valid(iter))
        (void)nlt_leveldb_block_at(iter->index, iter->dict_rank, &block);
    return block;
}

nlt_status_t nlt_leveldb_index_serialize(
    nlt_leveldb_index_t *index,
    FILE *fp,
    uint64_t *bytes_written)
{
    if (bytes_written) *bytes_written = 0;
    if (!nlt_leveldb_index_ready(index) || !fp)
        return NLT_STATUS_INVALID_ARGUMENT;

    FILE *tmp = tmpfile();
    if (!tmp)
        return NLT_STATUS_ERROR;
    t_ssize trie_size = nlt_trie_serialize(index->trie, tmp);
    if (trie_size < 0) {
        fclose(tmp);
        return NLT_STATUS_ERROR;
    }
    rewind(tmp);

    const uint32_t version = 1;
    const uint32_t flags = 0;
    const uint64_t count = (uint64_t)index->count;
    const uint64_t trie_bytes = (uint64_t)trie_size;
    uint64_t total = 0;
    nlt_status_t st;

    st = nlt_write_exact(fp, k_nlt_leveldb_magic,
                         sizeof(k_nlt_leveldb_magic));
    if (st != NLT_STATUS_OK) goto done;
    st = nlt_add_u64(&total, sizeof(k_nlt_leveldb_magic));
    if (st != NLT_STATUS_OK) goto done;

    st = nlt_write_u32_le(fp, version);
    if (st != NLT_STATUS_OK) goto done;
    st = nlt_add_u64(&total, sizeof(uint32_t));
    if (st != NLT_STATUS_OK) goto done;

    st = nlt_write_u32_le(fp, flags);
    if (st != NLT_STATUS_OK) goto done;
    st = nlt_add_u64(&total, sizeof(uint32_t));
    if (st != NLT_STATUS_OK) goto done;

    st = nlt_write_u64_le(fp, count);
    if (st != NLT_STATUS_OK) goto done;
    st = nlt_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) goto done;

    st = nlt_write_u64_le(fp, trie_bytes);
    if (st != NLT_STATUS_OK) goto done;
    st = nlt_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) goto done;

    uint64_t copied = 0;
    st = nlt_copy_file(fp, tmp, &copied);
    if (st != NLT_STATUS_OK) goto done;
    if (copied != trie_bytes) {
        st = NLT_STATUS_ERROR;
        goto done;
    }
    st = nlt_add_u64(&total, copied);
    if (st != NLT_STATUS_OK) goto done;

    for (size_t i = 0; i < index->count; ++i) {
        st = nlt_write_u64_le(fp, index->blocks[i].offset);
        if (st != NLT_STATUS_OK) goto done;
        st = nlt_write_u64_le(fp, index->blocks[i].size);
        if (st != NLT_STATUS_OK) goto done;
        st = nlt_add_u64(&total, sizeof(uint64_t) * 2);
        if (st != NLT_STATUS_OK) goto done;
    }

    if (bytes_written) *bytes_written = total;
    st = NLT_STATUS_OK;

done:
    fclose(tmp);
    return st;
}

nlt_status_t nlt_leveldb_index_deserialize(
    nlt_leveldb_index_t *index,
    FILE *fp,
    uint64_t *bytes_read)
{
    if (bytes_read) *bytes_read = 0;
    if (!index || !fp)
        return NLT_STATUS_INVALID_ARGUMENT;

    uint8_t magic[8];
    uint32_t version = 0;
    uint32_t flags = 0;
    uint64_t count64 = 0;
    uint64_t trie_bytes = 0;
    uint64_t total = 0;
    nlt_status_t st;

    st = nlt_read_exact(fp, magic, sizeof(magic));
    if (st != NLT_STATUS_OK)
        return st;
    if (memcmp(magic, k_nlt_leveldb_magic, sizeof(magic)) != 0)
        return NLT_STATUS_CORRUPTION;
    st = nlt_add_u64(&total, sizeof(magic));
    if (st != NLT_STATUS_OK) return st;

    st = nlt_read_u32_le(fp, &version);
    if (st != NLT_STATUS_OK) return st;
    st = nlt_add_u64(&total, sizeof(uint32_t));
    if (st != NLT_STATUS_OK) return st;
    if (version != 1)
        return NLT_STATUS_UNSUPPORTED;

    st = nlt_read_u32_le(fp, &flags);
    if (st != NLT_STATUS_OK) return st;
    st = nlt_add_u64(&total, sizeof(uint32_t));
    if (st != NLT_STATUS_OK) return st;
    if (flags != 0)
        return NLT_STATUS_UNSUPPORTED;

    st = nlt_read_u64_le(fp, &count64);
    if (st != NLT_STATUS_OK) return st;
    st = nlt_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) return st;

    st = nlt_read_u64_le(fp, &trie_bytes);
    if (st != NLT_STATUS_OK) return st;
    st = nlt_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) return st;

    if (count64 == 0 || count64 > (uint64_t)SIZE_MAX)
        return NLT_STATUS_CORRUPTION;
    if (count64 > (uint64_t)(SIZE_MAX / sizeof(nlt_block_handle_t)))
        return NLT_STATUS_CORRUPTION;

    FILE *tmp = tmpfile();
    if (!tmp)
        return NLT_STATUS_ERROR;
    st = nlt_copy_exact_bytes(tmp, fp, trie_bytes);
    if (st != NLT_STATUS_OK) {
        fclose(tmp);
        return st;
    }
    st = nlt_add_u64(&total, trie_bytes);
    if (st != NLT_STATUS_OK) {
        fclose(tmp);
        return st;
    }
    rewind(tmp);

    nlt_leveldb_index_clear(index);
    nlt_trie_destroy(index->trie);
    index->trie = nlt_trie_create(0);
    if (!index->trie) {
        fclose(tmp);
        return NLT_STATUS_NOMEM;
    }

    t_ssize trie_read = nlt_trie_deserialize(index->trie, tmp);
    fclose(tmp);
    if (trie_read < 0 || (uint64_t)trie_read != trie_bytes) {
        nlt_leveldb_index_clear(index);
        return NLT_STATUS_CORRUPTION;
    }
    index->fast_label = index->trie->m_use_fast_label ? 1 : 0;

    size_t count = (size_t)count64;
    nlt_block_handle_t *blocks =
        (nlt_block_handle_t *)malloc(count * sizeof(nlt_block_handle_t));
    if (!blocks) {
        nlt_leveldb_index_clear(index);
        return NLT_STATUS_NOMEM;
    }

    for (size_t i = 0; i < count; ++i) {
        st = nlt_read_u64_le(fp, &blocks[i].offset);
        if (st != NLT_STATUS_OK) {
            free(blocks);
            nlt_leveldb_index_clear(index);
            return st;
        }
        st = nlt_read_u64_le(fp, &blocks[i].size);
        if (st != NLT_STATUS_OK) {
            free(blocks);
            nlt_leveldb_index_clear(index);
            return st;
        }
        st = nlt_add_u64(&total, sizeof(uint64_t) * 2);
        if (st != NLT_STATUS_OK) {
            free(blocks);
            nlt_leveldb_index_clear(index);
            return st;
        }
    }

    if (!index->trie->m_is_term ||
        rs_max_rank1(index->trie->m_is_term) != (t_size)count) {
        free(blocks);
        nlt_leveldb_index_clear(index);
        return NLT_STATUS_CORRUPTION;
    }

    index->blocks = blocks;
    index->count = count;
    if (bytes_read) *bytes_read = total;
    return NLT_STATUS_OK;
}

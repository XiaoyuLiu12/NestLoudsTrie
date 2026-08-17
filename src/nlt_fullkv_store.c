#include "nlt_fullkv_store.h"

#include "nlt_trie.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct nlt_fullkv_store {
    t_nlt_trie *trie;
    uint64_t *value_offsets;
    uint8_t *value_pool;
    size_t value_pool_size;
    size_t count;
    int fast_label;
};

struct nlt_fullkv_iter {
    nlt_fullkv_store_t *store;
    size_t state;
    size_t dict_rank;
};

static const uint8_t k_nlt_fullkv_magic[8] = {
    'N', 'L', 'T', 'F', 'K', 'V', '1', 0
};

static nlt_status_t fullkv_status_from_internal(int rc)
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

static void fullkv_result_reset(nlt_fullkv_result_t *out)
{
    if (!out) return;
    out->found = 0;
    out->state = NLT_FULLKV_NIL;
    out->dict_rank = NLT_FULLKV_NIL;
    out->value = NULL;
    out->value_len = 0;
}

static int fullkv_store_ready(const nlt_fullkv_store_t *store)
{
    return store && store->trie && store->value_offsets &&
           store->count > 0 &&
           (store->value_pool || store->value_pool_size == 0);
}

static int fullkv_bytewise_compare(const uint8_t *a, size_t alen,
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

static nlt_status_t fullkv_validate_entries(
    const nlt_fullkv_entry_t *entries,
    size_t count,
    uint64_t *out_value_bytes)
{
    if (!entries || count == 0 || !out_value_bytes)
        return NLT_STATUS_INVALID_ARGUMENT;

    uint64_t total = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!entries[i].key && entries[i].key_len != 0)
            return NLT_STATUS_INVALID_ARGUMENT;
        if (!entries[i].value && entries[i].value_len != 0)
            return NLT_STATUS_INVALID_ARGUMENT;
        if (UINT64_MAX - total < (uint64_t)entries[i].value_len)
            return NLT_STATUS_ERROR;
        total += (uint64_t)entries[i].value_len;
        if (i > 0 &&
            fullkv_bytewise_compare(entries[i - 1].key,
                                    entries[i - 1].key_len,
                                    entries[i].key,
                                    entries[i].key_len) >= 0) {
            return NLT_STATUS_INVALID_ARGUMENT;
        }
    }

    *out_value_bytes = total;
    return NLT_STATUS_OK;
}

static nlt_status_t fullkv_write_exact(FILE *fp, const void *data, size_t len)
{
    if (len == 0) return NLT_STATUS_OK;
    if (!fp || !data) return NLT_STATUS_INVALID_ARGUMENT;
    return fwrite(data, 1, len, fp) == len ? NLT_STATUS_OK
                                           : NLT_STATUS_ERROR;
}

static nlt_status_t fullkv_read_exact(FILE *fp, void *data, size_t len)
{
    if (len == 0) return NLT_STATUS_OK;
    if (!fp || !data) return NLT_STATUS_INVALID_ARGUMENT;
    return fread(data, 1, len, fp) == len ? NLT_STATUS_OK
                                          : NLT_STATUS_CORRUPTION;
}

static nlt_status_t fullkv_write_u32_le(FILE *fp, uint32_t v)
{
    uint8_t b[4];
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
    return fullkv_write_exact(fp, b, sizeof(b));
}

static nlt_status_t fullkv_read_u32_le(FILE *fp, uint32_t *out)
{
    uint8_t b[4];
    nlt_status_t st = fullkv_read_exact(fp, b, sizeof(b));
    if (st != NLT_STATUS_OK) return st;
    *out = ((uint32_t)b[0]) |
           ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) |
           ((uint32_t)b[3] << 24);
    return NLT_STATUS_OK;
}

static nlt_status_t fullkv_write_u64_le(FILE *fp, uint64_t v)
{
    uint8_t b[8];
    for (size_t i = 0; i < sizeof(b); ++i)
        b[i] = (uint8_t)(v >> (i * 8));
    return fullkv_write_exact(fp, b, sizeof(b));
}

static nlt_status_t fullkv_read_u64_le(FILE *fp, uint64_t *out)
{
    uint8_t b[8];
    nlt_status_t st = fullkv_read_exact(fp, b, sizeof(b));
    if (st != NLT_STATUS_OK) return st;
    *out = 0;
    for (size_t i = 0; i < sizeof(b); ++i)
        *out |= ((uint64_t)b[i]) << (i * 8);
    return NLT_STATUS_OK;
}

static nlt_status_t fullkv_add_u64(uint64_t *total, uint64_t n)
{
    if (UINT64_MAX - *total < n)
        return NLT_STATUS_ERROR;
    *total += n;
    return NLT_STATUS_OK;
}

static nlt_status_t fullkv_copy_file(FILE *dst, FILE *src, uint64_t *copied)
{
    uint8_t buf[8192];
    uint64_t total = 0;
    while (1) {
        size_t n = fread(buf, 1, sizeof(buf), src);
        if (n > 0) {
            if (fwrite(buf, 1, n, dst) != n)
                return NLT_STATUS_ERROR;
            if (fullkv_add_u64(&total, (uint64_t)n) != NLT_STATUS_OK)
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

static nlt_status_t fullkv_copy_exact_bytes(FILE *dst, FILE *src,
                                            uint64_t bytes)
{
    uint8_t buf[8192];
    while (bytes > 0) {
        size_t chunk = bytes < sizeof(buf) ? (size_t)bytes : sizeof(buf);
        nlt_status_t st = fullkv_read_exact(src, buf, chunk);
        if (st != NLT_STATUS_OK)
            return st;
        st = fullkv_write_exact(dst, buf, chunk);
        if (st != NLT_STATUS_OK)
            return st;
        bytes -= chunk;
    }
    return NLT_STATUS_OK;
}

static nlt_status_t fullkv_options_to_config(
    const nlt_fullkv_build_options_t *options,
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

void nlt_fullkv_build_options_init(nlt_fullkv_build_options_t *options)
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

nlt_fullkv_store_t *nlt_fullkv_store_create(int fast_label)
{
    nlt_fullkv_store_t *store =
        (nlt_fullkv_store_t *)calloc(1, sizeof(nlt_fullkv_store_t));
    if (!store)
        return NULL;
    store->trie = nlt_trie_create(fast_label ? 1 : 0);
    if (!store->trie) {
        free(store);
        return NULL;
    }
    store->fast_label = fast_label ? 1 : 0;
    return store;
}

void nlt_fullkv_store_clear(nlt_fullkv_store_t *store)
{
    if (!store) return;
    if (store->trie)
        nlt_trie_clear(store->trie);
    free(store->value_offsets);
    free(store->value_pool);
    store->value_offsets = NULL;
    store->value_pool = NULL;
    store->value_pool_size = 0;
    store->count = 0;
}

void nlt_fullkv_store_destroy(nlt_fullkv_store_t *store)
{
    if (!store) return;
    nlt_trie_destroy(store->trie);
    free(store->value_offsets);
    free(store->value_pool);
    free(store);
}

nlt_status_t nlt_fullkv_store_build(
    nlt_fullkv_store_t *store,
    const nlt_fullkv_entry_t *entries,
    size_t count,
    const nlt_fullkv_build_options_t *options)
{
    if (!store || !entries || !options || count == 0)
        return NLT_STATUS_INVALID_ARGUMENT;
    if (!options->is_input_sorted)
        return NLT_STATUS_INVALID_ARGUMENT;
    if (count > (SIZE_MAX / sizeof(uint64_t)) - 1)
        return NLT_STATUS_NOMEM;

    uint64_t total_value_bytes = 0;
    nlt_status_t st = fullkv_validate_entries(entries, count,
                                              &total_value_bytes);
    if (st != NLT_STATUS_OK)
        return st;
    if (total_value_bytes > (uint64_t)SIZE_MAX)
        return NLT_STATUS_NOMEM;

    t_uint8 **keys = (t_uint8 **)calloc(count, sizeof(t_uint8 *));
    t_size *lens = (t_size *)calloc(count, sizeof(t_size));
    uint64_t *offsets =
        (uint64_t *)malloc((count + 1) * sizeof(uint64_t));
    uint8_t *pool = (uint8_t *)malloc((size_t)total_value_bytes ?
                                      (size_t)total_value_bytes : 1);
    if (!keys || !lens || !offsets || !pool) {
        free(keys);
        free(lens);
        free(offsets);
        free(pool);
        return NLT_STATUS_NOMEM;
    }

    uint64_t off = 0;
    for (size_t i = 0; i < count; ++i) {
        keys[i] = (t_uint8 *)entries[i].key;
        lens[i] = (t_size)entries[i].key_len;
        offsets[i] = off;
        if (entries[i].value_len != 0) {
            memcpy(pool + (size_t)off, entries[i].value,
                   entries[i].value_len);
            off += (uint64_t)entries[i].value_len;
        }
    }
    offsets[count] = off;

    t_nlt_config *config = NULL;
    st = fullkv_options_to_config(options, &config);
    if (st != NLT_STATUS_OK) {
        free(keys);
        free(lens);
        free(offsets);
        free(pool);
        return st;
    }

    t_nlt_trie *new_trie = nlt_trie_create(options->fast_label ? 1 : 0);
    if (!new_trie) {
        nlt_config_destroy(config);
        free(keys);
        free(lens);
        free(offsets);
        free(pool);
        return NLT_STATUS_NOMEM;
    }

    int rc = nlt_trie_build_patricia(new_trie, keys, lens, (t_size)count,
                                     config, NULL);
    nlt_config_destroy(config);
    free(keys);
    free(lens);
    if (rc != NLT_OK) {
        nlt_trie_destroy(new_trie);
        free(offsets);
        free(pool);
        return fullkv_status_from_internal(rc);
    }

    if (!new_trie->m_is_term ||
        rs_max_rank1(new_trie->m_is_term) != (t_size)count) {
        nlt_trie_destroy(new_trie);
        free(offsets);
        free(pool);
        return NLT_STATUS_CORRUPTION;
    }

    nlt_trie_destroy(store->trie);
    free(store->value_offsets);
    free(store->value_pool);
    store->trie = new_trie;
    store->value_offsets = offsets;
    store->value_pool = pool;
    store->value_pool_size = (size_t)total_value_bytes;
    store->count = count;
    store->fast_label = new_trie->m_use_fast_label ? 1 : 0;
    return NLT_STATUS_OK;
}

nlt_status_t nlt_fullkv_store_value_at(
    nlt_fullkv_store_t *store,
    size_t dict_rank,
    const uint8_t **out_value,
    size_t *out_len)
{
    if (!fullkv_store_ready(store) || !out_value || !out_len ||
        dict_rank >= store->count)
        return NLT_STATUS_INVALID_ARGUMENT;
    uint64_t beg = store->value_offsets[dict_rank];
    uint64_t end = store->value_offsets[dict_rank + 1];
    if (end < beg || end > (uint64_t)store->value_pool_size)
        return NLT_STATUS_CORRUPTION;
    *out_value = store->value_pool + (size_t)beg;
    *out_len = (size_t)(end - beg);
    return NLT_STATUS_OK;
}

static nlt_status_t fullkv_fill_result(nlt_fullkv_store_t *store,
                                       size_t state,
                                       size_t dict_rank,
                                       int exact,
                                       nlt_fullkv_result_t *out)
{
    fullkv_result_reset(out);
    if (!store || !out)
        return NLT_STATUS_INVALID_ARGUMENT;
    if (state == NLT_NIL_STATE || dict_rank == NLT_NIL_STATE)
        return NLT_STATUS_OK;
    if (dict_rank >= store->count)
        return NLT_STATUS_CORRUPTION;

    const uint8_t *value = NULL;
    size_t value_len = 0;
    nlt_status_t st = nlt_fullkv_store_value_at(store, dict_rank,
                                                &value, &value_len);
    if (st != NLT_STATUS_OK)
        return st;
    out->found = exact ? 1 : 0;
    out->state = state;
    out->dict_rank = dict_rank;
    out->value = value;
    out->value_len = value_len;
    return NLT_STATUS_OK;
}

nlt_status_t nlt_fullkv_store_get(
    nlt_fullkv_store_t *store,
    const uint8_t *key,
    size_t key_len,
    nlt_fullkv_result_t *out)
{
    fullkv_result_reset(out);
    if (!fullkv_store_ready(store) || !out || (!key && key_len != 0))
        return NLT_STATUS_INVALID_ARGUMENT;

    t_size state = NLT_NIL_STATE;
    t_size dict_rank = NLT_NIL_STATE;
    int rc = nlt_trie_exact_match(store->trie, key, (t_size)key_len,
                                  &state, NULL, &dict_rank);
    if (rc < 0)
        return fullkv_status_from_internal(rc);
    if (rc == 0)
        return NLT_STATUS_OK;
    return fullkv_fill_result(store, state, dict_rank, 1, out);
}

nlt_status_t nlt_fullkv_store_lower_bound(
    nlt_fullkv_store_t *store,
    const uint8_t *key,
    size_t key_len,
    nlt_fullkv_result_t *out)
{
    fullkv_result_reset(out);
    if (!fullkv_store_ready(store) || !out || (!key && key_len != 0))
        return NLT_STATUS_INVALID_ARGUMENT;

    t_size state = NLT_NIL_STATE;
    t_size dict_rank = NLT_NIL_STATE;
    t_bool found = 0;
    int rc = nlt_trie_lower_bound(store->trie, key, (t_size)key_len,
                                  &state, NULL, &dict_rank, &found);
    if (rc != NLT_OK)
        return fullkv_status_from_internal(rc);
    return fullkv_fill_result(store, state, dict_rank, found, out);
}

size_t nlt_fullkv_store_size(const nlt_fullkv_store_t *store)
{
    return store ? store->count : 0;
}

int nlt_fullkv_store_empty(const nlt_fullkv_store_t *store)
{
    return !store || store->count == 0;
}

size_t nlt_fullkv_store_max_key_len(const nlt_fullkv_store_t *store)
{
    return store && store->trie ? (size_t)store->trie->m_max_strlen : 0;
}

size_t nlt_fullkv_store_value_pool_size(const nlt_fullkv_store_t *store)
{
    return store ? store->value_pool_size : 0;
}

nlt_fullkv_iter_t *nlt_fullkv_iter_create(nlt_fullkv_store_t *store)
{
    if (!store)
        return NULL;
    nlt_fullkv_iter_t *iter =
        (nlt_fullkv_iter_t *)calloc(1, sizeof(nlt_fullkv_iter_t));
    if (!iter)
        return NULL;
    iter->store = store;
    iter->state = NLT_FULLKV_NIL;
    iter->dict_rank = NLT_FULLKV_NIL;
    return iter;
}

void nlt_fullkv_iter_destroy(nlt_fullkv_iter_t *iter)
{
    free(iter);
}

static nlt_status_t fullkv_iter_set_state(nlt_fullkv_iter_t *iter,
                                          size_t state)
{
    if (!iter || !iter->store)
        return NLT_STATUS_INVALID_ARGUMENT;
    iter->state = NLT_FULLKV_NIL;
    iter->dict_rank = NLT_FULLKV_NIL;
    if (state == NLT_NIL_STATE)
        return NLT_STATUS_OK;

    size_t rank = nlt_trie_state_to_dict_rank(iter->store->trie, state);
    if (rank == NLT_NIL_STATE || rank >= iter->store->count)
        return NLT_STATUS_CORRUPTION;
    iter->state = state;
    iter->dict_rank = rank;
    return NLT_STATUS_OK;
}

nlt_status_t nlt_fullkv_iter_seek_to_first(nlt_fullkv_iter_t *iter)
{
    if (!iter || !fullkv_store_ready(iter->store))
        return NLT_STATUS_INVALID_ARGUMENT;
    return fullkv_iter_set_state(iter,
                                 nlt_trie_state_begin(iter->store->trie));
}

nlt_status_t nlt_fullkv_iter_seek_to_last(nlt_fullkv_iter_t *iter)
{
    if (!iter || !fullkv_store_ready(iter->store))
        return NLT_STATUS_INVALID_ARGUMENT;
    return fullkv_iter_set_state(iter,
                                 nlt_trie_state_end(iter->store->trie));
}

nlt_status_t nlt_fullkv_iter_seek(
    nlt_fullkv_iter_t *iter,
    const uint8_t *key,
    size_t key_len)
{
    if (!iter || !fullkv_store_ready(iter->store) ||
        (!key && key_len != 0))
        return NLT_STATUS_INVALID_ARGUMENT;
    nlt_fullkv_result_t result;
    nlt_status_t st = nlt_fullkv_store_lower_bound(iter->store, key, key_len,
                                                   &result);
    if (st != NLT_STATUS_OK)
        return st;
    return fullkv_iter_set_state(iter, result.state);
}

nlt_status_t nlt_fullkv_iter_next(nlt_fullkv_iter_t *iter)
{
    if (!iter || !fullkv_store_ready(iter->store))
        return NLT_STATUS_INVALID_ARGUMENT;
    if (!nlt_fullkv_iter_valid(iter))
        return NLT_STATUS_OK;
    return fullkv_iter_set_state(
        iter, nlt_trie_state_next(iter->store->trie, iter->state));
}

nlt_status_t nlt_fullkv_iter_prev(nlt_fullkv_iter_t *iter)
{
    if (!iter || !fullkv_store_ready(iter->store))
        return NLT_STATUS_INVALID_ARGUMENT;
    if (!nlt_fullkv_iter_valid(iter))
        return NLT_STATUS_OK;
    return fullkv_iter_set_state(
        iter, nlt_trie_state_prev(iter->store->trie, iter->state));
}

int nlt_fullkv_iter_valid(const nlt_fullkv_iter_t *iter)
{
    return iter && iter->state != NLT_FULLKV_NIL &&
           iter->dict_rank != NLT_FULLKV_NIL &&
           iter->store && iter->dict_rank < iter->store->count;
}

size_t nlt_fullkv_iter_rank(const nlt_fullkv_iter_t *iter)
{
    return nlt_fullkv_iter_valid(iter) ? iter->dict_rank : NLT_FULLKV_NIL;
}

nlt_status_t nlt_fullkv_iter_value(
    const nlt_fullkv_iter_t *iter,
    const uint8_t **out_value,
    size_t *out_len)
{
    if (!nlt_fullkv_iter_valid(iter))
        return NLT_STATUS_INVALID_ARGUMENT;
    return nlt_fullkv_store_value_at(iter->store, iter->dict_rank,
                                     out_value, out_len);
}

nlt_status_t nlt_fullkv_iter_key(
    const nlt_fullkv_iter_t *iter,
    uint8_t *buf,
    size_t cap,
    size_t *out_len)
{
    if (!nlt_fullkv_iter_valid(iter) || !out_len)
        return NLT_STATUS_INVALID_ARGUMENT;
    size_t max_len = nlt_fullkv_store_max_key_len(iter->store);
    if (!buf || cap < max_len) {
        *out_len = max_len;
        return NLT_STATUS_BUFFER_TOO_SMALL;
    }
    t_int32 len = nlt_trie_restore_dawg_string(iter->store->trie,
                                               iter->state,
                                               buf, (t_size)cap);
    if (len < 0)
        return NLT_STATUS_CORRUPTION;
    *out_len = (size_t)len;
    return NLT_STATUS_OK;
}

nlt_status_t nlt_fullkv_store_serialize(
    nlt_fullkv_store_t *store,
    FILE *fp,
    uint64_t *bytes_written)
{
    if (bytes_written) *bytes_written = 0;
    if (!fullkv_store_ready(store) || !fp)
        return NLT_STATUS_INVALID_ARGUMENT;

    FILE *tmp = tmpfile();
    if (!tmp)
        return NLT_STATUS_ERROR;
    t_ssize trie_size = nlt_trie_serialize(store->trie, tmp);
    if (trie_size < 0) {
        fclose(tmp);
        return NLT_STATUS_ERROR;
    }
    rewind(tmp);

    const uint32_t version = 1;
    const uint32_t flags = 0;
    const uint64_t count = (uint64_t)store->count;
    const uint64_t trie_bytes = (uint64_t)trie_size;
    const uint64_t value_pool_bytes = (uint64_t)store->value_pool_size;
    uint64_t total = 0;
    nlt_status_t st;

    st = fullkv_write_exact(fp, k_nlt_fullkv_magic,
                            sizeof(k_nlt_fullkv_magic));
    if (st != NLT_STATUS_OK) goto done;
    st = fullkv_add_u64(&total, sizeof(k_nlt_fullkv_magic));
    if (st != NLT_STATUS_OK) goto done;

    st = fullkv_write_u32_le(fp, version);
    if (st != NLT_STATUS_OK) goto done;
    st = fullkv_add_u64(&total, sizeof(uint32_t));
    if (st != NLT_STATUS_OK) goto done;

    st = fullkv_write_u32_le(fp, flags);
    if (st != NLT_STATUS_OK) goto done;
    st = fullkv_add_u64(&total, sizeof(uint32_t));
    if (st != NLT_STATUS_OK) goto done;

    st = fullkv_write_u64_le(fp, count);
    if (st != NLT_STATUS_OK) goto done;
    st = fullkv_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) goto done;

    st = fullkv_write_u64_le(fp, trie_bytes);
    if (st != NLT_STATUS_OK) goto done;
    st = fullkv_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) goto done;

    st = fullkv_write_u64_le(fp, value_pool_bytes);
    if (st != NLT_STATUS_OK) goto done;
    st = fullkv_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) goto done;

    uint64_t copied = 0;
    st = fullkv_copy_file(fp, tmp, &copied);
    if (st != NLT_STATUS_OK) goto done;
    if (copied != trie_bytes) {
        st = NLT_STATUS_ERROR;
        goto done;
    }
    st = fullkv_add_u64(&total, copied);
    if (st != NLT_STATUS_OK) goto done;

    for (size_t i = 0; i <= store->count; ++i) {
        st = fullkv_write_u64_le(fp, store->value_offsets[i]);
        if (st != NLT_STATUS_OK) goto done;
        st = fullkv_add_u64(&total, sizeof(uint64_t));
        if (st != NLT_STATUS_OK) goto done;
    }

    st = fullkv_write_exact(fp, store->value_pool, store->value_pool_size);
    if (st != NLT_STATUS_OK) goto done;
    st = fullkv_add_u64(&total, (uint64_t)store->value_pool_size);
    if (st != NLT_STATUS_OK) goto done;

    if (bytes_written) *bytes_written = total;
    st = NLT_STATUS_OK;

done:
    fclose(tmp);
    return st;
}

nlt_status_t nlt_fullkv_store_deserialize(
    nlt_fullkv_store_t *store,
    FILE *fp,
    uint64_t *bytes_read)
{
    if (bytes_read) *bytes_read = 0;
    if (!store || !fp)
        return NLT_STATUS_INVALID_ARGUMENT;

    uint8_t magic[8];
    uint32_t version = 0;
    uint32_t flags = 0;
    uint64_t count64 = 0;
    uint64_t trie_bytes = 0;
    uint64_t value_pool_bytes = 0;
    uint64_t total = 0;
    nlt_status_t st;

    st = fullkv_read_exact(fp, magic, sizeof(magic));
    if (st != NLT_STATUS_OK)
        return st;
    if (memcmp(magic, k_nlt_fullkv_magic, sizeof(magic)) != 0)
        return NLT_STATUS_CORRUPTION;
    st = fullkv_add_u64(&total, sizeof(magic));
    if (st != NLT_STATUS_OK) return st;

    st = fullkv_read_u32_le(fp, &version);
    if (st != NLT_STATUS_OK) return st;
    st = fullkv_add_u64(&total, sizeof(uint32_t));
    if (st != NLT_STATUS_OK) return st;
    if (version != 1)
        return NLT_STATUS_UNSUPPORTED;

    st = fullkv_read_u32_le(fp, &flags);
    if (st != NLT_STATUS_OK) return st;
    st = fullkv_add_u64(&total, sizeof(uint32_t));
    if (st != NLT_STATUS_OK) return st;
    if (flags != 0)
        return NLT_STATUS_UNSUPPORTED;

    st = fullkv_read_u64_le(fp, &count64);
    if (st != NLT_STATUS_OK) return st;
    st = fullkv_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) return st;

    st = fullkv_read_u64_le(fp, &trie_bytes);
    if (st != NLT_STATUS_OK) return st;
    st = fullkv_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) return st;

    st = fullkv_read_u64_le(fp, &value_pool_bytes);
    if (st != NLT_STATUS_OK) return st;
    st = fullkv_add_u64(&total, sizeof(uint64_t));
    if (st != NLT_STATUS_OK) return st;

    if (count64 == 0 || count64 > (uint64_t)SIZE_MAX)
        return NLT_STATUS_CORRUPTION;
    if (count64 > (uint64_t)((SIZE_MAX / sizeof(uint64_t)) - 1))
        return NLT_STATUS_CORRUPTION;
    if (value_pool_bytes > (uint64_t)SIZE_MAX)
        return NLT_STATUS_CORRUPTION;

    FILE *tmp = tmpfile();
    if (!tmp)
        return NLT_STATUS_ERROR;
    st = fullkv_copy_exact_bytes(tmp, fp, trie_bytes);
    if (st != NLT_STATUS_OK) {
        fclose(tmp);
        return st;
    }
    st = fullkv_add_u64(&total, trie_bytes);
    if (st != NLT_STATUS_OK) {
        fclose(tmp);
        return st;
    }
    rewind(tmp);

    t_nlt_trie *new_trie = nlt_trie_create(0);
    if (!new_trie) {
        fclose(tmp);
        return NLT_STATUS_NOMEM;
    }
    t_ssize trie_read = nlt_trie_deserialize(new_trie, tmp);
    fclose(tmp);
    if (trie_read < 0 || (uint64_t)trie_read != trie_bytes) {
        nlt_trie_destroy(new_trie);
        return NLT_STATUS_CORRUPTION;
    }

    size_t count = (size_t)count64;
    uint64_t *offsets =
        (uint64_t *)malloc((count + 1) * sizeof(uint64_t));
    uint8_t *pool = (uint8_t *)malloc((size_t)value_pool_bytes ?
                                      (size_t)value_pool_bytes : 1);
    if (!offsets || !pool) {
        nlt_trie_destroy(new_trie);
        free(offsets);
        free(pool);
        return NLT_STATUS_NOMEM;
    }

    uint64_t prev = 0;
    for (size_t i = 0; i <= count; ++i) {
        st = fullkv_read_u64_le(fp, &offsets[i]);
        if (st != NLT_STATUS_OK) {
            nlt_trie_destroy(new_trie);
            free(offsets);
            free(pool);
            return st;
        }
        st = fullkv_add_u64(&total, sizeof(uint64_t));
        if (st != NLT_STATUS_OK) {
            nlt_trie_destroy(new_trie);
            free(offsets);
            free(pool);
            return st;
        }
        if ((i == 0 && offsets[i] != 0) ||
            (i > 0 && offsets[i] < prev) ||
            offsets[i] > value_pool_bytes) {
            nlt_trie_destroy(new_trie);
            free(offsets);
            free(pool);
            return NLT_STATUS_CORRUPTION;
        }
        prev = offsets[i];
    }
    if (offsets[count] != value_pool_bytes) {
        nlt_trie_destroy(new_trie);
        free(offsets);
        free(pool);
        return NLT_STATUS_CORRUPTION;
    }

    st = fullkv_read_exact(fp, pool, (size_t)value_pool_bytes);
    if (st != NLT_STATUS_OK) {
        nlt_trie_destroy(new_trie);
        free(offsets);
        free(pool);
        return st;
    }
    st = fullkv_add_u64(&total, value_pool_bytes);
    if (st != NLT_STATUS_OK) {
        nlt_trie_destroy(new_trie);
        free(offsets);
        free(pool);
        return st;
    }

    if (!new_trie->m_is_term ||
        rs_max_rank1(new_trie->m_is_term) != (t_size)count) {
        nlt_trie_destroy(new_trie);
        free(offsets);
        free(pool);
        return NLT_STATUS_CORRUPTION;
    }

    nlt_trie_destroy(store->trie);
    free(store->value_offsets);
    free(store->value_pool);
    store->trie = new_trie;
    store->value_offsets = offsets;
    store->value_pool = pool;
    store->value_pool_size = (size_t)value_pool_bytes;
    store->count = count;
    store->fast_label = new_trie->m_use_fast_label ? 1 : 0;
    if (bytes_read) *bytes_read = total;
    return NLT_STATUS_OK;
}

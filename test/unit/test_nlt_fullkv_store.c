#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nlt_fullkv_store.h"

typedef struct test_bytes {
    const uint8_t *data;
    size_t len;
} test_bytes_t;

static void die(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

static int bytes_cmp(const uint8_t *a, size_t alen,
                     const uint8_t *b, size_t blen)
{
    size_t min_len = alen < blen ? alen : blen;
    if (min_len != 0) {
        int cmp = memcmp(a, b, min_len);
        if (cmp != 0)
            return cmp;
    }
    if (alen < blen) return -1;
    if (alen > blen) return 1;
    return 0;
}

static size_t expected_lower_bound(const test_bytes_t *keys,
                                   size_t count,
                                   const uint8_t *query,
                                   size_t query_len)
{
    for (size_t i = 0; i < count; ++i) {
        if (bytes_cmp(keys[i].data, keys[i].len, query, query_len) >= 0)
            return i;
    }
    return NLT_FULLKV_NIL;
}

static int same_bytes(const uint8_t *a, size_t alen,
                      const uint8_t *b, size_t blen)
{
    return alen == blen && (alen == 0 || memcmp(a, b, alen) == 0);
}

static void make_options(nlt_fullkv_build_options_t *options)
{
    nlt_fullkv_build_options_init(options);
    options->nest_level = 4;
    options->min_frag_len = 4;
    options->max_frag_len = 64;
    options->min_link_str_len = 3;
    options->corestr_compress_level = 3;
    options->is_input_sorted = 1;
    options->fast_label = 0;
}

static nlt_fullkv_store_t *build_store(const test_bytes_t *keys,
                                       const test_bytes_t *values,
                                       size_t count)
{
    nlt_fullkv_build_options_t options;
    make_options(&options);

    nlt_fullkv_entry_t *entries =
        (nlt_fullkv_entry_t *)calloc(count, sizeof(nlt_fullkv_entry_t));
    if (!entries) die("entries oom");
    for (size_t i = 0; i < count; ++i) {
        entries[i].key = keys[i].data;
        entries[i].key_len = keys[i].len;
        entries[i].value = values[i].data;
        entries[i].value_len = values[i].len;
    }

    nlt_fullkv_store_t *store = nlt_fullkv_store_create(0);
    if (!store) die("store oom");
    if (nlt_fullkv_store_build(store, entries, count, &options) !=
        NLT_STATUS_OK)
        die("fullkv build failed");
    if (nlt_fullkv_store_size(store) != count)
        die("fullkv size mismatch");

    free(entries);
    return store;
}

static void check_result_value(const nlt_fullkv_result_t *out,
                               const test_bytes_t *values,
                               size_t rank)
{
    if (!out->found || out->dict_rank != rank)
        die("result rank mismatch");
    if (!same_bytes(out->value, out->value_len,
                    values[rank].data, values[rank].len))
        die("result value mismatch");
}

static void check_get(nlt_fullkv_store_t *store,
                      const test_bytes_t *keys,
                      const test_bytes_t *values,
                      size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        nlt_fullkv_result_t out;
        if (nlt_fullkv_store_get(store, keys[i].data, keys[i].len, &out) !=
            NLT_STATUS_OK)
            die("get returned error");
        check_result_value(&out, values, i);

        const uint8_t *value = NULL;
        size_t value_len = 0;
        if (nlt_fullkv_store_value_at(store, i, &value, &value_len) !=
            NLT_STATUS_OK)
            die("value_at returned error");
        if (!same_bytes(value, value_len, values[i].data, values[i].len))
            die("value_at mismatch");
    }

    static const uint8_t missing0[] = {0x00, 0x01, 0xff};
    nlt_fullkv_result_t out;
    if (nlt_fullkv_store_get(store, missing0, sizeof(missing0), &out) !=
        NLT_STATUS_OK)
        die("missing get error");
    if (out.found || out.dict_rank != NLT_FULLKV_NIL || out.value_len != 0)
        die("missing get mismatch");
}

static void check_lower_bound(nlt_fullkv_store_t *store,
                              const test_bytes_t *keys,
                              const test_bytes_t *values,
                              size_t count)
{
    static const uint8_t query0[] = {0};
    static const uint8_t query1[] = {0x00, 0x01, 0x00};
    static const uint8_t query2[] = {0x00, 0x01, 0xff};
    static const uint8_t query3[] = {'a', 0x00, 'b', 0x00};
    static const uint8_t query4[] = {'a', '\n', 0xff};
    static const uint8_t query5[] = {0xff, 0xff};
    const test_bytes_t queries[] = {
        {query0, 0},
        {query1, sizeof(query1)},
        {query2, sizeof(query2)},
        {query3, sizeof(query3)},
        {query4, sizeof(query4)},
        {query5, sizeof(query5)}
    };

    for (size_t i = 0; i < sizeof(queries) / sizeof(queries[0]); ++i) {
        nlt_fullkv_result_t out;
        if (nlt_fullkv_store_lower_bound(store, queries[i].data,
                                         queries[i].len, &out) !=
            NLT_STATUS_OK)
            die("lower_bound returned error");
        size_t expected = expected_lower_bound(keys, count,
                                               queries[i].data,
                                               queries[i].len);
        if (expected == NLT_FULLKV_NIL) {
            if (out.state != NLT_FULLKV_NIL ||
                out.dict_rank != NLT_FULLKV_NIL || out.value_len != 0)
                die("lower_bound end mismatch");
            continue;
        }
        if (out.dict_rank != expected)
            die("lower_bound rank mismatch");
        if (out.found !=
            (bytes_cmp(keys[expected].data, keys[expected].len,
                       queries[i].data, queries[i].len) == 0))
            die("lower_bound found mismatch");
        if (!same_bytes(out.value, out.value_len,
                        values[expected].data, values[expected].len))
            die("lower_bound value mismatch");
    }
}

static void check_iter(nlt_fullkv_store_t *store,
                       const test_bytes_t *keys,
                       const test_bytes_t *values,
                       size_t count)
{
    nlt_fullkv_iter_t *iter = nlt_fullkv_iter_create(store);
    if (!iter) die("iter oom");

    if (nlt_fullkv_iter_seek_to_first(iter) != NLT_STATUS_OK ||
        !nlt_fullkv_iter_valid(iter) ||
        nlt_fullkv_iter_rank(iter) != 0)
        die("iter first failed");

    size_t max_key = nlt_fullkv_store_max_key_len(store);
    if (max_key < 3)
        die("max key length mismatch");

    for (size_t i = 0; i < count; ++i) {
        const uint8_t *value = NULL;
        size_t value_len = 0;
        uint8_t key_buf[32];
        size_t key_len = 0;

        if (!nlt_fullkv_iter_valid(iter) ||
            nlt_fullkv_iter_rank(iter) != i)
            die("iter rank mismatch");
        if (nlt_fullkv_iter_value(iter, &value, &value_len) !=
            NLT_STATUS_OK)
            die("iter value error");
        if (!same_bytes(value, value_len, values[i].data, values[i].len))
            die("iter value mismatch");
        if (nlt_fullkv_iter_key(iter, key_buf, sizeof(key_buf), &key_len) !=
            NLT_STATUS_OK)
            die("iter key error");
        if (!same_bytes(key_buf, key_len, keys[i].data, keys[i].len)) {
            fprintf(stderr, "iter key mismatch rank=%zu got_len=%zu exp_len=%zu\n",
                    i, key_len, keys[i].len);
            fprintf(stderr, "got:");
            for (size_t j = 0; j < key_len; ++j)
                fprintf(stderr, " %02x", key_buf[j]);
            fprintf(stderr, "\nexp:");
            for (size_t j = 0; j < keys[i].len; ++j)
                fprintf(stderr, " %02x", keys[i].data[j]);
            fprintf(stderr, "\n");
            die("iter key mismatch");
        }

        size_t need = 0;
        if (nlt_fullkv_iter_key(iter, NULL, 0, &need) !=
            NLT_STATUS_BUFFER_TOO_SMALL)
            die("iter key small buffer should fail");
        if (need != max_key)
            die("iter key required length mismatch");

        if (i + 1 < count &&
            nlt_fullkv_iter_next(iter) != NLT_STATUS_OK)
            die("iter next error");
    }
    if (nlt_fullkv_iter_next(iter) != NLT_STATUS_OK ||
        nlt_fullkv_iter_valid(iter))
        die("iter end mismatch");

    if (nlt_fullkv_iter_seek_to_last(iter) != NLT_STATUS_OK ||
        !nlt_fullkv_iter_valid(iter) ||
        nlt_fullkv_iter_rank(iter) != count - 1)
        die("iter last failed");
    for (size_t i = count; i > 0; --i) {
        size_t rank = i - 1;
        if (!nlt_fullkv_iter_valid(iter) ||
            nlt_fullkv_iter_rank(iter) != rank)
            die("iter prev rank mismatch");
        if (rank > 0 &&
            nlt_fullkv_iter_prev(iter) != NLT_STATUS_OK)
            die("iter prev error");
    }
    if (nlt_fullkv_iter_prev(iter) != NLT_STATUS_OK ||
        nlt_fullkv_iter_valid(iter))
        die("iter begin mismatch");

    static const uint8_t seek_key[] = {0x00, 0x01, 0xff};
    size_t expected = expected_lower_bound(keys, count, seek_key,
                                           sizeof(seek_key));
    if (nlt_fullkv_iter_seek(iter, seek_key, sizeof(seek_key)) !=
        NLT_STATUS_OK)
        die("iter seek error");
    if (!nlt_fullkv_iter_valid(iter) ||
        nlt_fullkv_iter_rank(iter) != expected)
        die("iter seek mismatch");

    nlt_fullkv_iter_destroy(iter);
}

static unsigned char *read_file_to_memory(FILE *fp, long *size)
{
    if (fseek(fp, 0, SEEK_END) != 0)
        die("fseek end failed");
    long n = ftell(fp);
    if (n < 0)
        die("ftell failed");
    rewind(fp);

    unsigned char *buf = (unsigned char *)malloc((size_t)n);
    if (!buf) die("serialize buffer oom");
    if (fread(buf, 1, (size_t)n, fp) != (size_t)n)
        die("read serialized failed");
    *size = n;
    return buf;
}

static FILE *memory_to_file(const unsigned char *buf, long size)
{
    FILE *fp = tmpfile();
    if (!fp) die("tmpfile failed");
    if (size > 0 && fwrite(buf, 1, (size_t)size, fp) != (size_t)size)
        die("write tmpfile failed");
    rewind(fp);
    return fp;
}

static void write_u32_le(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static uint64_t read_u64_le_buf(const unsigned char *p)
{
    uint64_t v = 0;
    for (size_t i = 0; i < 8; ++i)
        v |= ((uint64_t)p[i]) << (i * 8);
    return v;
}

static void write_u64_le_buf(unsigned char *p, uint64_t v)
{
    for (size_t i = 0; i < 8; ++i)
        p[i] = (unsigned char)(v >> (i * 8));
}

static void check_corrupt_inputs(const unsigned char *buf, long size)
{
    if (size < 40)
        die("serialized fullkv too small");

    nlt_fullkv_store_t *loaded = nlt_fullkv_store_create(0);
    if (!loaded) die("corrupt loaded store oom");

    unsigned char *bad = (unsigned char *)malloc((size_t)size);
    if (!bad) die("bad buffer oom");

    memcpy(bad, buf, (size_t)size);
    bad[0] ^= 0xffu;
    FILE *fp = memory_to_file(bad, size);
    if (nlt_fullkv_store_deserialize(loaded, fp, NULL) !=
        NLT_STATUS_CORRUPTION)
        die("bad magic should be corruption");
    fclose(fp);

    memcpy(bad, buf, (size_t)size);
    write_u32_le(bad + 8, 2);
    fp = memory_to_file(bad, size);
    if (nlt_fullkv_store_deserialize(loaded, fp, NULL) !=
        NLT_STATUS_UNSUPPORTED)
        die("bad version should be unsupported");
    fclose(fp);

    fp = memory_to_file(buf, size - 1);
    if (nlt_fullkv_store_deserialize(loaded, fp, NULL) !=
        NLT_STATUS_CORRUPTION)
        die("truncated file should be corruption");
    fclose(fp);

    uint64_t trie_bytes = read_u64_le_buf(buf + 24);
    uint64_t offset_pos = 40 + trie_bytes;
    if (offset_pos + 8 <= (uint64_t)size) {
        memcpy(bad, buf, (size_t)size);
        write_u64_le_buf(bad + (size_t)offset_pos, 1);
        fp = memory_to_file(bad, size);
        if (nlt_fullkv_store_deserialize(loaded, fp, NULL) !=
            NLT_STATUS_CORRUPTION)
            die("bad offsets should be corruption");
        fclose(fp);
    }

    free(bad);
    nlt_fullkv_store_destroy(loaded);
}

static void check_serialize(nlt_fullkv_store_t *store,
                            const test_bytes_t *keys,
                            const test_bytes_t *values,
                            size_t count)
{
    FILE *fp = tmpfile();
    if (!fp) die("serialize tmpfile failed");
    uint64_t written = 0;
    if (nlt_fullkv_store_serialize(store, fp, &written) != NLT_STATUS_OK)
        die("serialize failed");
    if (written == 0)
        die("serialize byte count missing");
    rewind(fp);

    long size = 0;
    unsigned char *serialized = read_file_to_memory(fp, &size);
    if ((uint64_t)size != written)
        die("serialize byte count mismatch");

    FILE *loadfp = memory_to_file(serialized, size);
    nlt_fullkv_store_t *loaded = nlt_fullkv_store_create(0);
    if (!loaded) die("loaded store oom");
    uint64_t read = 0;
    if (nlt_fullkv_store_deserialize(loaded, loadfp, &read) !=
        NLT_STATUS_OK)
        die("deserialize failed");
    if (read != written)
        die("deserialize byte count mismatch");
    fclose(loadfp);

    check_get(loaded, keys, values, count);
    check_lower_bound(loaded, keys, values, count);
    check_iter(loaded, keys, values, count);
    check_corrupt_inputs(serialized, size);

    free(serialized);
    nlt_fullkv_store_destroy(loaded);
    fclose(fp);
}

static void check_invalid_build(void)
{
    static const uint8_t key_a[] = {'a', 0x00};
    static const uint8_t key_b[] = {'b', 0x00};
    static const uint8_t val[] = {'v'};

    nlt_fullkv_build_options_t options;
    make_options(&options);
    nlt_fullkv_store_t *store = nlt_fullkv_store_create(0);
    if (!store) die("invalid store oom");

    nlt_fullkv_entry_t one = {key_a, sizeof(key_a), val, sizeof(val)};
    options.is_input_sorted = 0;
    if (nlt_fullkv_store_build(store, &one, 1, &options) !=
        NLT_STATUS_INVALID_ARGUMENT)
        die("unsorted option should be rejected");
    if (!nlt_fullkv_store_empty(store))
        die("invalid option changed store");
    options.is_input_sorted = 1;

    nlt_fullkv_entry_t unsorted[] = {
        {key_b, sizeof(key_b), val, sizeof(val)},
        {key_a, sizeof(key_a), val, sizeof(val)}
    };
    if (nlt_fullkv_store_build(store, unsorted, 2, &options) !=
        NLT_STATUS_INVALID_ARGUMENT)
        die("actual unsorted should be rejected");

    nlt_fullkv_entry_t duplicate[] = {
        {key_a, sizeof(key_a), val, sizeof(val)},
        {key_a, sizeof(key_a), val, sizeof(val)}
    };
    if (nlt_fullkv_store_build(store, duplicate, 2, &options) !=
        NLT_STATUS_INVALID_ARGUMENT)
        die("duplicate should be rejected");

    nlt_fullkv_entry_t bad_key = {NULL, 1, val, sizeof(val)};
    if (nlt_fullkv_store_build(store, &bad_key, 1, &options) !=
        NLT_STATUS_INVALID_ARGUMENT)
        die("null non-empty key should be rejected");

    nlt_fullkv_entry_t bad_value = {key_a, sizeof(key_a), NULL, 1};
    if (nlt_fullkv_store_build(store, &bad_value, 1, &options) !=
        NLT_STATUS_INVALID_ARGUMENT)
        die("null non-empty value should be rejected");

    nlt_fullkv_store_destroy(store);
}

int main(void)
{
    static const uint8_t key0[] = {0x00, 0x01};
    static const uint8_t key1[] = {0x00, 0x01, 0x00};
    static const uint8_t key2[] = {0x00, 0x02};
    static const uint8_t key3[] = {'a', 0x00, 'b'};
    static const uint8_t key4[] = {'a', 0x00, 'c'};
    static const uint8_t key5[] = {'a', '\n', 0xff};
    static const uint8_t key6[] = {0xff, 0x00};
    static const uint8_t val0[] = {'v', '0'};
    static const uint8_t val1[] = {0x00, 0x01, 0x02, 0x00};
    static const uint8_t val3[] = {'x', 0x00, 'y'};
    static const uint8_t val4[] = "longer-value-4";
    static const uint8_t val5[] = {0xff, '\n', 0x00};
    static const uint8_t val6[] = {'l', 'a', 's', 't'};

    const test_bytes_t keys[] = {
        {key0, sizeof(key0)},
        {key1, sizeof(key1)},
        {key2, sizeof(key2)},
        {key3, sizeof(key3)},
        {key4, sizeof(key4)},
        {key5, sizeof(key5)},
        {key6, sizeof(key6)}
    };
    const test_bytes_t values[] = {
        {val0, sizeof(val0)},
        {val1, sizeof(val1)},
        {NULL, 0},
        {val3, sizeof(val3)},
        {val4, sizeof(val4) - 1},
        {val5, sizeof(val5)},
        {val6, sizeof(val6)}
    };
    const size_t count = sizeof(keys) / sizeof(keys[0]);

    nlt_fullkv_store_t *store = build_store(keys, values, count);
    if (nlt_fullkv_store_value_pool_size(store) == 0)
        die("value pool size missing");
    check_get(store, keys, values, count);
    check_lower_bound(store, keys, values, count);
    check_iter(store, keys, values, count);
    check_serialize(store, keys, values, count);
    check_invalid_build();

    nlt_fullkv_store_destroy(store);
    puts("ok");
    return 0;
}

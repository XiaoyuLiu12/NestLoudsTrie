#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nlt_leveldb_index.h"

static void die(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

static size_t slen(const char *s)
{
    return strlen(s);
}

static nlt_block_handle_t block_for_rank(size_t rank)
{
    nlt_block_handle_t block;
    block.offset = (uint64_t)(4096 * (rank + 1));
    block.size = (uint64_t)(512 + rank);
    return block;
}

static int same_block(nlt_block_handle_t a, nlt_block_handle_t b)
{
    return a.offset == b.offset && a.size == b.size;
}

static size_t expected_lower_bound(const char **keys, size_t count,
                                   const char *query)
{
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(keys[i], query) >= 0)
            return i;
    }
    return NLT_LEVELDB_NIL;
}

typedef struct test_key {
    const uint8_t *data;
    size_t len;
} test_key_t;

static int bytewise_compare(const uint8_t *a, size_t alen,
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

static size_t expected_lower_bound_bytes(const test_key_t *keys,
                                         size_t count,
                                         const uint8_t *query,
                                         size_t query_len)
{
    for (size_t i = 0; i < count; ++i) {
        if (bytewise_compare(keys[i].data, keys[i].len,
                             query, query_len) >= 0)
            return i;
    }
    return NLT_LEVELDB_NIL;
}

static void make_options(nlt_leveldb_build_options_t *options)
{
    nlt_leveldb_build_options_init(options);
    options->nest_level = 4;
    options->min_frag_len = 4;
    options->max_frag_len = 64;
    options->min_link_str_len = 3;
    options->corestr_compress_level = 3;
    options->is_input_sorted = 1;
    options->fast_label = 0;
}

static nlt_leveldb_index_t *build_index(const char **keys, size_t count)
{
    nlt_leveldb_build_options_t options;
    make_options(&options);

    nlt_index_entry_t *entries =
        (nlt_index_entry_t *)calloc(count, sizeof(nlt_index_entry_t));
    if (!entries) die("entries oom");
    for (size_t i = 0; i < count; ++i) {
        entries[i].key = (const uint8_t *)keys[i];
        entries[i].key_len = slen(keys[i]);
        entries[i].block = block_for_rank(i);
    }

    nlt_leveldb_index_t *index = nlt_leveldb_index_create(0);
    if (!index) die("index oom");
    if (nlt_leveldb_index_build(index, entries, count, &options) !=
        NLT_STATUS_OK)
        die("index build failed");
    if (nlt_leveldb_index_size(index) != count)
        die("index size mismatch");

    free(entries);
    return index;
}

static nlt_leveldb_index_t *build_binary_index(const test_key_t *keys,
                                               size_t count)
{
    nlt_leveldb_build_options_t options;
    make_options(&options);

    nlt_index_entry_t *entries =
        (nlt_index_entry_t *)calloc(count, sizeof(nlt_index_entry_t));
    if (!entries) die("binary entries oom");
    for (size_t i = 0; i < count; ++i) {
        entries[i].key = keys[i].data;
        entries[i].key_len = keys[i].len;
        entries[i].block = block_for_rank(i);
    }

    nlt_leveldb_index_t *index = nlt_leveldb_index_create(0);
    if (!index) die("binary index oom");
    if (nlt_leveldb_index_build(index, entries, count, &options) !=
        NLT_STATUS_OK)
        die("binary index build failed");
    if (nlt_leveldb_index_size(index) != count)
        die("binary index size mismatch");

    free(entries);
    return index;
}

static void check_get(nlt_leveldb_index_t *index,
                      const char **keys,
                      size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        nlt_lookup_result_t out;
        if (nlt_leveldb_index_get(index, (const uint8_t *)keys[i],
                                  slen(keys[i]), &out) != NLT_STATUS_OK)
            die("get returned error");
        if (!out.found || out.dict_rank != i)
            die("get rank mismatch");
        if (!same_block(out.block, block_for_rank(i)))
            die("get block mismatch");
    }

    const char *missing[] = {
        "svc:auth:metric:2028:9999",
        "svc:missing:metric:2028:3001",
        "svc:search:metric:2028:3009",
        "zzz"
    };
    for (size_t i = 0; i < sizeof(missing) / sizeof(missing[0]); ++i) {
        nlt_lookup_result_t out;
        if (nlt_leveldb_index_get(index, (const uint8_t *)missing[i],
                                  slen(missing[i]), &out) != NLT_STATUS_OK)
            die("missing get returned error");
        if (out.found || out.dict_rank != NLT_LEVELDB_NIL)
            die("missing get mismatch");
    }
}

static void check_lower_bound(nlt_leveldb_index_t *index,
                              const char **keys,
                              size_t count)
{
    const char *queries[] = {
        "",
        "svc:auth:metric:2028:3001",
        "svc:auth:metric:2028:3002",
        "svc:billing:metric:2028:3003",
        "svc:feed:metric:2028:3001",
        "svc:push:metric:2028:3003",
        "svc:search:metric:2028:3000",
        "svc:search:metric:2028:3009",
        "zzz"
    };

    for (size_t i = 0; i < sizeof(queries) / sizeof(queries[0]); ++i) {
        nlt_lookup_result_t out;
        if (nlt_leveldb_index_lower_bound(index,
                                          (const uint8_t *)queries[i],
                                          slen(queries[i]),
                                          &out) != NLT_STATUS_OK)
            die("lower_bound returned error");

        size_t expected = expected_lower_bound(keys, count, queries[i]);
        if (expected == NLT_LEVELDB_NIL) {
            if (out.state != NLT_LEVELDB_NIL ||
                out.dict_rank != NLT_LEVELDB_NIL)
                die("lower_bound end mismatch");
            continue;
        }

        if (out.dict_rank != expected ||
            !same_block(out.block, block_for_rank(expected)))
            die("lower_bound result mismatch");
        if (out.found != (strcmp(keys[expected], queries[i]) == 0))
            die("lower_bound found flag mismatch");
    }
}

static void check_binary_get(nlt_leveldb_index_t *index,
                             const test_key_t *keys,
                             size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        nlt_lookup_result_t out;
        if (nlt_leveldb_index_get(index, keys[i].data, keys[i].len, &out) !=
            NLT_STATUS_OK)
            die("binary get returned error");
        if (!out.found || out.dict_rank != i)
            die("binary get rank mismatch");
        if (!same_block(out.block, block_for_rank(i)))
            die("binary get block mismatch");
    }

    static const uint8_t missing0[] = {0x00, 0x01, 0xff};
    static const uint8_t missing1[] = {'a', 0x00, 'b', 0x00};
    static const uint8_t missing2[] = {0xff, 0xff};
    const test_key_t missing[] = {
        {missing0, sizeof(missing0)},
        {missing1, sizeof(missing1)},
        {missing2, sizeof(missing2)}
    };

    for (size_t i = 0; i < sizeof(missing) / sizeof(missing[0]); ++i) {
        nlt_lookup_result_t out;
        if (nlt_leveldb_index_get(index, missing[i].data, missing[i].len,
                                  &out) != NLT_STATUS_OK)
            die("binary missing get returned error");
        if (out.found || out.dict_rank != NLT_LEVELDB_NIL)
            die("binary missing get mismatch");
    }
}

static void check_binary_lower_bound(nlt_leveldb_index_t *index,
                                     const test_key_t *keys,
                                     size_t count)
{
    static const uint8_t query0[] = {0};
    static const uint8_t query1[] = {0x00, 0x01, 0x00};
    static const uint8_t query2[] = {0x00, 0x01, 0xff};
    static const uint8_t query3[] = {'a', 0x00, 'b', 0x00};
    static const uint8_t query4[] = {'a', 0x01};
    static const uint8_t query5[] = {'a', '\n', 0xff};
    static const uint8_t query6[] = {0xff, 0x00};
    static const uint8_t query7[] = {0xff, 0xff};
    const test_key_t queries[] = {
        {query0, 0},
        {query1, sizeof(query1)},
        {query2, sizeof(query2)},
        {query3, sizeof(query3)},
        {query4, sizeof(query4)},
        {query5, sizeof(query5)},
        {query6, sizeof(query6)},
        {query7, sizeof(query7)}
    };

    for (size_t i = 0; i < sizeof(queries) / sizeof(queries[0]); ++i) {
        nlt_lookup_result_t out;
        if (nlt_leveldb_index_lower_bound(index,
                                          queries[i].data,
                                          queries[i].len,
                                          &out) != NLT_STATUS_OK)
            die("binary lower_bound returned error");

        size_t expected = expected_lower_bound_bytes(keys, count,
                                                     queries[i].data,
                                                     queries[i].len);
        if (expected == NLT_LEVELDB_NIL) {
            if (out.state != NLT_LEVELDB_NIL ||
                out.dict_rank != NLT_LEVELDB_NIL)
                die("binary lower_bound end mismatch");
            continue;
        }

        if (out.dict_rank != expected ||
            !same_block(out.block, block_for_rank(expected))) {
            fprintf(stderr,
                    "binary lower_bound mismatch: query=%zu expected=%zu got=%zu found=%d\n",
                    i, expected, out.dict_rank, out.found);
            die("binary lower_bound result mismatch");
        }
        if (out.found !=
            (bytewise_compare(keys[expected].data, keys[expected].len,
                              queries[i].data, queries[i].len) == 0))
            die("binary lower_bound found flag mismatch");
    }
}

static void check_iter(nlt_leveldb_index_t *index, size_t count)
{
    nlt_leveldb_iter_t *iter = nlt_leveldb_iter_create(index);
    if (!iter) die("iter oom");

    if (nlt_leveldb_iter_seek_to_first(iter) != NLT_STATUS_OK ||
        !nlt_leveldb_iter_valid(iter) ||
        nlt_leveldb_iter_rank(iter) != 0)
        die("iter first failed");

    for (size_t i = 0; i < count; ++i) {
        if (!nlt_leveldb_iter_valid(iter) ||
            nlt_leveldb_iter_rank(iter) != i ||
            !same_block(nlt_leveldb_iter_block(iter), block_for_rank(i)))
            die("iter forward mismatch");
        if (i + 1 < count &&
            nlt_leveldb_iter_next(iter) != NLT_STATUS_OK)
            die("iter next error");
    }
    if (nlt_leveldb_iter_next(iter) != NLT_STATUS_OK ||
        nlt_leveldb_iter_valid(iter))
        die("iter forward end mismatch");

    if (nlt_leveldb_iter_seek_to_last(iter) != NLT_STATUS_OK ||
        !nlt_leveldb_iter_valid(iter) ||
        nlt_leveldb_iter_rank(iter) != count - 1)
        die("iter last failed");

    for (size_t i = count; i > 0; --i) {
        size_t rank = i - 1;
        if (!nlt_leveldb_iter_valid(iter) ||
            nlt_leveldb_iter_rank(iter) != rank ||
            !same_block(nlt_leveldb_iter_block(iter), block_for_rank(rank)))
            die("iter backward mismatch");
        if (rank > 0 &&
            nlt_leveldb_iter_prev(iter) != NLT_STATUS_OK)
            die("iter prev error");
    }
    if (nlt_leveldb_iter_prev(iter) != NLT_STATUS_OK ||
        nlt_leveldb_iter_valid(iter))
        die("iter backward end mismatch");

    if (nlt_leveldb_iter_seek(iter,
                              (const uint8_t *)"svc:push:metric:2028:3003",
                              slen("svc:push:metric:2028:3003")) !=
        NLT_STATUS_OK)
        die("iter seek error");
    if (!nlt_leveldb_iter_valid(iter) || nlt_leveldb_iter_rank(iter) != 8)
        die("iter seek mismatch");

    nlt_leveldb_iter_destroy(iter);
}

static void check_binary_iter(nlt_leveldb_index_t *index,
                              const test_key_t *keys,
                              size_t count)
{
    nlt_leveldb_iter_t *iter = nlt_leveldb_iter_create(index);
    if (!iter) die("binary iter oom");

    if (nlt_leveldb_iter_seek_to_first(iter) != NLT_STATUS_OK ||
        !nlt_leveldb_iter_valid(iter) ||
        nlt_leveldb_iter_rank(iter) != 0)
        die("binary iter first failed");

    for (size_t i = 0; i < count; ++i) {
        if (!nlt_leveldb_iter_valid(iter) ||
            nlt_leveldb_iter_rank(iter) != i ||
            !same_block(nlt_leveldb_iter_block(iter), block_for_rank(i)))
            die("binary iter forward mismatch");
        if (i + 1 < count &&
            nlt_leveldb_iter_next(iter) != NLT_STATUS_OK)
            die("binary iter next error");
    }
    if (nlt_leveldb_iter_next(iter) != NLT_STATUS_OK ||
        nlt_leveldb_iter_valid(iter))
        die("binary iter forward end mismatch");

    static const uint8_t seek_key[] = {'a', 0x00, 'b', 0x00};
    size_t expected = expected_lower_bound_bytes(keys, count,
                                                 seek_key, sizeof(seek_key));
    if (nlt_leveldb_iter_seek(iter, seek_key, sizeof(seek_key)) !=
        NLT_STATUS_OK)
        die("binary iter seek error");
    if (!nlt_leveldb_iter_valid(iter) ||
        nlt_leveldb_iter_rank(iter) != expected)
        die("binary iter seek mismatch");

    nlt_leveldb_iter_destroy(iter);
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
        die("read serialized file failed");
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

static void check_corrupt_inputs(const unsigned char *buf, long size)
{
    if (size < 16)
        die("serialized file too small");

    nlt_leveldb_index_t *loaded = nlt_leveldb_index_create(0);
    if (!loaded) die("loaded index oom");

    unsigned char *bad = (unsigned char *)malloc((size_t)size);
    if (!bad) die("bad buffer oom");
    memcpy(bad, buf, (size_t)size);
    bad[0] ^= 0xffu;
    FILE *fp = memory_to_file(bad, size);
    if (nlt_leveldb_index_deserialize(loaded, fp, NULL) !=
        NLT_STATUS_CORRUPTION)
        die("bad magic should be corruption");
    fclose(fp);

    memcpy(bad, buf, (size_t)size);
    write_u32_le(bad + 8, 2);
    fp = memory_to_file(bad, size);
    if (nlt_leveldb_index_deserialize(loaded, fp, NULL) !=
        NLT_STATUS_UNSUPPORTED)
        die("bad version should be unsupported");
    fclose(fp);

    fp = memory_to_file(buf, size - 1);
    if (nlt_leveldb_index_deserialize(loaded, fp, NULL) !=
        NLT_STATUS_CORRUPTION)
        die("truncated file should be corruption");
    fclose(fp);

    free(bad);
    nlt_leveldb_index_destroy(loaded);
}

static void check_serialize(nlt_leveldb_index_t *index,
                            const char **keys,
                            size_t count)
{
    FILE *fp = tmpfile();
    if (!fp) die("tmpfile failed");
    uint64_t written = 0;
    if (nlt_leveldb_index_serialize(index, fp, &written) != NLT_STATUS_OK)
        die("serialize failed");
    if (written == 0)
        die("serialize byte count missing");
    rewind(fp);

    long size = 0;
    unsigned char *serialized = read_file_to_memory(fp, &size);
    if ((uint64_t)size != written)
        die("serialize byte count mismatch");

    FILE *loadfp = memory_to_file(serialized, size);
    nlt_leveldb_index_t *loaded = nlt_leveldb_index_create(0);
    if (!loaded) die("loaded index oom");
    uint64_t read = 0;
    if (nlt_leveldb_index_deserialize(loaded, loadfp, &read) !=
        NLT_STATUS_OK)
        die("deserialize failed");
    if (read != written)
        die("deserialize byte count mismatch");
    fclose(loadfp);

    check_get(loaded, keys, count);
    check_lower_bound(loaded, keys, count);
    check_iter(loaded, count);
    check_corrupt_inputs(serialized, size);

    free(serialized);
    nlt_leveldb_index_destroy(loaded);
    fclose(fp);
}

static void check_binary_serialize(nlt_leveldb_index_t *index,
                                   const test_key_t *keys,
                                   size_t count)
{
    FILE *fp = tmpfile();
    if (!fp) die("binary tmpfile failed");
    uint64_t written = 0;
    if (nlt_leveldb_index_serialize(index, fp, &written) != NLT_STATUS_OK)
        die("binary serialize failed");
    if (written == 0)
        die("binary serialize byte count missing");
    rewind(fp);

    long size = 0;
    unsigned char *serialized = read_file_to_memory(fp, &size);
    if ((uint64_t)size != written)
        die("binary serialize byte count mismatch");

    FILE *loadfp = memory_to_file(serialized, size);
    nlt_leveldb_index_t *loaded = nlt_leveldb_index_create(0);
    if (!loaded) die("binary loaded index oom");
    uint64_t read = 0;
    if (nlt_leveldb_index_deserialize(loaded, loadfp, &read) !=
        NLT_STATUS_OK)
        die("binary deserialize failed");
    if (read != written)
        die("binary deserialize byte count mismatch");
    fclose(loadfp);

    check_binary_get(loaded, keys, count);
    check_binary_lower_bound(loaded, keys, count);
    check_binary_iter(loaded, keys, count);

    free(serialized);
    nlt_leveldb_index_destroy(loaded);
    fclose(fp);
}

static void check_invalid_build(const char **keys)
{
    nlt_leveldb_index_t *index = nlt_leveldb_index_create(0);
    if (!index) die("index oom");

    nlt_leveldb_build_options_t options;
    make_options(&options);
    nlt_index_entry_t entry;
    entry.key = (const uint8_t *)keys[0];
    entry.key_len = slen(keys[0]);
    entry.block = block_for_rank(0);

    options.is_input_sorted = 0;
    if (nlt_leveldb_index_build(index, &entry, 1, &options) !=
        NLT_STATUS_INVALID_ARGUMENT)
        die("unsorted config should be rejected");
    if (!nlt_leveldb_index_empty(index))
        die("invalid build changed index");

    options.is_input_sorted = 1;
    options.sa_frag_min_freq = 1;
    if (nlt_leveldb_index_build(index, &entry, 1, &options) !=
        NLT_STATUS_UNSUPPORTED)
        die("unsupported config should be rejected");

    nlt_leveldb_index_destroy(index);
}

static void check_invalid_binary_build(void)
{
    static const uint8_t key_a[] = {'a', 0x00};
    static const uint8_t key_b[] = {'b', 0x00};

    nlt_leveldb_build_options_t options;
    make_options(&options);

    nlt_leveldb_index_t *index = nlt_leveldb_index_create(0);
    if (!index) die("binary invalid index oom");

    nlt_index_entry_t unsorted[] = {
        {key_b, sizeof(key_b), {1, 1}},
        {key_a, sizeof(key_a), {2, 2}}
    };
    if (nlt_leveldb_index_build(index, unsorted,
                                sizeof(unsorted) / sizeof(unsorted[0]),
                                &options) != NLT_STATUS_INVALID_ARGUMENT)
        die("actual unsorted keys should be rejected");
    if (!nlt_leveldb_index_empty(index))
        die("actual unsorted build changed index");

    nlt_index_entry_t duplicate[] = {
        {key_a, sizeof(key_a), {1, 1}},
        {key_a, sizeof(key_a), {2, 2}}
    };
    if (nlt_leveldb_index_build(index, duplicate,
                                sizeof(duplicate) / sizeof(duplicate[0]),
                                &options) != NLT_STATUS_INVALID_ARGUMENT)
        die("duplicate keys should be rejected");
    if (!nlt_leveldb_index_empty(index))
        die("duplicate build changed index");

    nlt_index_entry_t bad_null = {NULL, 1, {1, 1}};
    if (nlt_leveldb_index_build(index, &bad_null, 1, &options) !=
        NLT_STATUS_INVALID_ARGUMENT)
        die("null non-empty key should be rejected");

    nlt_leveldb_index_destroy(index);
}

static void check_order_preserving_index_keys(void)
{
    const char *encoded_keys[] = {
        "user-a#invseq-9996",
        "user-a#invseq-9997",
        "user-a#invseq-9998",
        "user-b#seq-0001"
    };
    nlt_leveldb_index_t *index =
        build_index(encoded_keys, sizeof(encoded_keys) / sizeof(encoded_keys[0]));
    check_get(index, encoded_keys, sizeof(encoded_keys) / sizeof(encoded_keys[0]));
    check_lower_bound(index, encoded_keys,
                      sizeof(encoded_keys) / sizeof(encoded_keys[0]));
    nlt_leveldb_index_destroy(index);
}

static void check_binary_keys(void)
{
    static const uint8_t key0[] = {0x00, 0x01};
    static const uint8_t key1[] = {0x00, 0x01, 0x00};
    static const uint8_t key2[] = {0x00, 0x02};
    static const uint8_t key3[] = {'a', 0x00, 'b'};
    static const uint8_t key4[] = {'a', 0x00, 'c'};
    static const uint8_t key5[] = {'a', '\n', 0xff};
    static const uint8_t key6[] = {0xff, 0x00};
    const test_key_t keys[] = {
        {key0, sizeof(key0)},
        {key1, sizeof(key1)},
        {key2, sizeof(key2)},
        {key3, sizeof(key3)},
        {key4, sizeof(key4)},
        {key5, sizeof(key5)},
        {key6, sizeof(key6)}
    };
    const size_t count = sizeof(keys) / sizeof(keys[0]);

    nlt_leveldb_index_t *index = build_binary_index(keys, count);
    check_binary_get(index, keys, count);
    check_binary_lower_bound(index, keys, count);
    check_binary_iter(index, keys, count);
    check_binary_serialize(index, keys, count);
    nlt_leveldb_index_destroy(index);
}

int main(void)
{
    const char *keys[] = {
        "svc:auth:metric:2028:3001",
        "svc:billing:metric:2028:3002",
        "svc:billing:metric:2028:3004",
        "svc:feed:metric:2028:3001",
        "svc:profile:metric:2028:3001",
        "svc:profile:metric:2028:3004",
        "svc:push:metric:2028:3000",
        "svc:push:metric:2028:3002",
        "svc:push:metric:2028:3004",
        "svc:search:metric:2028:3000",
        "svc:search:metric:2028:3001",
        "svc:search:metric:2028:3003"
    };
    const size_t count = sizeof(keys) / sizeof(keys[0]);

    nlt_leveldb_index_t *index = build_index(keys, count);
    check_get(index, keys, count);
    check_lower_bound(index, keys, count);
    check_iter(index, count);
    check_serialize(index, keys, count);
    check_invalid_build(keys);
    check_invalid_binary_build();
    check_order_preserving_index_keys();
    check_binary_keys();

    nlt_leveldb_index_destroy(index);
    puts("ok");
    return 0;
}

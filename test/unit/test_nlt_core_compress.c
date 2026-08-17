#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nlt_trie.c"

static void die(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

static void build_input(const char **src,
                        t_size count,
                        t_zpath_str **out_zpaths,
                        t_uint8 **out_pool,
                        t_size *out_pool_size)
{
    t_size total = 0;
    for (t_size i = 0; i < count; ++i)
        total += (t_size)strlen(src[i]);

    t_zpath_str *zpaths = (t_zpath_str *)calloc(count, sizeof(t_zpath_str));
    t_uint8 *pool = (t_uint8 *)calloc(total + 3, 1);
    if (!zpaths || !pool)
        die("oom");

    t_size off = 0;
    for (t_size i = 0; i < count; ++i) {
        t_size len = (t_size)strlen(src[i]);
        memcpy(pool + off, src[i], len);
        zpaths[i].str = pool + off;
        zpaths[i].len = len;
        zpaths[i].seq_id = i;
        off += len;
    }

    *out_zpaths = zpaths;
    *out_pool = pool;
    *out_pool_size = total;
}

static t_size run_compress_level(const char **src, t_size count, t_int32 level)
{
    t_zpath_str *zpaths = NULL;
    t_uint8 *pool = NULL;
    t_size pool_size = 0;
    build_input(src, count, &zpaths, &pool, &pool_size);

    if (compress_core(zpaths, count, &pool, &pool_size, level) != NLT_OK)
        die("compress_core failed");

    for (t_size i = 0; i < count; ++i) {
        t_size seq = zpaths[i].seq_id;
        t_size len = (t_size)strlen(src[seq]);
        if (zpaths[i].len != len)
            die("length changed");
        if (memcmp(zpaths[i].str, src[seq], len) != 0) {
            fprintf(stderr, "level=%d item=%llu seq=%llu expected=%s got=%.*s\n",
                    level,
                    (unsigned long long)i,
                    (unsigned long long)seq,
                    src[seq],
                    (int)zpaths[i].len,
                    zpaths[i].str);
            die("content changed");
        }
    }

    free(zpaths);
    free(pool);
    return pool_size;
}

static void test_compress_levels(void)
{
    const char *samples[] = {
        "svc:search:metric:2028:3000",
        "svc:search:metric:2028:300010",
        "svc:auth:metric:2028:3001",
        "svc:auth:metric:2028:300110",
        "svc:push:metric:2028:3002",
        "svc:push:metric:2028:300250",
        "svc:billing:metric:2028:3004",
        "svc:billing:metric:2028:300410",
        "svc:profile:metric:2028:3001",
        "svc:profile:metric:2028:300130",
        "svc:feed:metric:2028:3001",
        "svc:feed:metric:2028:300170",
        "abc",
        "abc",
        "xy",
        "q"
    };
    const t_size count = sizeof(samples) / sizeof(samples[0]);
    t_size original = 0;
    for (t_size i = 0; i < count; ++i)
        original += (t_size)strlen(samples[i]);
    t_size s1 = run_compress_level(samples, count, 1);
    t_size s2 = run_compress_level(samples, count, 2);
    t_size s3 = run_compress_level(samples, count, 3);

    if (s2 > original)
        die("level2 larger than original");
    if (s3 > s2)
        die("level3 larger than level2");

    printf("compress sizes: original=%llu level1=%llu level2=%llu level3=%llu\n",
           (unsigned long long)original,
           (unsigned long long)s1,
           (unsigned long long)s2,
           (unsigned long long)s3);
}

static void test_match_core_link(void)
{
    t_nlt_trie trie;
    memset(&trie, 0, sizeof(trie));
    t_uint8 core[] = "abcdef";
    trie.m_core_data = core;
    trie.m_core_size = 6;
    trie.m_core_min_len = 3;
    trie.m_core_len_bits = 3;
    trie.m_core_len_mask = 7;
    trie.m_core_max_link_val = 100;
    t_uint64 link_val = 6 - trie.m_core_min_len;

    trie.m_use_fast_label = 1;
    if (nlt_trie_match_zpath_link(&trie, link_val, (const t_uint8 *)"abcdef", 6) != 6)
        die("fast core full match failed");
    if (nlt_trie_match_zpath_link(&trie, link_val, (const t_uint8 *)"abc", 3) != -3)
        die("fast core short query failed");
    if (nlt_trie_match_zpath_link(&trie, link_val, (const t_uint8 *)"abXdef", 6) != -2)
        die("fast core mismatch failed");
    if (nlt_trie_match_zpath_link(&trie, link_val, (const t_uint8 *)"abcdefg", 7) != 6)
        die("fast core long query failed");

    trie.m_use_fast_label = 0;
    if (nlt_trie_match_zpath_link(&trie, link_val, (const t_uint8 *)"bcdef", 5) != 5)
        die("non-fast core skip match failed");
    if (nlt_trie_match_zpath_link(&trie, link_val, (const t_uint8 *)"bXdef", 5) != -1)
        die("non-fast core skip mismatch failed");
}

int main(void)
{
    test_compress_levels();
    test_match_core_link();
    puts("ok");
    return 0;
}

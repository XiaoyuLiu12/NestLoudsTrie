// gcc -std=c99 -Wall -Wextra -Iinclude -I.\test\unity .\test\unit\test_nlt_trie_query.c src\nlt_trie.c src\nlt_trie_query.c src\rank_select.c src\nlt_intvector.c src\nlt_config.c .\test\unity\unity.c -o .\test\unit\test_nlt_trie_query.exe -lm
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nlt_trie.h"

static void die(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

static t_size slen(const char *s)
{
    return (t_size)strlen(s);
}

static t_size expected_lower_bound(const char **keys, t_size count, const char *q)
{
    for (t_size i = 0; i < count; ++i) {
        if (strcmp(keys[i], q) >= 0)
            return i;
    }
    return NLT_NIL_STATE;
}

static void check_exact(t_nlt_trie *trie, const char **keys, t_size count)
{
    for (t_size i = 0; i < count; ++i) {
        t_size state = NLT_NIL_STATE;
        t_size index = NLT_NIL_STATE;
        t_size dict_rank = NLT_NIL_STATE;
        t_int32 ret = nlt_trie_exact_match(trie, (const t_uint8 *)keys[i], slen(keys[i]),
                                           &state, &index, &dict_rank);
        if (ret != 1) {
            fprintf(stderr, "exact failed for %s ret=%d\n", keys[i], ret);
            die("exact lookup failed");
        }
        if (state == NLT_NIL_STATE || index == NLT_NIL_STATE)
            die("exact output mismatch");

        t_size rank = nlt_trie_state_to_dict_rank(trie, state);
        t_size back = nlt_trie_dict_rank_to_state(trie, rank);
        if (rank == NLT_NIL_STATE || back != state)
            die("dict rank roundtrip failed");

        if (dict_rank != rank || dict_rank != i)
            die("exact dict rank mismatch");

        printf("exact match: %s -> state=%zu index=%zu dict_rank=%zu\n",
                keys[i], state, index, dict_rank);
    }

    const char *miss[] = {
        "svc:auth:metric:2028:9999",
        "svc:missing:metric:2028:3001",
        "svc:search:metric:2028:3009",
        "zzz"
    };
    for (t_size i = 0; i < sizeof(miss) / sizeof(miss[0]); ++i) {
        t_size state = 123;
        t_int32 ret = nlt_trie_exact_match(trie, (const t_uint8 *)miss[i], slen(miss[i]),
                                           &state, NULL, NULL);
        if (ret != 0 || state != NLT_NIL_STATE)
            die("missing exact lookup mismatch");
    }
}

static void check_lower_bound(t_nlt_trie *trie, const char **keys, t_size count)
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

    for (t_size i = 0; i < sizeof(queries) / sizeof(queries[0]); ++i) {
        t_size state = NLT_NIL_STATE;
        t_size index = NLT_NIL_STATE;
        t_size dict_rank = NLT_NIL_STATE;
        t_bool found = 0;
        t_int32 ret = nlt_trie_lower_bound(trie, (const t_uint8 *)queries[i], slen(queries[i]),
                                           &state, &index, &dict_rank, &found);
        if (ret != NLT_OK)
            die("lower_bound returned error");

        t_size expected = expected_lower_bound(keys, count, queries[i]);
        if (expected == NLT_NIL_STATE) {
            if (state != NLT_NIL_STATE || index != NLT_NIL_STATE)
                die("lower_bound expected end");
            continue;
        }
        if (state == NLT_NIL_STATE || index == NLT_NIL_STATE || dict_rank != expected)
            die("lower_bound index mismatch");

        t_bool should_found = strcmp(keys[expected], queries[i]) == 0;
        if (found != should_found)
            die("lower_bound found flag mismatch");
        if (nlt_trie_dict_rank_to_state(trie, dict_rank) != state)
            die("lower_bound dict rank mismatch");
    }
}

static t_nlt_trie *build_trie(const char **keys, t_size count, t_nlt_config **out_cfg)
{
    t_nlt_config *cfg = nlt_config_create();
    if (!cfg) die("config oom");
    cfg->nestLevel = 4;
    cfg->minFragLen = 4;
    cfg->maxFragLen = 64;
    cfg->minLinkStrLen = 3;
    cfg->corestrCompressLevel = 3;
    cfg->isInputSorted = 1;
    cfg->fastLabel = 0;

    t_uint8 **ptrs = (t_uint8 **)calloc(count, sizeof(t_uint8 *));
    t_size *lens = (t_size *)calloc(count, sizeof(t_size));
    if (!ptrs || !lens) die("input oom");
    for (t_size i = 0; i < count; ++i) {
        ptrs[i] = (t_uint8 *)keys[i];
        lens[i] = slen(keys[i]);
    }

    t_nlt_trie *trie = nlt_trie_create(0);
    if (!trie) die("trie oom");
    if (nlt_trie_build_patricia(trie, ptrs, lens, count, cfg, NULL) != NLT_OK)
        die("build failed");
    if (rs_max_rank1(trie->m_is_link) == 0)
        die("expected compressed link nodes");

    free(ptrs);
    free(lens);
    *out_cfg = cfg;
    return trie;
}

void setUp(void)
{
}

void tearDown(void)
{
}


static void check_serialize(t_nlt_trie *trie, const char **keys, t_size count)
{
    FILE *fp = tmpfile();
    if (!fp) die("tmpfile failed");
    if (nlt_trie_serialize(trie, fp) < 0)
        die("serialize failed");
    rewind(fp);

    t_nlt_trie *loaded = nlt_trie_create(0);
    if (!loaded) die("loaded trie oom");
    if (nlt_trie_deserialize(loaded, fp) < 0)
        die("deserialize failed");

    check_exact(loaded, keys, count);
    check_lower_bound(loaded, keys, count);

    nlt_trie_destroy(loaded);
    fclose(fp);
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
    const t_size count = sizeof(keys) / sizeof(keys[0]);

    t_nlt_config *cfg = NULL;
    t_nlt_trie *trie = build_trie(keys, count, &cfg);
    check_exact(trie, keys, count);
    check_lower_bound(trie, keys, count);
    check_serialize(trie, keys, count);

    nlt_trie_destroy(trie);
    nlt_config_destroy(cfg);
    puts("ok");
    return 0;
}

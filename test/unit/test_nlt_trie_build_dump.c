// gcc -std=c99 -Wall -Wextra -Iinclude -I.\test\unity .\test\unit\test_nlt_trie_build_dump.c src\nlt_trie.c src\nlt_trie_query.c src\rank_select.c src\nlt_intvector.c src\nlt_config.c .\test\unity\unity.c -o .\test\unit\test_nlt_trie_build_dump.exe -lm
#include "unity.h"
#include "nlt_trie.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static t_size cstr_len(const char *s)
{
    return (t_size)strlen(s);
}

static void print_escaped_bytes(FILE *fp, const t_uint8 *data, t_size len)
{
    fputc('"', fp);
    for (t_size i = 0; i < len; ++i) {
        unsigned char ch = data[i];
        if (ch == '\\' || ch == '"') {
            fprintf(fp, "\\%c", ch);
        } else if (ch == '\n') {
            fputs("\\n", fp);
        } else if (ch == '\r') {
            fputs("\\r", fp);
        } else if (ch == '\t') {
            fputs("\\t", fp);
        } else if (isprint(ch)) {
            fputc(ch, fp);
        } else {
            fprintf(fp, "\\x%02X", ch);
        }
    }
    fputc('"', fp);
}

static void print_node_text(FILE *fp, const char *name, const t_uint8 *data, t_size len)
{
    fprintf(fp, "%s=", name);
    if (data) {
        print_escaped_bytes(fp, data, len);
        fprintf(fp, "(len=%zu)", len);
    } else {
        fputs("<none>", fp);
    }
}

static void dump_node_payload(t_nlt_trie *trie, t_size node)
{
    if (node == NLT_ROOT_STATE) {
        fputs(" root", stdout);
        return;
    }

    t_bool is_link = nlt_trie_is_pzip(trie, node);
    t_uint8 label = nlt_trie_label_first_byte(trie, node);
    fprintf(stdout, " label_first=0x%02X('%c')",
            label, isprint((unsigned char)label) ? label : '.');

    if (!is_link) {
        if (!trie->m_use_fast_label) {
            t_uint8 stored = trie->m_label_data[node];
            fprintf(stdout, " stored_label=0x%02X('%c')",
                    stored, isprint((unsigned char)stored) ? stored : '.');
        }
        return;
    }

    t_uint64 link_val = nlt_trie_get_link_val(trie, node);
    fprintf(stdout, " link_val=%llu", (unsigned long long)link_val);
    if (!trie->m_use_fast_label) {
        fprintf(stdout, " stored_link_low=0x%02X",
                (unsigned int)trie->m_label_data[node]);
    }

    if (link_val < trie->m_core_max_link_val) {
        t_size offset = link_val >> trie->m_core_len_bits;
        t_size zlen = (link_val & trie->m_core_len_mask) + trie->m_core_min_len;
        t_uint8 *core_str = NULL;
        t_size core_len = 0;
        fprintf(stdout, " core_offset=%zu encoded_len=%zu", offset, zlen);
        if (nlt_trie_get_core_str(trie, node, &core_str, &core_len) == 0) {
            fputc(' ', stdout);
            print_node_text(stdout, "core", core_str, core_len);
        }
    } else {
        t_size nested_node = (t_size)(link_val - trie->m_core_max_link_val);
        fprintf(stdout, " nested_node=%zu", nested_node);
    }

    t_uint8 zpath[256];
    t_size zpath_len = 0;
    if (nlt_trie_get_zpath_fixed(trie, node, zpath, sizeof(zpath), &zpath_len) == 0) {
        fputc(' ', stdout);
        print_node_text(stdout, "zpath_tail", zpath, zpath_len);
    }
}

static void dump_trie_level(t_nlt_trie *trie, t_size level)
{
    if (!trie) {
        return;
    }

    fprintf(stdout,
            "\n[Trie Level %zu] total_states=%zu core_size=%zu link_nodes=%zu "
            "max_strlen=%u fast_label=%u\n",
            level,
            trie->m_total_states,
            trie->m_core_size,
            rs_max_rank1(trie->m_is_link),
            trie->m_max_strlen,
            (unsigned int)trie->m_use_fast_label);

    for (t_size node = 0; node < trie->m_total_states; ++node) {
        t_size parent = (node == NLT_ROOT_STATE) ? NLT_NIL_STATE
                                                 : nlt_trie_get_parent(trie, node);
        t_size child_count = nlt_trie_num_children(trie, node);
        t_size child0 = NLT_NIL_STATE;
        if (child_count) {
            t_size bitpos = rs_select0(trie->m_louds, node);
            child0 = bitpos - node;
        }
        t_bool is_term = (rs_size(trie->m_is_term) == trie->m_total_states)
                         && rs_is1(trie->m_is_term, node);
        t_bool is_link = nlt_trie_is_pzip(trie, node);
        t_uint8 restored[256];
        t_int32 restored_len = nlt_trie_restore_string(trie, node,
                                                       restored, sizeof(restored));

        fprintf(stdout, "node=%zu parent=", node);
        if (parent != NLT_NIL_STATE) {
            fprintf(stdout, "%zu", parent);
        } else {
            fputs("NIL", stdout);
        }
        fprintf(stdout, " children=%zu", child_count);
        if (child_count) {
            fprintf(stdout, " child_range=[%zu,%zu)", child0, child0 + child_count);
        }
        fprintf(stdout, " term=%u link=%u",
                (unsigned int)is_term,
                (unsigned int)is_link);

        dump_node_payload(trie, node);

        fputc(' ', stdout);
        if (restored_len >= 0) {
            print_node_text(stdout, "restored", restored, (t_size)restored_len);
        } else {
            print_node_text(stdout, "restored", NULL, 0);
        }
        fputc('\n', stdout);
    }

    if (trie->m_next_trie) {
        dump_trie_level(trie->m_next_trie, level + 1);
    }
}

static t_nlt_config *create_dump_test_config(void)
{
    t_nlt_config *cfg = nlt_config_create();
    TEST_ASSERT_NOT_NULL(cfg);

    cfg->nestLevel = 2;
    cfg->minFragLen = 4;
    cfg->maxFragLen = 64;
    cfg->minLinkStrLen = 2;
    cfg->corestrCompressLevel = 3;
    cfg->isInputSorted = 0;
    cfg->fastLabel = 1;

    return cfg;
}

void setUp(void)
{
}

void tearDown(void)
{
}

void test_nlt_trie_build_compresses_and_dumps_nodes(void)
{
    // const char *keys[] = {
    //     "svc:auth:metric:2028:3001",
    //     "svc:billing:metric:2028:3002",
    //     "svc:billing:metric:2028:3004",
    //     "svc:feed:metric:2028:3001",
    //     "svc:profile:metric:2028:3001",
    //     "svc:profile:metric:2028:3004",
    //     "svc:push:metric:2028:3000",
    //     "svc:push:metric:2028:3002",
    //     "svc:push:metric:2028:3004",
    //     "svc:search:metric:2028:3000",
    //     "svc:search:metric:2028:3001",
    //     "svc:search:metric:2028:3003"
    // };

    // const char *keys[] = {
    //     "svc:auth:metric:2028:3001",
    //     "svc:billing:metric:2028:3002",
    //     "svc:billing:metric:2028:3004",
    //     "svc:feed:metric:2028:3001",
    // };

    const char *keys[] = {
    "concert",        // 7
    "conclude",       // 8
    "condemnation",   // 11 (≥10)
    "connectivity",   // 12 (≥10)
    "depreciation",   // 11 (≥10)
    "depository",     // 10 (≥10)
    "deprive"         // 7
};

//     const char *keys[] = {
//     "concert",
//     "conclude",
//     "condemn",
//     "connect",
//     "deprive"
// };
    
    // const t_size count = sizeof(keys) / sizeof(keys[0]);
    const t_size count = 7;
    t_uint8 *key_ptrs[sizeof(keys) / sizeof(keys[0])];
    t_size key_lens[sizeof(keys) / sizeof(keys[0])];

    for (t_size i = 0; i < count; ++i) {
        key_ptrs[i] = (t_uint8 *)keys[i];
        key_lens[i] = cstr_len(keys[i]);
    }

    t_nlt_config *cfg = create_dump_test_config();
    t_nlt_trie *trie = nlt_trie_create(0);
    TEST_ASSERT_NOT_NULL(trie);

    TEST_ASSERT_EQUAL_INT(NLT_OK,
                          nlt_trie_build(trie, key_ptrs, key_lens,
                                         count, cfg, NULL));
    TEST_ASSERT_TRUE(nlt_trie_verify(trie));
    TEST_ASSERT_TRUE(rs_max_rank1(trie->m_is_link) > 0);

    for (t_size i = 0; i < count; ++i) {
        t_size state = NLT_NIL_STATE;
        t_size index = NLT_NIL_STATE;
        t_size dict_rank = NLT_NIL_STATE;
        TEST_ASSERT_EQUAL_INT(1,
                              nlt_trie_exact_match(trie,
                                                   (const t_uint8 *)keys[i],
                                                   cstr_len(keys[i]),
                                                   &state, &index, &dict_rank));
        TEST_ASSERT_NOT_EQUAL(NLT_NIL_STATE, state);
        TEST_ASSERT_EQUAL_size_t(i, dict_rank);
    }

    dump_trie_level(trie, 0);

    nlt_trie_destroy(trie);
    nlt_config_destroy(cfg);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nlt_trie_build_compresses_and_dumps_nodes);
    return UNITY_END();
}

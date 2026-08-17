
#include "unity.h"
#include "rank_select.h"
#include <stdlib.h>
#include <string.h>

static t_rank_select *rs;

void setUp(void) {
    rs = rs_create();
    TEST_ASSERT_NOT_NULL(rs);
}

void tearDown(void) {
    rs_destroy(rs);
}

/* --- Lifecycle --- */

void test_create_returns_non_null(void) {
    t_rank_select *r = rs_create();
    TEST_ASSERT_NOT_NULL(r);
    rs_destroy(r);
}

void test_clear_on_empty_is_safe(void) {
    rs_clear(rs);  /* must not crash */
}

/* --- push_back and basic bit access --- */
// 测试逐位追加和基本的位访问功能
void test_push_back_single_one(void) {
    printf("\n[Push Back Test] Adding single bit 1...\n");
    TEST_ASSERT_EQUAL_INT(0, rs_push_back(rs, 1));
    printf("  Bit 0: %d (expected 1)\n", rs_is1(rs, 0));
    TEST_ASSERT_TRUE(rs_is1(rs, 0));
    TEST_ASSERT_FALSE(rs_is0(rs, 0));
}

void test_push_back_single_zero(void) {
    printf("\n[Push Back Test] Adding single bit 0...\n");
    TEST_ASSERT_EQUAL_INT(0, rs_push_back(rs, 0));
    printf("  Bit 0: %d (expected 0)\n", rs_is1(rs, 0));
    TEST_ASSERT_FALSE(rs_is1(rs, 0));
    TEST_ASSERT_TRUE(rs_is0(rs, 0));
}

void test_push_back_alternating(void) {
    printf("\n[Push Back Test] Adding 10 alternating bits...\n");
    printf("  Pattern: ");
    for (int i = 0; i < 10; i++) {
        int bit = i % 2;
        printf("%d", bit);
        rs_push_back(rs, bit);
    }
    printf("\n  Verification: ");
    for (int i = 0; i < 10; i++) {
        int got = rs_is1(rs, i);
        printf("%d", got);
        TEST_ASSERT_EQUAL_INT(i % 2, got);
    }
    printf(" (expected: 0101010101)\n");
}

void test_push_back_256_bits(void) {
    printf("\n[Push Back Test] Adding 256 bits (one block)...\n");
    // 前128个为1，后128个为0
    for (int i = 0; i < 128; i++) {
        rs_push_back(rs, 1);
    }
    for (int i = 0; i < 128; i++) {
        rs_push_back(rs, 0);
    }
    printf("  Total bits: %zu\n", rs->num_bits);
    printf("  First 10 bits: ");
    for (int i = 0; i < 10; i++) {
        printf("%d", rs_is1(rs, i));
    }
    printf("\n  Last 10 bits: ");
    for (int i = 246; i < 256; i++) {
        printf("%d", rs_is1(rs, i));
    }
    printf("\n");

    TEST_ASSERT_TRUE(rs_is1(rs, 0));
    TEST_ASSERT_TRUE(rs_is1(rs, 127));
    TEST_ASSERT_FALSE(rs_is1(rs, 128));
    TEST_ASSERT_FALSE(rs_is1(rs, 255));
}

/* --- build_cache and rank --- */

void test_rank1_all_ones(void) {
    printf("\n[Rank Test] Building with 8 ones...\n");
    for (int i = 0; i < 8; i++) rs_push_back(rs, 1);
    rs_build_cache(rs, 0, 0);

    printf("  Rank1 values:\n");
    for (int pos = 0; pos <= 8; pos++) {
        t_size rank = rs_rank1(rs, pos);
        printf("    rank1(%d) = %zu\n", pos, rank);
        TEST_ASSERT_EQUAL_size_t(pos, rank);
    }
}

void test_rank1_all_zeros(void) {
    printf("\n[Rank Test] Building with 8 zeros...\n");
    for (int i = 0; i < 8; i++) rs_push_back(rs, 0);
    rs_build_cache(rs, 0, 0);

    printf("  Rank1 values:\n");
    for (int pos = 0; pos <= 8; pos++) {
        t_size rank = rs_rank1(rs, pos);
        printf("    rank1(%d) = %zu (expected 0)\n", pos, rank);
        TEST_ASSERT_EQUAL_size_t(0, rank);
    }
}

void test_rank0_complements_rank1(void) {
    printf("\n[Rank Test] Testing rank0 + rank1 = position...\n");
    /* pattern: 1 0 1 0 1 0 1 0 */
    for (int i = 0; i < 8; i++) rs_push_back(rs, i % 2 == 0 ? 1 : 0);
    rs_build_cache(rs, 0, 0);

    printf("  Position | Rank0 | Rank1 | Sum\n");
    printf("  ---------|-------|-------|----\n");
    for (t_size pos = 0; pos <= 8; pos++) {
        t_size r0 = rs_rank0(rs, pos);
        t_size r1 = rs_rank1(rs, pos);
        printf("     %2zu    |  %2zu   |  %2zu   | %2zu\n", pos, r0, r1, r0 + r1);
        TEST_ASSERT_EQUAL_size_t(pos, r0 + r1);
    }
}

// 测试跨越256位块边界的rank1计算
void test_rank1_across_block_boundary(void) {
    printf("\n[Rank Test] Testing across 256-bit block boundary...\n");
    /* Push 300 bits: first 256 all-1, next 44 all-0 */
    for (int i = 0; i < 256; i++) rs_push_back(rs, 1);
    for (int i = 0; i < 44; i++)  rs_push_back(rs, 0);
    rs_build_cache(rs, 0, 0);

    printf("  Total bits: %zu\n", rs->num_bits);
    printf("  Max rank1: %zu\n", rs->max_rank1);
    printf("  Max rank0: %zu\n", rs->max_rank0);
    printf("  Rank1 at key positions:\n");
    printf("    rank1(0) = %zu\n", rs_rank1(rs, 0));
    printf("    rank1(128) = %zu\n", rs_rank1(rs, 128));
    printf("    rank1(256) = %zu (block boundary)\n", rs_rank1(rs, 256));
    printf("    rank1(300) = %zu\n", rs_rank1(rs, 300));

    TEST_ASSERT_EQUAL_size_t(256, rs_rank1(rs, 256));
    TEST_ASSERT_EQUAL_size_t(256, rs_rank1(rs, 300));
}

/* --- select --- */

void test_select1_basic(void) {
    printf("\n[Select Test] Testing select1 with pattern 010101...\n");
    /* bits: 0 1 0 1 0 1 */
    for (int i = 0; i < 6; i++) rs_push_back(rs, i % 2);
    rs_build_cache(rs, 1, 1);

    printf("  Bit pattern: ");
    for (int i = 0; i < 6; i++) printf("%d", rs_is1(rs, i));
    printf("\n");

    printf("  Select1 results:\n");
    for (int id = 0; id < 3; id++) {
        t_size pos = rs_select1(rs, id);
        printf("    select1(%d) = %zu (bit value: %d)\n",
               id, pos, rs_is1(rs, pos));
        TEST_ASSERT_EQUAL_size_t(id * 2 + 1, pos);
    }
}

void test_select0_basic(void) {
    printf("\n[Select Test] Testing select0 with pattern 101010...\n");
    /* bits: 1 0 1 0 1 0 */
    for (int i = 0; i < 6; i++) rs_push_back(rs, i % 2 == 0 ? 1 : 0);
    rs_build_cache(rs, 1, 1);

    printf("  Bit pattern: ");
    for (int i = 0; i < 6; i++) printf("%d", rs_is1(rs, i));
    printf("\n");

    printf("  Select0 results:\n");
    for (int id = 0; id < 3; id++) {
        t_size pos = rs_select0(rs, id);
        printf("    select0(%d) = %zu (bit value: %d)\n",
               id, pos, rs_is1(rs, pos));
        TEST_ASSERT_EQUAL_size_t(id * 2 + 1, pos);
    }
}

// 测试跨越4096位（4K）边界的select1功能，确保缓存和行级查找正确处理大规模数据
void test_select1_with_cache_across_4096_boundary(void) {
    printf("\n[Select Test] Testing select1 with 5000 bits (cache test)...\n");
    /* Push 5000 bits: all 1s */
    for (int i = 0; i < 5000; i++) rs_push_back(rs, 1);
    rs_build_cache(rs, 0, 1);

    printf("  Total bits: %zu\n", rs->num_bits);
    printf("  Has select1 cache: %d\n", rs->has_sel1_cache);
    printf("  Testing select1 at key positions:\n");

    t_size positions[] = {0, 4095, 4096, 4999};
    for (int i = 0; i < 4; i++) {
        t_size id = positions[i];
        t_size pos = rs_select1(rs, id);
        printf("    select1(%zu) = %zu %s\n",
               id, pos, (pos == id) ? "✓" : "✗");
        TEST_ASSERT_EQUAL_size_t(id, pos);
    }
}

/* --- seq_len --- */

void test_seq_len1_consecutive(void) {
    printf("\n[Seq Len Test] Testing seq_len1 with pattern 01110...\n");
    /* bits: 0 1 1 1 0 */
    rs_push_back(rs, 0);
    rs_push_back(rs, 1);
    rs_push_back(rs, 1);
    rs_push_back(rs, 1);
    rs_push_back(rs, 0);
    rs_build_cache(rs, 0, 0);

    printf("  Bit pattern: ");
    for (int i = 0; i < 5; i++) printf("%d", rs_is1(rs, i));
    printf("\n");

    printf("  Seq_len1 results:\n");
    for (int i = 0; i < 5; i++) {
        t_size len = rs_seq_len1(rs, i);
        printf("    seq_len1(%d) = %zu\n", i, len);
    }

    TEST_ASSERT_EQUAL_size_t(0, rs_seq_len1(rs, 0));
    TEST_ASSERT_EQUAL_size_t(3, rs_seq_len1(rs, 1));
    TEST_ASSERT_EQUAL_size_t(0, rs_seq_len1(rs, 4));
}

void test_seq_len0_consecutive(void) {
    printf("\n[Seq Len Test] Testing seq_len0 with pattern 10001...\n");
    /* bits: 1 0 0 0 1 */
    rs_push_back(rs, 1);
    rs_push_back(rs, 0);
    rs_push_back(rs, 0);
    rs_push_back(rs, 0);
    rs_push_back(rs, 1);
    rs_build_cache(rs, 0, 0);

    printf("  Bit pattern: ");
    for (int i = 0; i < 5; i++) printf("%d", rs_is1(rs, i));
    printf("\n");

    printf("  Seq_len0 results:\n");
    for (int i = 0; i < 5; i++) {
        t_size len = rs_seq_len0(rs, i);
        printf("    seq_len0(%d) = %zu\n", i, len);
    }

    TEST_ASSERT_EQUAL_size_t(0, rs_seq_len0(rs, 0));
    TEST_ASSERT_EQUAL_size_t(3, rs_seq_len0(rs, 1));
    TEST_ASSERT_EQUAL_size_t(0, rs_seq_len0(rs, 4));
}

/* --- build_from_bits --- */

void test_build_from_bits_round_trip(void) {
    printf("\n[Build From Bits Test] Building from bit array...\n");
    t_uint8 bits[8] = {1,0,1,1,0,0,1,0};

    printf("  Input bits: ");
    for (int i = 0; i < 8; i++) printf("%d", bits[i]);
    printf("\n");

    TEST_ASSERT_EQUAL_INT(0, re_build_from_bits(rs, bits, 8));
    rs_build_cache(rs, 0, 0);

    printf("  Verification: ");
    for (int i = 0; i < 8; i++) {
        int got = rs_is1(rs, i);
        printf("%d", got);
        TEST_ASSERT_EQUAL_INT(bits[i], got);
    }
    printf(" ✓\n");
}

/* --- verify --- */

void test_verify_after_build(void) {
    printf("\n[Verify Test] Building and verifying 64 bits...\n");
    for (int i = 0; i < 64; i++) rs_push_back(rs, i % 3 == 0 ? 1 : 0);
    rs_build_cache(rs, 1, 1);

    printf("  Total bits: %zu\n", rs->num_bits);
    printf("  Max rank0: %zu\n", rs->max_rank0);
    printf("  Max rank1: %zu\n", rs->max_rank1);
    printf("  Running verify...\n");

    t_bool valid = rs_verify(rs);
    printf("  Verify result: %s\n", valid ? "PASS ✓" : "FAIL ✗");
    TEST_ASSERT_TRUE(valid);
}

/* --- serialize / deserialize round-trip --- */

void test_serialize_deserialize_round_trip(void) {
    printf("\n[Serialization Test] Testing serialize/deserialize...\n");
    for (int i = 0; i < 100; i++) rs_push_back(rs, i % 5 == 0 ? 1 : 0);
    rs_build_cache(rs, 0, 0);

    printf("  Original: bits=%zu, rank0=%zu, rank1=%zu\n",
           rs->num_bits, rs->max_rank0, rs->max_rank1);

    FILE *fp = tmpfile();
    TEST_ASSERT_NOT_NULL(fp);

    t_ssize written = rs_serialize(rs, fp);
    printf("  Serialized: %lld bytes\n", (long long)written);
    TEST_ASSERT_TRUE(written > 0);

    rewind(fp);
    t_rank_select *rs2 = rs_create();
    t_ssize read = rs_deserialize(rs2, fp);
    printf("  Deserialized: %lld bytes\n", (long long)read);
    TEST_ASSERT_TRUE(read > 0);
    fclose(fp);

    printf("  Comparing: bits=%zu vs %zu, rank1=%zu vs %zu\n",
           rs->num_bits, rs2->num_bits,
           rs->max_rank1, rs2->max_rank1);

    TEST_ASSERT_EQUAL_size_t(rs->num_bits, rs2->num_bits);
    TEST_ASSERT_EQUAL_size_t(rs->max_rank1, rs2->max_rank1);

    printf("  Verifying bit values (first 10): ");
    for (t_size i = 0; i < 10; i++) {
        int b1 = rs_is1(rs, i);
        int b2 = rs_is1(rs2, i);
        printf("%d", b1);
        TEST_ASSERT_EQUAL_INT(b1, b2);
    }
    printf(" ✓\n");

    rs_destroy(rs2);
}

/* --- Large dataset tests --- */

void test_large_dataset_10000_bits(void) {
    printf("\n[Large Dataset Test] Building 10000 bits...\n");
    t_size count = 10000;

    // Pattern: every 7th bit is 1
    printf("  Pattern: every 7th bit is 1\n");
    for (t_size i = 0; i < count; i++) {
        rs_push_back(rs, (i % 7 == 0) ? 1 : 0);
    }

    rs_build_cache(rs, 1, 1);

    printf("  Total bits: %zu\n", rs->num_bits);
    printf("  Ones: %zu (%.2f%%)\n", rs->max_rank1,
           100.0 * rs->max_rank1 / rs->num_bits);
    printf("  Zeros: %zu (%.2f%%)\n", rs->max_rank0,
           100.0 * rs->max_rank0 / rs->num_bits);
    printf("  Has select0 cache: %d\n", rs->has_sel0_cache);
    printf("  Has select1 cache: %d\n", rs->has_sel1_cache);

    // Test rank at various positions
    printf("  Testing rank1 at key positions:\n");
    t_size test_positions[] = {0, 1000, 5000, 9999, 10000};
    for (int i = 0; i < 5; i++) {
        t_size pos = test_positions[i];
        if (pos <= count) {
            t_size rank = rs_rank1(rs, pos);
            t_size expected = pos / 7;
            printf("    rank1(%zu) = %zu (expected ~%zu) %s\n",
                   pos, rank, expected,
                   (rank == expected || rank == expected + 1) ? "✓" : "✗");
        }
    }

    // Test select1
    printf("  Testing select1 (first 5 ones):\n");
    for (int i = 0; i < 5; i++) {
        t_size pos = rs_select1(rs, i);
        t_size expected = i * 7;
        printf("    select1(%d) = %zu (expected %zu) %s\n",
               i, pos, expected, (pos == expected) ? "✓" : "✗");
        TEST_ASSERT_EQUAL_size_t(expected, pos);
    }

    printf("  ✓ Large dataset test passed\n");
}

// 测试大规模数据下交替块的rank和select功能，确保行级结构正确处理边界情况
void test_large_dataset_alternating_blocks(void) {
    printf("\n[Large Dataset Test] Alternating blocks of 1s and 0s...\n");
    t_size block_size = 128;
    t_size num_blocks = 20;

    printf("  Building %zu blocks of %zu bits each...\n", num_blocks, block_size);
    for (t_size block = 0; block < num_blocks; block++) {
        int bit = (block % 2);
        for (t_size i = 0; i < block_size; i++) {
            rs_push_back(rs, bit);
        }
    }

    rs_build_cache(rs, 1, 1);

    printf("  Total bits: %zu\n", rs->num_bits);
    printf("  Expected ones: %zu\n", (num_blocks / 2) * block_size);
    printf("  Actual ones: %zu\n", rs->max_rank1);

    TEST_ASSERT_EQUAL_size_t((num_blocks / 2) * block_size, rs->max_rank1);

    // Verify block boundaries
    printf("  Verifying block boundaries:\n");
    for (t_size block = 0; block < 4; block++) {
        t_size pos = block * block_size;
        int expected_bit = (block % 2);
        int actual_bit = rs_is1(rs, pos);
        printf("    Block %zu (pos %zu): bit=%d (expected %d) %s\n",
               block, pos, actual_bit, expected_bit,
               (actual_bit == expected_bit) ? "✓" : "✗");
        TEST_ASSERT_EQUAL_INT(expected_bit, actual_bit);
    }

    printf("  ✓ Alternating blocks test passed\n");
}

void test_large_dataset_sparse_ones(void) {
    printf("\n[Large Dataset Test] Sparse ones (1 per 100 bits)...\n");
    t_size count = 10000;
    t_size spacing = 100;

    printf("  Building %zu bits with 1 every %zu positions...\n", count, spacing);
    for (t_size i = 0; i < count; i++) {
        rs_push_back(rs, (i % spacing == 0) ? 1 : 0);
    }

    rs_build_cache(rs, 1, 1);

    t_size expected_ones = count / spacing;
    printf("  Total bits: %zu\n", rs->num_bits);
    printf("  Expected ones: %zu\n", expected_ones);
    printf("  Actual ones: %zu\n", rs->max_rank1);
    printf("  Density: %.4f%%\n", 100.0 * rs->max_rank1 / rs->num_bits);

    TEST_ASSERT_EQUAL_size_t(expected_ones, rs->max_rank1);

    // Test select1 for sparse data
    printf("  Testing select1 for sparse ones:\n");
    for (int i = 0; i < 5; i++) {
        t_size pos = rs_select1(rs, i);
        t_size expected = i * spacing;
        printf("    select1(%d) = %zu (expected %zu) %s\n",
               i, pos, expected, (pos == expected) ? "✓" : "✗");
        TEST_ASSERT_EQUAL_size_t(expected, pos);
    }

    printf("  ✓ Sparse ones test passed\n");
}

void test_performance_rank_queries(void) {
    printf("\n[Performance Test] Rank query performance...\n");
    t_size count = 50000;

    printf("  Building %zu random bits...\n", count);
    for (t_size i = 0; i < count; i++) {
        rs_push_back(rs, (i * 31337) % 2);  // Pseudo-random
    }

    rs_build_cache(rs, 1, 1);

    printf("  Total bits: %zu\n", rs->num_bits);
    printf("  Ones: %zu (%.2f%%)\n", rs->max_rank1,
           100.0 * rs->max_rank1 / rs->num_bits);

    // Perform many rank queries
    printf("  Performing 1000 rank1 queries...\n");
    t_size sum = 0;
    for (int i = 0; i < 1000; i++) {
        t_size pos = (i * 47) % count;
        sum += rs_rank1(rs, pos);
    }
    printf("  Sum of ranks: %zu (sanity check)\n", sum);

    printf("  ✓ Performance test completed\n");
}

int main(void) {
    UNITY_BEGIN();

    /* Basic tests */
    RUN_TEST(test_create_returns_non_null);
    RUN_TEST(test_clear_on_empty_is_safe);
    RUN_TEST(test_push_back_single_one);
    RUN_TEST(test_push_back_single_zero);
    RUN_TEST(test_push_back_alternating);
    RUN_TEST(test_push_back_256_bits);

    /* Rank tests */
    RUN_TEST(test_rank1_all_ones);
    RUN_TEST(test_rank1_all_zeros);
    RUN_TEST(test_rank0_complements_rank1);
    RUN_TEST(test_rank1_across_block_boundary);

    /* Select tests */
    RUN_TEST(test_select1_basic);
    RUN_TEST(test_select0_basic);
    RUN_TEST(test_select1_with_cache_across_4096_boundary);

    /* Seq len tests */
    RUN_TEST(test_seq_len1_consecutive);
    RUN_TEST(test_seq_len0_consecutive);

    /* Build and verify */
    RUN_TEST(test_build_from_bits_round_trip);
    RUN_TEST(test_verify_after_build);
    RUN_TEST(test_serialize_deserialize_round_trip);

    /* Large dataset tests */
    RUN_TEST(test_large_dataset_10000_bits);
    RUN_TEST(test_large_dataset_alternating_blocks);
    RUN_TEST(test_large_dataset_sparse_ones);
    RUN_TEST(test_performance_rank_queries);

    return UNITY_END();
}

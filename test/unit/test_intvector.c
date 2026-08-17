#include "unity.h"
#include "nlt_intvector.h"
#include <stdlib.h>
#include <string.h>

static t_nlt_uint_vector *vec;

// 测试生命周期管理
void setUp(void) {
    vec = nlt_uint_vector_create();
    TEST_ASSERT_NOT_NULL(vec);
}

// 测试销毁和清空
void tearDown(void) {
    nlt_uint_vector_destroy(vec);
}

/* --- Lifecycle --- */
// 创建应该返回非NULL指针
void test_create_returns_non_null(void) {
    t_nlt_uint_vector *v = nlt_uint_vector_create();
    TEST_ASSERT_NOT_NULL(v);
    nlt_uint_vector_destroy(v);
}

// 销毁应该释放内存（无法直接测试，但至少不崩溃）
void test_clear_on_empty_is_safe(void) {
    nlt_uint_vector_clear(vec);  /* must not crash */
}

/* --- build_from and get --- */
// 从单个值构建
void test_build_from_single_value(void) {
    t_uint64 values[1] = {42};
    TEST_ASSERT_EQUAL_INT(0, nlt_uint_vector_build_from_u64(vec, values, 1));
    TEST_ASSERT_EQUAL_UINT64(42, nlt_uint_vector_get(vec, 0));
    TEST_ASSERT_EQUAL_size_t(1, nlt_uint_vector_size(vec));
}

// 从多个值构建
void test_build_from_multiple_values(void) {
    t_uint64 values[10];
    for (int i = 0; i < 10; i++) {
        values[i] = i * 100;
    }
    TEST_ASSERT_EQUAL_INT(0, nlt_uint_vector_build_from_u64(vec, values, 10));
    for (int i = 0; i < 10; i++) {
        TEST_ASSERT_EQUAL_UINT64(i * 100, nlt_uint_vector_get(vec, i));
    }
}


// 从全零值构建
void test_build_from_zero_values(void) {
    t_uint64 values[5] = {0, 0, 0, 0, 0};
    TEST_ASSERT_EQUAL_INT(0, nlt_uint_vector_build_from_u64(vec, values, 5));
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT_EQUAL_UINT64(0, nlt_uint_vector_get(vec, i));
    }
}

// 从最大uint64值构建
void test_build_from_max_uint64(void) {
    t_uint64 values[1] = {UINT64_MAX};
    TEST_ASSERT_EQUAL_INT(0, nlt_uint_vector_build_from_u64(vec, values, 1));
    TEST_ASSERT_EQUAL_UINT64(UINT64_MAX, nlt_uint_vector_get(vec, 0));
}

/* --- get2 (unaligned access) --- */

// 测试get2获取连续元素
void test_get2_consecutive_values(void) {
    t_uint64 values[3] = {10, 20, 30};
    nlt_uint_vector_build_from_u64(vec, values, 3);

    t_uint64 out[2];
    nlt_uint_vector_get2(vec, 0, out);
    TEST_ASSERT_EQUAL_UINT64(10, out[0]);
    TEST_ASSERT_EQUAL_UINT64(20, out[1]);

    nlt_uint_vector_get2(vec, 1, out);
    TEST_ASSERT_EQUAL_UINT64(20, out[0]);
    TEST_ASSERT_EQUAL_UINT64(30, out[1]);
}

/* --- Bit width optimization --- */

// 所有值相同，应该使用0位（差值编码）
void test_bit_width_all_same_values(void) {
    /* All values = 5, should use 0 bits (delta encoding) */
    t_uint64 values[10] = {5, 5, 5, 5, 5, 5, 5, 5, 5, 5};
    nlt_uint_vector_build_from_u64(vec, values, 10);
    TEST_ASSERT_EQUAL_UINT8(0, nlt_uint_vector_bits_per_elem(vec));
    TEST_ASSERT_EQUAL_UINT64(5, nlt_uint_vector_min_val(vec));
}

// 小范围值，应该使用足够的位宽
void test_bit_width_small_range(void) {
    /* Values 100-107, range = 7, needs 3 bits */
    t_uint64 values[8] = {100, 101, 102, 103, 104, 105, 106, 107};
    nlt_uint_vector_build_from_u64(vec, values, 8);
    TEST_ASSERT_TRUE(nlt_uint_vector_bits_per_elem(vec) <= 3);
    TEST_ASSERT_EQUAL_UINT64(100, nlt_uint_vector_min_val(vec));
}

void test_bit_width_large_range(void) {
    t_uint64 values[2] = {0, UINT64_MAX};
    nlt_uint_vector_build_from_u64(vec, values, 2);
    TEST_ASSERT_EQUAL_UINT8(64, nlt_uint_vector_bits_per_elem(vec));
}

/* --- verify --- */

// 构建后应该通过验证
void test_verify_after_build(void) {
    t_uint64 values[50];
    for (int i = 0; i < 50; i++) {
        values[i] = i * 3;
    }
    nlt_uint_vector_build_from_u64(vec, values, 50);
    TEST_ASSERT_TRUE(nlt_uint_vector_verify(vec));
}

/* --- serialize / deserialize round-trip --- */

// 序列化后反序列化应该得到相同的结果
void test_serialize_deserialize_round_trip(void) {
    t_uint64 values[20];
    for (int i = 0; i < 20; i++) {
        values[i] = i * i;
    }
    nlt_uint_vector_build_from_u64(vec, values, 20);

    FILE *fp = tmpfile();
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_TRUE(nlt_uint_vector_serialize(vec, fp) > 0);

    rewind(fp);
    t_nlt_uint_vector *vec2 = nlt_uint_vector_create();
    TEST_ASSERT_TRUE(nlt_uint_vector_deserialize(vec2, fp) > 0);
    fclose(fp);

    TEST_ASSERT_EQUAL_size_t(nlt_uint_vector_size(vec), nlt_uint_vector_size(vec2));
    TEST_ASSERT_EQUAL_UINT8(nlt_uint_vector_bits_per_elem(vec), nlt_uint_vector_bits_per_elem(vec2));
    TEST_ASSERT_EQUAL_UINT64(nlt_uint_vector_min_val(vec), nlt_uint_vector_min_val(vec2));

    for (t_size i = 0; i < nlt_uint_vector_size(vec); i++) {
        TEST_ASSERT_EQUAL_UINT64(nlt_uint_vector_get(vec, i),
                                  nlt_uint_vector_get(vec2, i));
    }
    nlt_uint_vector_destroy(vec2);
}

/* --- rebuild after clear --- */

// 清空后重新构建应该正常工作
void test_rebuild_after_clear(void) {
    t_uint64 values1[10];
    for (int i = 0; i < 10; i++) {
        values1[i] = i;
    }
    nlt_uint_vector_build_from_u64(vec, values1, 10);
    TEST_ASSERT_EQUAL_size_t(10, nlt_uint_vector_size(vec));

    nlt_uint_vector_clear(vec);
    TEST_ASSERT_EQUAL_size_t(0, nlt_uint_vector_size(vec));

    t_uint64 values2[5] = {0, 10, 20, 30, 40};
    nlt_uint_vector_build_from_u64(vec, values2, 5);
    TEST_ASSERT_EQUAL_size_t(5, nlt_uint_vector_size(vec));
    TEST_ASSERT_EQUAL_UINT64(0, nlt_uint_vector_get(vec, 0));
    TEST_ASSERT_EQUAL_UINT64(40, nlt_uint_vector_get(vec, 4));
}

/* --- Large dataset tests --- */

// 测试1000个元素的构建和访问
void test_large_dataset_1000_elements(void) {
    t_size count = 1000;
    t_uint64 *values = (t_uint64*)malloc(count * sizeof(t_uint64));
    TEST_ASSERT_NOT_NULL(values);

    printf("\n[Large Dataset Test] Building vector with %zu elements...\n", count);

    // 生成测试数据：递增序列
    for (t_size i = 0; i < count; i++) {
        values[i] = i * 7;  // 0, 7, 14, 21, ...
    }

    printf("  Data range: %llu to %llu\n",
           (unsigned long long)values[0],
           (unsigned long long)values[count-1]);

    // 构建向量
    int result = nlt_uint_vector_build_from_u64(vec, values, count);
    printf("  Build result: %d\n", result);
    TEST_ASSERT_EQUAL_INT(0, result);

    // 检查元数据
    printf("  Vector size: %zu\n", nlt_uint_vector_size(vec));
    printf("  Bits per element: %u\n", nlt_uint_vector_bits_per_elem(vec));
    printf("  Min value: %llu\n", (unsigned long long)nlt_uint_vector_min_val(vec));
    printf("  Memory usage: %zu bytes\n", nlt_uint_vector_mem_size(vec));

    TEST_ASSERT_EQUAL_size_t(count, nlt_uint_vector_size(vec));

    // 验证前10个和后10个元素
    printf("  Verifying first 10 elements: ");
    for (t_size i = 0; i < 10; i++) {
        t_uint64 got = nlt_uint_vector_get(vec, i);
        printf("%llu ", (unsigned long long)got);
        TEST_ASSERT_EQUAL_UINT64(values[i], got);
    }
    printf("\n");

    printf("  Verifying last 10 elements: ");
    for (t_size i = count - 10; i < count; i++) {
        t_uint64 got = nlt_uint_vector_get(vec, i);
        printf("%llu ", (unsigned long long)got);
        TEST_ASSERT_EQUAL_UINT64(values[i], got);
    }
    printf("\n");

    // 随机抽样验证
    printf("  Random sampling verification (10 samples):\n");
    for (int i = 0; i < 10; i++) {
        t_size idx = (i * 97) % count;  // 伪随机索引
        t_uint64 got = nlt_uint_vector_get(vec, idx);
        printf("    [%zu] expected=%llu got=%llu %s\n",
               idx,
               (unsigned long long)values[idx],
               (unsigned long long)got,
               (values[idx] == got) ? "true" : "false");
        TEST_ASSERT_EQUAL_UINT64(values[idx], got);
    }

    // 验证完整性
    printf("  Running integrity check...\n");
    TEST_ASSERT_TRUE(nlt_uint_vector_verify(vec));
    printf("  true! Integrity check passed\n");

    free(values);
}

// 测试10000个元素的稀疏数据
void test_large_sparse_dataset(void) {
    t_size count = 10000;
    t_uint64 *values = (t_uint64*)malloc(count * sizeof(t_uint64));
    TEST_ASSERT_NOT_NULL(values);

    printf("\n[Sparse Dataset Test] Building vector with %zu sparse elements...\n", count);

    // 生成稀疏数据：大间隔
    for (t_size i = 0; i < count; i++) {
        values[i] = 1000000 + i * 1000;  // 1000000, 1001000, 1002000, ...
    }

    printf("  Data range: %llu to %llu\n",
           (unsigned long long)values[0],
           (unsigned long long)values[count-1]);

    int result = nlt_uint_vector_build_from_u64(vec, values, count);
    printf("  Build result: %d\n", result);
    TEST_ASSERT_EQUAL_INT(0, result);

    printf("  Vector size: %zu\n", nlt_uint_vector_size(vec));
    printf("  Bits per element: %u\n", nlt_uint_vector_bits_per_elem(vec));
    printf("  Min value: %llu\n", (unsigned long long)nlt_uint_vector_min_val(vec));
    printf("  Memory usage: %zu bytes\n", nlt_uint_vector_mem_size(vec));
    printf("  Compression ratio: %.2f%%\n",
           (100.0 * nlt_uint_vector_mem_size(vec)) / (count * sizeof(t_uint64)));

    // 验证边界
    TEST_ASSERT_EQUAL_UINT64(values[0], nlt_uint_vector_get(vec, 0));
    TEST_ASSERT_EQUAL_UINT64(values[count-1], nlt_uint_vector_get(vec, count-1));

    // 验证中间点
    t_size mid = count / 2;
    printf("  Middle element [%zu]: expected=%llu got=%llu\n",
           mid,
           (unsigned long long)values[mid],
           (unsigned long long)nlt_uint_vector_get(vec, mid));
    TEST_ASSERT_EQUAL_UINT64(values[mid], nlt_uint_vector_get(vec, mid));

    printf("  true! Sparse dataset test passed\n");

    free(values);
}

// 测试get2批量访问性能
void test_large_dataset_get2_batch(void) {
    t_size count = 5000;
    t_uint64 *values = (t_uint64*)malloc(count * sizeof(t_uint64));
    TEST_ASSERT_NOT_NULL(values);

    printf("\n[Batch Access Test] Testing get2 with %zu elements...\n", count);

    for (t_size i = 0; i < count; i++) {
        values[i] = i * 13;
    }

    nlt_uint_vector_build_from_u64(vec, values, count);
    printf("  Vector built: size=%zu, bits=%u\n",
           nlt_uint_vector_size(vec),
           nlt_uint_vector_bits_per_elem(vec));

    // 测试get2批量访问
    printf("  Testing get2 batch access (first 5 pairs):\n");
    for (t_size i = 0; i < 5; i++) {
        t_uint64 out[2];
        nlt_uint_vector_get2(vec, i, out);
        printf("    [%zu,%zu]: (%llu, %llu) expected=(%llu, %llu) %s\n",
               i, i+1,
               (unsigned long long)out[0],
               (unsigned long long)out[1],
               (unsigned long long)values[i],
               (unsigned long long)values[i+1],
               (out[0] == values[i] && out[1] == values[i+1]) ? "true" : "false");
        TEST_ASSERT_EQUAL_UINT64(values[i], out[0]);
        TEST_ASSERT_EQUAL_UINT64(values[i+1], out[1]);
    }

    // 测试边界附近的get2
    printf("  Testing get2 near end:\n");
    t_uint64 out[2];
    nlt_uint_vector_get2(vec, count-2, out);
    printf("    [%zu,%zu]: (%llu, %llu)\n",
           count-2, count-1,
           (unsigned long long)out[0],
           (unsigned long long)out[1]);
    TEST_ASSERT_EQUAL_UINT64(values[count-2], out[0]);
    TEST_ASSERT_EQUAL_UINT64(values[count-1], out[1]);

    printf("  true! Batch access test passed\n");

    free(values);
}

// 测试序列化大数据集
void test_large_dataset_serialization(void) {
    t_size count = 2000;
    t_uint64 *values = (t_uint64*)malloc(count * sizeof(t_uint64));
    TEST_ASSERT_NOT_NULL(values);

    printf("\n[Serialization Test] Testing with %zu elements...\n", count);

    for (t_size i = 0; i < count; i++) {
        values[i] = i * i;  // 平方序列
    }

    nlt_uint_vector_build_from_u64(vec, values, count);
    printf("  Original vector: size=%zu, bits=%u, mem=%zu bytes\n",
           nlt_uint_vector_size(vec),
           nlt_uint_vector_bits_per_elem(vec),
           nlt_uint_vector_mem_size(vec));

    // 序列化
    FILE *fp = tmpfile();
    TEST_ASSERT_NOT_NULL(fp);

    t_ssize written = nlt_uint_vector_serialize(vec, fp);
    printf("  Serialized: %lld bytes written\n", (long long)written);
    TEST_ASSERT_TRUE(written > 0);

    // 反序列化
    rewind(fp);
    t_nlt_uint_vector *vec2 = nlt_uint_vector_create();
    TEST_ASSERT_NOT_NULL(vec2);

    t_ssize read = nlt_uint_vector_deserialize(vec2, fp);
    printf("  Deserialized: %lld bytes read\n", (long long)read);
    TEST_ASSERT_TRUE(read > 0);
    TEST_ASSERT_EQUAL_size_t(written, read);

    fclose(fp);

    // 验证元数据
    printf("  Comparing metadata:\n");
    printf("    Size: %zu vs %zu %s\n",
           nlt_uint_vector_size(vec),
           nlt_uint_vector_size(vec2),
           (nlt_uint_vector_size(vec) == nlt_uint_vector_size(vec2)) ? "true" : "false");
    printf("    Bits: %u vs %u %s\n",
           nlt_uint_vector_bits_per_elem(vec),
           nlt_uint_vector_bits_per_elem(vec2),
           (nlt_uint_vector_bits_per_elem(vec) == nlt_uint_vector_bits_per_elem(vec2)) ? "true" : "false");
    printf("    Min: %llu vs %llu %s\n",
           (unsigned long long)nlt_uint_vector_min_val(vec),
           (unsigned long long)nlt_uint_vector_min_val(vec2),
           (nlt_uint_vector_min_val(vec) == nlt_uint_vector_min_val(vec2)) ? "true" : "false");

    TEST_ASSERT_EQUAL_size_t(nlt_uint_vector_size(vec), nlt_uint_vector_size(vec2));
    TEST_ASSERT_EQUAL_UINT8(nlt_uint_vector_bits_per_elem(vec), nlt_uint_vector_bits_per_elem(vec2));
    TEST_ASSERT_EQUAL_UINT64(nlt_uint_vector_min_val(vec), nlt_uint_vector_min_val(vec2));

    // 抽样验证数据
    printf("  Sampling data verification (20 samples):\n");
    int errors = 0;
    for (int i = 0; i < 20; i++) {
        t_size idx = (i * 101) % count;
        t_uint64 v1 = nlt_uint_vector_get(vec, idx);
        t_uint64 v2 = nlt_uint_vector_get(vec2, idx);
        if (v1 != v2) {
            printf("    [%zu] MISMATCH: %llu vs %llu\n", idx,
                   (unsigned long long)v1, (unsigned long long)v2);
            errors++;
        }
    }
    printf("    %s (%d errors)\n", errors == 0 ? "true! All samples match" : "false! Errors found", errors);
    TEST_ASSERT_EQUAL_INT(0, errors);

    printf("  true! Serialization test passed\n");

    nlt_uint_vector_destroy(vec2);
    free(values);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_create_returns_non_null);
    RUN_TEST(test_clear_on_empty_is_safe);
    RUN_TEST(test_build_from_single_value);
    RUN_TEST(test_build_from_multiple_values);
    RUN_TEST(test_build_from_zero_values);
    RUN_TEST(test_build_from_max_uint64);
    RUN_TEST(test_get2_consecutive_values);
    RUN_TEST(test_bit_width_all_same_values);
    RUN_TEST(test_bit_width_small_range);
    RUN_TEST(test_bit_width_large_range);
    RUN_TEST(test_verify_after_build);
    RUN_TEST(test_serialize_deserialize_round_trip);
    RUN_TEST(test_rebuild_after_clear);

    /* Large dataset tests */
    RUN_TEST(test_large_dataset_1000_elements);
    RUN_TEST(test_large_sparse_dataset);
    RUN_TEST(test_large_dataset_get2_batch);
    RUN_TEST(test_large_dataset_serialization);

    return UNITY_END();
}

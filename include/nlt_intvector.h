#ifndef NLT_INT_VECTOR_H
#define NLT_INT_VECTOR_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <assert.h>
#include "utils.h"

#ifdef __cplusplus
extern "C"
{
#endif

    // 类型定义
    typedef struct nlt_uint_vector t_nlt_uint_vector;
    struct nlt_uint_vector
    {
        t_uint8 *data;         /* 紧凑存储的位数据 */
        t_size data_size;      /* data数组的字节数 */
        t_size size;           /* 元素个数 */
        t_uint8 bits_per_elem; /* 每个元素的位数（1-64） */
        t_uint64 mask;         /* 位掩码，等于 (1ULL << bits_per_elem) - 1 */
        t_uint64 min_val;      /* 最小值（用于差值编码） */
    };

    // 创建空的UintVector
    t_nlt_uint_vector *nlt_uint_vector_create(void);

    // 销毁UintVector并释放内存
    t_void nlt_uint_vector_destroy(t_nlt_uint_vector *vec);

    // 清空UintVector（保留内存）
    t_void nlt_uint_vector_clear(t_nlt_uint_vector *vec);

    /**
     * @brief 从uint64数组构建UintVector（自动优化位宽）
     * @param vec 目标UintVector
     * @param values 源数组
     * @param count 元素个数
     * @return 0成功，-1失败
     */
    t_int32 nlt_uint_vector_build_from_u64(t_nlt_uint_vector *vec,
        t_uint64 *values,
        t_size count);

    // 从uint32数组构建
    t_int32 nlt_uint_vector_build_from_u32(t_nlt_uint_vector *vec,
                                           t_uint32 *values,
                                           t_size count);

    // 获取第idx个元素
    t_uint64 nlt_uint_vector_get(t_nlt_uint_vector *vec, t_size idx);

    // 批量获取2个连续元素（优化版本）
    t_void nlt_uint_vector_get2(t_nlt_uint_vector *vec,
        t_size idx,
        t_uint64 out[2]);

    static inline
    // 获取元素个数
    t_size nlt_uint_vector_size(t_nlt_uint_vector *vec)
    {
        return vec ? vec->size : 0;
    }

    static inline
    // 获取内存占用（字节数）
    t_size nlt_uint_vector_mem_size(t_nlt_uint_vector *vec)
    {
        return vec ? vec->data_size : 0;
    }

    static inline
    //  获取每个元素的位宽
    t_uint8 nlt_uint_vector_bits_per_elem(t_nlt_uint_vector *vec)
    {
        return vec ? vec->bits_per_elem : 0;
    }

    static inline
    // 获取最小值（差值编码的基准）
    t_uint64 nlt_uint_vector_min_val(t_nlt_uint_vector *vec)
    {
        return vec ? vec->min_val : 0;
    }

    /**
     * @brief 序列化到文件
     * @param vec UintVector指针
     * @param fp 文件指针
     * @return 写入的字节数，失败返回-1
     */
    t_ssize nlt_uint_vector_serialize(t_nlt_uint_vector *vec, t_file_handle fp);

    /**
     * @brief 从文件反序列化
     * @param vec 目标UintVector
     * @param fp 文件指针
     * @return 读取的字节数，失败返回-1
     */
    t_ssize nlt_uint_vector_deserialize(t_nlt_uint_vector *vec, t_file_handle fp);

    /**
     * @brief 零拷贝加载（mmap模式）直接使用外部内存，不分配新内存
     * @param vec 目标UintVector
     * @param data 外部内存指针
     * @param size 元素个数
     * @param bits_per_elem 位宽
     * @param min_val 最小值
     * @return 0成功，-1失败
     * @warning 调用者负责管理data的生命周期
     */
    t_int32 nlt_uint_vector_risk_set_data(
        t_nlt_uint_vector* vec,
        t_uint8* data,
        t_size size,
        t_uint8 bits_per_elem,
        t_uint64 min_val
    );

    // =========================内部工具函数 - 位操作辅助 ==========================
    // 未对齐的64位加载
    static inline 
    t_uint64 unaligned_load_u64(t_uint8 *ptr)
    {
        t_uint64 val;
        memcpy(&val, ptr, sizeof(t_uint64));
        return val;
    }

    // 设置指定位的值
    static inline
    t_void set_wire(t_uint8 *data, t_size idx, t_uint8 bits, t_uint64 mask, t_uint64 val)
    {
        assert(val <= mask);
        assert(bits <= 64);

        t_size bit_idx = bits * idx;
        t_size byte_idx = bit_idx / 8;
        t_size bit_offset = bit_idx % 8;

        // 读取当前8字节数据
        t_uint64 old_data = unaligned_load_u64(data + byte_idx);
        // 清除旧值并设置新值
        t_uint64 clear_mask = mask << bit_offset;
        t_uint64 new_data = (old_data & ~clear_mask) | (val << bit_offset);
        // 写回数据
        memcpy(data + byte_idx, &new_data, sizeof(t_uint64));
    }

    static inline t_uint64 fast_get(t_uint8 *data, t_uint8 bits, t_uint64 mask, t_size idx)
    {
        assert(bits <= 58);
        t_size bit_idx = bits * idx;
        t_size byte_idx = bit_idx / 8;
        t_uint64 val = unaligned_load_u64(data + byte_idx);
#if defined(__BMI2__) && (defined(__x86_64__) || defined(_M_x64))
        // 使用BMI2指令加速
        return _bextr_u64(val, bit_idx % 8, bits);
#else
        // 通用实现
        return (val >> (bit_idx % 8)) & mask;
#endif
    }

    // 计算所需位数
    static inline
    t_uint8 compute_uintbits(t_uint64 value)
    {
        if (0 == value)
            return 0;
#if defined(__GNUC__) || defined(__clang__)
        return 64 - __builtin_clzll(value);
#else
    t_uint8 bits = 0;
    while (value)
    {
        value >>= 1;
        bits++;
    }
    return bits;
#endif
    }

    // 计算存储num个元素所需的内存大小（字节）
    static inline
    t_size compute_mem_size(t_uint8 bits, t_size num)
    {
        if (num == 0 || bits == 0)
            return 0;

        /* 计算实际使用的位数 */
        t_size using_bits = (t_size)bits * num;

        /* 转换为字节数（向上取整） */
        t_size using_bytes = (using_bits + 7) / 8;

        /* 额外8字节用于跨字节访问的安全边界 */
        t_size touch_bytes = using_bytes + sizeof(t_uint64) - 1;

        /* 16字节对齐（提高缓存性能） */
        t_size aligned_bytes = (touch_bytes + 15) & ~(t_size)15;

        return aligned_bytes;
    }

    // 初始化为空
    static inline
    void nullize(t_nlt_uint_vector *vec)
    {
        vec->data = NULL;
        vec->data_size = 0;
        vec->bits_per_elem = 0;
        vec->size = 0;
        vec->mask = 0;
        vec->min_val = 0;
    }

    /* ============================================================================
     * 高级API - BMI2指令优化（可选）
     * ============================================================================ */

#if defined(__BMI2__) && (defined(__x86_64__) || defined(_M_X64))
#include <immintrin.h>

    /**
     * @brief 使用BMI2指令的快速get（Intel Haswell+）
     *
     * 使用_bextr_u64指令提取位字段，比移位+掩码快
     */
    t_uint64 nlt_uint_vector_get_bmi2(
        t_nlt_uint_vector *vec,
        t_size idx)
    {
        assert(idx < vec->size);
        assert(vec->bits_per_elem <= 64);

        t_size bit_offset = (t_size)vec->bits_per_elem * idx;
        t_size byte_offset = bit_offset / 8;

        /* 读取8字节（未对齐） */
        t_uint64 raw_data;
        memcpy(&raw_data, vec->data + byte_offset, sizeof(t_uint64));

        /* 使用BMI2指令提取位字段 */
        t_uint64 wire_val = _bextr_u64(raw_data, bit_offset % 8, vec->bits_per_elem);

        return wire_val + vec->min_val;
    }
#endif

    // 打印UintVector的统计信息
    t_void nlt_uint_vector_print_stats(t_nlt_uint_vector *vec, FILE *fp);

    // 验证UintVector的完整性
    t_bool nlt_uint_vector_verify(t_nlt_uint_vector *vec);

#ifdef __cplusplus
}
#endif

#endif /* NLT_INT_VECTOR_H */
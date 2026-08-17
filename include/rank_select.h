#ifndef RANK_SELECT_H
#define RANK_SELECT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include "utils.h"

#ifdef __cplusplus
extern "C"
#endif

#define NLT_RS_LINE_BITS 256u  // 每个块的位数
#define NLT_RS_LINE_WORDS 4u  // 每个块的64位字数
#define NLT_RS_LINE_BYTES 32u  // 每个块的字节数

#define NLT_RS_SELECT_SAMPLE 4096u  // select的采样间隔：每4096个1（或0）采样一次

/* ================================== 数据结构 ====================================*/
// IL的一个256位块
typedef struct nlt_rs_line t_rs_line;
struct nlt_rs_line
{
    t_uint32 rlev1;  // 一级秩：该块起始位置前 1 的数量
    t_uint8 rlev2[4];  //二级秩：块内每个64位字的局部秩
    t_uint64 bits[4];  //256位的实际位数据
    t_uint8 padding[24]; // 填充到64字节以优化缓存性能
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((aligned(64)))
#elif defined(_MSC_VER)
__declspec(align(64))
#endif
;  // 共64字节，缓存行对齐

// Rank-Select结构
typedef struct nlt_rank_select t_rank_select;
struct nlt_rank_select
{
    t_rs_line *lines; // 块数组，大小=ceil(num_bits / 256)

    t_uint32* sel0_cache;  // select0的加速缓存
    t_uint32* sel1_cache;  // select1的加速缓存

    t_size num_bits;  // 位总数
    t_size num_lines; // 块总数
    t_size max_rank0;  // 0的总数
    t_size max_rank1;  // 1的总数
    t_bool has_sel0_cache; // 是否构建select0缓存
    t_bool has_sel1_cache; // 是否构建select1缓存
    t_bool is_mmap;  // 是否位mmap模式
};

// 创建空的Rank-Select结构
t_rank_select* rs_create(t_void);

// 销毁 RankSelect，释放所有内存
t_void rs_destroy(t_rank_select* rs);


// 清空，重置为空状态
t_void rs_clear(t_rank_select* rs);

// 从 0/1 数组构建位向量
t_int32 re_build_from_bits(t_rank_select* rs, 
    t_uint8* bits, 
    t_size count);

// 逐位追加
t_int32 rs_push_back(t_rank_select* rs, t_bool bit);

// 构建select/rank 加速缓存
t_int32 rs_build_cache(t_rank_select* rs,t_bool speed_select0, t_bool speed_select1);

// rank1(bitpos)：[0, bitpos) 范围内 1 的个数  
t_size rs_rank1(t_rank_select* rs, t_size bitpos);

// rank0(bitpos)：[0, bitpos) 范围内0的个数  
t_size rs_rank0(t_rank_select* rs,t_size bitpos);

// select0(id)：第 id 个 0 的位置（0-based） 
t_size rs_select0(t_rank_select* rs, t_size id);

// select1(id)：第 id 个 1 的位置（0-based） 
t_size rs_select1(t_rank_select* rs, t_size id);

// 第 i 位是否为 1  
static inline
t_bool rs_is1(t_rank_select* rs, t_size idx)
{
    t_size line_idx = idx / NLT_RS_LINE_BITS;
    t_size bit_idx = idx % 64;
    t_size word_idx = (idx % NLT_RS_LINE_BITS) / 64;
    return (rs->lines[line_idx].bits[word_idx] >> bit_idx) & 1u;
}

// 第 i 位是否为 0
static inline
t_bool rs_is0(t_rank_select* rs, t_size idx)
{
    return !rs_is1(rs, idx);
}

t_void rs_set1(t_rank_select *rs, t_size pos);

// 从 bitpos 开始连续 1 的长度 
t_size rs_seq_len1(t_rank_select* rs, t_size idx);

// 从 bitpos 开始连续 0 的长度
t_size rs_seq_len0(t_rank_select* rs, t_size idx);

//  获取 1 的总数
static inline
t_size rs_max_rank1(t_rank_select* rs)
{
    return rs ? rs->max_rank1:0;
}

// 获取 0 的总数
static inline
t_size rs_max_rank0(t_rank_select* rs)
{
    return rs ? rs->max_rank0:0;
}

// 获取位向量总数
static inline
t_size rs_size(t_rank_select* rs)
{
    return rs ? rs->num_bits:0;
}

// 获取原始位数据指针
t_void* rs_data(t_rank_select* rs);

// 获取序列化需要的内存大下(只包含位数据和秩缓存，不包含 select 缓存) 
t_size rs_mem_size(t_rank_select* rs);

// 序列化到文件
t_ssize rs_serialize(t_rank_select* rs, t_file_handle fp);

// 反序列化
t_ssize rs_deserialize(t_rank_select* rs, t_file_handle fp);

// 零拷贝加载（mmap模式）
t_int32 rs_risk_mmap_from(t_rank_select* rs, void* base, t_size length);

// 打印统计信息
t_void rs_print_stats(t_rank_select* rs, FILE* fp);

// 验证数据完整性
t_bool rs_verify(t_rank_select* rs);

#endif /* RANK_SELECT_H*/
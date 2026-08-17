/**
 * @file nlt_trie.c
 * @brief NestLoudsTrie 核心实现
 * 基于 ToplingZip nest_louds_trie.cpp 的完整实现
 */

#include "nlt_trie.h"
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <ctype.h>
#include <math.h>

#ifdef _DEBUG
#define MAX_FRAG 6
#else
#define MAX_FRAG 253
#endif
#define MAX_SHORT_STR_LEN 3
#define NestLoudsTrie_EnableDelim

/* ============================================================================
 * 内部辅助函数声明
 * ============================================================================ */

/* zpath字符串结构 */
typedef struct zpath_str t_zpath_str;
struct zpath_str{
    t_uint8* str;
    t_size len;
    t_size seq_id; 
};

typedef struct self_trie_out t_self_trie_out;
struct self_trie_out {
    t_uint8* label;
    t_size label_size;
    t_zpath_str* zpaths;
    t_size zpath_count;
    t_uint8* zpath_pool;
    t_size zpath_pool_size;
};

typedef struct core_build_result t_core_build_result;
struct core_build_result {
    t_uint64* link_vals;
    t_size link_count;
    t_uint8* core_data;
    t_size core_size;
    t_uint8 core_len_bits;
    t_size core_len_mask;
    t_uint8 core_min_len;
    t_uint64 core_max_link_val;
};

typedef struct zpath_build_entry t_zpath_build_entry;
struct zpath_build_entry {
    t_zpath_str z;
    t_size old_offset;
};

static void core_build_result_clear(t_core_build_result *core) {
    if (!core) return;
    free(core->link_vals);
    free(core->core_data);
    memset(core, 0, sizeof(*core));
}

// 构建辅助函数
t_int32 build_self_trie_tpl(t_nlt_trie *trie,
                        t_uint8 **keys,
                        t_size  *key_lens,
                        t_size  *seq_ids,
                        t_size   count,
                        t_size   curNestLevel,
                        t_nlt_config *config,
                        t_self_trie_out *out,
                        t_size  *out_link_vec);

t_int32 build_self_trie(t_nlt_trie *trie,
                        t_uint8 **keys,
                        t_size  *key_lens,
                        t_size  *seq_ids,
                        t_size   count,
                        t_size   curNestLevel,
                        t_nlt_config *config,
                        t_self_trie_out *out,
                        t_size  *out_link_vec);

// 构建核心池
static t_int32 build_core_no_reverse_keys(t_nlt_trie *trie,
                        t_zpath_str* zpath,
                        t_size zpath_count,
                        t_nlt_config *config,
                        t_core_build_result *out_core,
                        t_bool reverse_bytes);

t_int32 build_core(t_nlt_trie *trie,
                   t_zpath_str* zpath,
                   t_size zpath_count,
                   t_nlt_config *config,
                   t_uint8 *label,
                   t_size label_size);

// 构建混合核心链接
t_int32 build_mixed(t_nlt_trie *trie,
                    t_zpath_str *zpath,
                    t_size zpath_count,
                    t_nlt_config *config,
                    t_size curNestLevel,
                    t_uint8 *label,
                    t_size label_size);

t_int32 build_nested(t_nlt_trie *trie,
                     t_zpath_str *zpaths,
                     t_size zpath_count,
                     t_nlt_config *config,
                     t_size curNestLevel,
                     t_uint8 *label,
                     t_size label_size);

t_int32 build_strpool_loop(t_nlt_trie *trie,
                           t_uint8 **keys,
                           t_size  *key_lens,
                           t_size  *seq_ids,
                           t_size   count,
                           t_size   curNestLevel,
                           t_nlt_config *config,
                           t_size  *out_link_vec);

static t_int32 build_strpool_loop_from_zpaths(t_nlt_trie *trie,
                           t_zpath_str *zpaths,
                           t_size zpath_count,
                           t_size curNestLevel,
                           t_nlt_config *config,
                           t_size *out_link_vec);

static t_int32 nlt_trie_build_term_from_link_vec(t_nlt_trie *trie,
                                                 const t_size *link_vec,
                                                 t_size count);

// 构建链接向量
t_int32 build_link(t_nlt_trie* trie, t_uint64* link_vals, t_size link_count,
                   t_uint8 *label, t_size label_size,
                   const t_core_build_result *core);

// 查询辅助函数
t_size state_move_fast(t_nlt_trie *trie,
                       t_uint8 ch,
                       t_size child0,
                       t_size lcount);

// 字符串比较函数，用于去重
t_int32 zpath_compare(const t_void *a,const t_void *b)
{
    t_zpath_str *zpath_a = (t_zpath_str *)a;
    t_zpath_str *zpath_b = (t_zpath_str *)b;
    t_size min_len = zpath_a->len < zpath_b->len ? zpath_a->len : zpath_b->len;
    t_int32 cmp = memcmp(zpath_a->str, zpath_b->str, min_len);
    if (0 != cmp)
        return cmp;
    return (zpath_a->len < zpath_b->len) ? -1 : (zpath_a->len > zpath_b->len) ? 1
                                                                              : 0;
}

static void reverse_zpaths(t_zpath_str *zpaths, t_size count) {
    for (t_size i = 0; i < count / 2; ++i) {
        t_zpath_str tmp = zpaths[i];
        zpaths[i] = zpaths[count - 1 - i];
        zpaths[count - 1 - i] = tmp;
    }
}

static t_size nlt_next_prime(t_size n)
{
    static const t_size primes[] = {
        5, 11, 19, 37, 53, 97, 193, 389,
        769, 1543, 3079, 6151, 12289, 24593, 49157, 98317,
        196613, 393241, 786433, 1572869, 3145739, 6291469,
        12582917, 25165843, 50331653, 100663319, 201326611,
        402653189, 805306457, 1610612741, 3221225473ULL,
        4294967291ULL
    };
    t_size lo = 0, hi = sizeof(primes) / sizeof(primes[0]);
    while (lo < hi) {
        t_size mid = lo + (hi - lo) / 2;
        if (primes[mid] < n) lo = mid + 1;
        else hi = mid;
    }
    return primes[lo < sizeof(primes) / sizeof(primes[0]) ? lo :
                  sizeof(primes) / sizeof(primes[0]) - 1];
}

static t_uint32 nlt_binary_to_int_high3(const t_uint8 *p)
{
    t_uint32 val = 0;
    memcpy(&val, p, 3);
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && \
    __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return val;
#else
    return val << 8;
#endif
}

static t_uint32 nlt_unaligned_load_u32(const t_uint8 *p)
{
    t_uint32 val;
    memcpy(&val, p, sizeof(val));
    return val;
}

static t_uint32 *nlt_alloc_u32_filled(t_size count, t_uint32 value)
{
    if (count == 0) count = 1;
    if (count > SIZE_MAX / sizeof(t_uint32)) return NULL;
    t_uint32 *p = (t_uint32 *)malloc(count * sizeof(t_uint32));
    if (!p) return NULL;
    for (t_size i = 0; i < count; ++i) p[i] = value;
    return p;
}

static void nlt_fill_u32(t_uint32 *p, t_size count, t_uint32 value)
{
    for (t_size i = 0; i < count; ++i) p[i] = value;
}

static t_int32 zpath_compare_offset_len_desc(const t_void *a, const t_void *b)
{
    const t_zpath_str *za = (const t_zpath_str *)a;
    const t_zpath_str *zb = (const t_zpath_str *)b;
    uintptr_t pa = (uintptr_t)za->str;
    uintptr_t pb = (uintptr_t)zb->str;
    if (pa != pb) return pa < pb ? -1 : 1;
    if (za->len != zb->len) return za->len > zb->len ? -1 : 1;
    return (za->seq_id > zb->seq_id) - (za->seq_id < zb->seq_id);
}

static t_int32 compress_core_level_1(t_zpath_str *zpaths,
                                     t_size zpath_count,
                                     t_uint8 **pool,
                                     t_size *pool_size)
{
    qsort(zpaths, zpath_count, sizeof(t_zpath_str), zpath_compare);
    reverse_zpaths(zpaths, zpath_count);

    t_size reserve = *pool_size + 3;
    t_uint8 *new_pool = (t_uint8 *)malloc(reserve ? reserve : 1);
    if (!new_pool) return NLT_ERR_OOM;

    t_size offset = 0;
    for (t_size i = 0; i < zpath_count; ++i) {
        if (zpaths[i].len) {
            memcpy(new_pool + offset, zpaths[i].str, zpaths[i].len);
        }
        zpaths[i].str = new_pool + offset;
        offset += zpaths[i].len;
    }

    if (zpath_count > 0) {
        offset = zpaths[0].len;
        for (t_size i = 1; i < zpath_count; ++i) {
            t_size curlen = zpaths[i].len;
            if (zpaths[i - 1].len >= curlen &&
                (curlen == 0 || memcmp(zpaths[i].str, zpaths[i - 1].str, curlen) == 0)) {
                zpaths[i].str = zpaths[i - 1].str;
            } else {
                if (curlen) memmove(new_pool + offset, zpaths[i].str, curlen);
                zpaths[i].str = new_pool + offset;
                offset += curlen;
            }
        }
    }

    memset(new_pool + offset, 0, reserve > offset ? (reserve - offset < 3 ? reserve - offset : 3) : 0);
    free(*pool);
    *pool = new_pool;
    *pool_size = offset;
    reverse_zpaths(zpaths, zpath_count);
    return NLT_OK;
}

static t_int32 compress_core_level_2(t_zpath_str *zpaths,
                                     t_size zpath_count,
                                     t_uint8 **pool,
                                     t_size *pool_size,
                                     t_size pool_capacity)
{
    t_uint8 *p = *pool;
    t_size old_size = *pool_size;
    t_size nBucket_sz = nlt_next_prime(old_size ? old_size : 1);
    if (pool_capacity < old_size) pool_capacity = old_size;
    if (pool_capacity > UINT32_MAX || nBucket_sz > UINT32_MAX)
        return NLT_ERR_INVALID;

    t_uint32 nBucket = (t_uint32)nBucket_sz;
    t_uint32 *bucket = nlt_alloc_u32_filled(nBucket, UINT32_MAX);
    t_uint32 *hhlink = nlt_alloc_u32_filled(pool_capacity ? pool_capacity : 1, UINT32_MAX);
    t_uint8 *src1 = (t_uint8 *)malloc(old_size ? old_size : 1);
    t_uint8 *src2 = NULL;
    if (!bucket || !hhlink || !src1) {
        free(bucket);
        free(hhlink);
        free(src1);
        return NLT_ERR_OOM;
    }
    if (old_size) memcpy(src1, p, old_size);

    t_size zippedSize = 0;
    t_size prevOldPos = (t_size)-1;
    qsort(zpaths, zpath_count, sizeof(t_zpath_str), zpath_compare_offset_len_desc);
    for (t_size i = 0; i < zpath_count; ++i) {
        t_size len = zpaths[i].len;
        t_size pos = (t_size)(zpaths[i].str - p);
        if (pos == prevOldPos && i > 0 && len <= zpaths[i - 1].len) {
            zpaths[i].str = zpaths[i - 1].str;
            continue;
        }
        prevOldPos = pos;

        if (len < 3) {
            if (len > pool_capacity - zippedSize) goto Level2Invalid;
            if (len) memmove(p + zippedSize, src1 + pos, len);
            zpaths[i].str = p + zippedSize;
            zippedSize += len;
            continue;
        }

        if (len <= 3) {
            t_size hashMod = nlt_binary_to_int_high3(src1 + pos) % nBucket;
            t_uint32 *pHit = &bucket[hashMod];
            while (UINT32_MAX != *pHit) {
                t_size hit = *pHit;
                if (hit + 3 <= zippedSize && memcmp(p + hit, src1 + pos, 3) == 0) {
                    zpaths[i].str = p + hit;
                    if (zippedSize < hit + 3) zippedSize = hit + 3;
                    goto Level2Pass1Found3;
                }
                pHit = &hhlink[hit];
            }
            if (zippedSize >= pool_capacity) goto Level2Invalid;
            *pHit = (t_uint32)zippedSize;
        } else {
            if (len > pool_capacity - zippedSize) goto Level2Invalid;
            for (t_size j = 0; j < len - 2; ++j) {
                t_size hashMod = nlt_binary_to_int_high3(src1 + pos + j) % nBucket;
                t_uint32 *pHit = &bucket[hashMod];
                while (UINT32_MAX != *pHit) {
                    t_size hit = *pHit;
                    if (hit + 3 <= zippedSize && memcmp(p + hit, src1 + pos, 3) == 0)
                        goto Level2Pass1Found3N;
                    pHit = &hhlink[hit];
                }
                if (zippedSize + j >= pool_capacity) goto Level2Invalid;
                *pHit = (t_uint32)(zippedSize + j);
Level2Pass1Found3N:
                ;
            }
        }
        zpaths[i].str = p + zippedSize;
        if (len > pool_capacity - zippedSize) goto Level2Invalid;
        memmove(p + zippedSize, src1 + pos, len);
        zippedSize += len;
Level2Pass1Found3:
        ;
    }

    nlt_fill_u32(bucket, nBucket, UINT32_MAX);
    nlt_fill_u32(hhlink, zippedSize, UINT32_MAX);
    *pool_size = zippedSize;
    src2 = (t_uint8 *)malloc(zippedSize ? zippedSize : 1);
    if (!src2) goto Level2Invalid;
    if (zippedSize) memcpy(src2, p, zippedSize);

    t_size prevMaxLen = 0;
    t_size prevNewPos = (t_size)-1;
    prevOldPos = *pool_size;
    zippedSize = 0;
    qsort(zpaths, zpath_count, sizeof(t_zpath_str), zpath_compare_offset_len_desc);

    for (t_size i = 0; i < zpath_count; ++i) {
        t_size len = zpaths[i].len;
        t_size pos = (t_size)(zpaths[i].str - p);
        if (pos >= prevOldPos &&
            pos - prevOldPos <= prevMaxLen &&
            len <= prevMaxLen - (pos - prevOldPos)) {
            zpaths[i].str = p + prevNewPos + (pos - prevOldPos);
            continue;
        }
        if (len < 3) {
            if (len > pool_capacity - zippedSize) goto Level2Invalid;
            if (len) memmove(p + zippedSize, src2 + pos, len);
            zpaths[i].str = p + zippedSize;
            zippedSize += len;
            continue;
        }
        if (len == 3) {
            if (len > pool_capacity - zippedSize) goto Level2Invalid;
            zpaths[i].str = p + zippedSize;
            memmove(p + zippedSize, src2 + pos, 3);
            zippedSize += 3;
            continue;
        }

        const t_size maxZipLen = 8;
        t_size prefixLen = len < maxZipLen ? len : maxZipLen;
        if (len <= maxZipLen) {
            t_size hashMod = nlt_unaligned_load_u32(src2 + pos) % nBucket;
            t_uint32 *pHit = &bucket[hashMod];
            while (UINT32_MAX != *pHit) {
                t_size hit = *pHit;
                if (hit + len <= zippedSize && memcmp(p + hit, src2 + pos, len) == 0) {
                    zpaths[i].str = p + hit;
                    goto Level2Pass2Found4;
                }
                pHit = &hhlink[hit];
            }
            if (zippedSize >= pool_capacity) goto Level2Invalid;
            *pHit = (t_uint32)zippedSize;
        }
        for (t_size j = (len <= maxZipLen) ? 1 : 0; j < len - 3; ++j) {
            t_size hashMod = nlt_unaligned_load_u32(src2 + pos + j) % nBucket;
            t_uint32 *pHit = &bucket[hashMod];
            while (UINT32_MAX != *pHit) {
                t_size hit = *pHit;
                if (hit + prefixLen <= zippedSize &&
                    memcmp(p + hit, src2 + pos + j, prefixLen) == 0)
                    goto Level2Pass2FoundPrefixLen;
                pHit = &hhlink[hit];
            }
            if (zippedSize + j >= pool_capacity) goto Level2Invalid;
            *pHit = (t_uint32)(zippedSize + j);
Level2Pass2FoundPrefixLen:
            ;
        }
        prevMaxLen = len;
        prevOldPos = pos;
        prevNewPos = zippedSize;
        zpaths[i].str = p + zippedSize;
        if (len > pool_capacity - zippedSize) goto Level2Invalid;
        memmove(p + zippedSize, src2 + pos, len);
        zippedSize += len;
Level2Pass2Found4:
        ;
    }

    *pool_size = zippedSize;
    free(bucket);
    free(hhlink);
    free(src1);
    free(src2);
    return NLT_OK;

Level2Invalid:
    free(bucket);
    free(hhlink);
    free(src1);
    free(src2);
    return NLT_ERR_INVALID;
}

static void nlt_hash_insert_head3(const t_uint8 *pool,
                                  t_uint32 *bucket,
                                  t_uint32 *hhlink,
                                  t_uint32 nBucket,
                                  t_size beg,
                                  t_size end,
                                  t_size cmp_pos,
                                  t_size limit)
{
    for (t_size k = beg; k < end && k + 3 <= limit; ++k) {
        t_size hashMod = nlt_binary_to_int_high3(pool + k) % nBucket;
        t_size hit = bucket[hashMod];
        while (UINT32_MAX != hit) {
            if (hit + 3 <= limit && memcmp(pool + hit, pool + cmp_pos, 3) == 0)
                goto FoundInsert3;
            hit = hhlink[hit];
        }
        hhlink[k] = bucket[hashMod];
        bucket[hashMod] = (t_uint32)k;
FoundInsert3:
        ;
    }
}

static void nlt_hash_insert_head4(const t_uint8 *pool,
                                  t_uint32 *bucket,
                                  t_uint32 *hhlink,
                                  t_uint32 nBucket,
                                  t_size beg,
                                  t_size end,
                                  t_size limit)
{
    for (t_size k = beg; k < end && k + 4 <= limit; ++k) {
        t_size hashMod = nlt_unaligned_load_u32(pool + k) % nBucket;
        hhlink[k] = bucket[hashMod];
        bucket[hashMod] = (t_uint32)k;
    }
}

static t_int32 compress_core_level_3(t_zpath_str *zpaths,
                                     t_size zpath_count,
                                     t_uint8 **pool,
                                     t_size *pool_size,
                                     t_size pool_capacity)
{
    t_uint8 *p = *pool;
    t_size old_size = *pool_size;
    t_size nBucket_sz = nlt_next_prime(old_size ? old_size : 1);
    if (pool_capacity < old_size) pool_capacity = old_size;
    if (pool_capacity > UINT32_MAX || nBucket_sz > UINT32_MAX)
        return NLT_ERR_INVALID;

    t_uint32 nBucket = (t_uint32)nBucket_sz;
    t_uint32 *bucket3 = nlt_alloc_u32_filled(nBucket, UINT32_MAX);
    t_uint32 *bucket4 = nlt_alloc_u32_filled(nBucket, UINT32_MAX);
    t_uint32 *hhlink3 = nlt_alloc_u32_filled(pool_capacity ? pool_capacity : 1, UINT32_MAX);
    t_uint32 *hhlink4 = nlt_alloc_u32_filled(pool_capacity ? pool_capacity : 1, UINT32_MAX);
    t_uint8 *src = (t_uint8 *)malloc(old_size ? old_size : 1);
    if (!bucket3 || !bucket4 || !hhlink3 || !hhlink4 || !src) {
        free(bucket3);
        free(bucket4);
        free(hhlink3);
        free(hhlink4);
        free(src);
        return NLT_ERR_OOM;
    }
    if (old_size) memcpy(src, p, old_size);

    t_size zippedSize = 0;
    t_size prevOldPos = (t_size)-1;
    /* Keep the same old-offset invariant before the in-place level3 pass. */
    qsort(zpaths, zpath_count, sizeof(t_zpath_str), zpath_compare_offset_len_desc);
    for (t_size i = 0; i < zpath_count; ++i) {
        t_size len = zpaths[i].len;
        t_size pos = (t_size)(zpaths[i].str - p);
        if (pos == prevOldPos && i > 0 && len <= zpaths[i - 1].len) {
            zpaths[i].str = zpaths[i - 1].str;
            continue;
        }
        prevOldPos = pos;

        if (len < 3) {
            if (len > pool_capacity - zippedSize) goto Level3Invalid;
            if (len) memmove(p + zippedSize, src + pos, len);
            zpaths[i].str = p + zippedSize;
            zippedSize += len;
            continue;
        }

        if (len < 4) {
            t_size hashMod = nlt_binary_to_int_high3(src + pos) % nBucket;
            t_uint32 *pHit = &bucket3[hashMod];
            while (UINT32_MAX != *pHit) {
                t_size hit = *pHit;
                if (hit + 3 <= zippedSize && memcmp(p + hit, src + pos, 3) == 0) {
                    zpaths[i].str = p + hit;
                    if (zippedSize < hit + 3) zippedSize = hit + 3;
                    goto Level3Found;
                }
                pHit = &hhlink3[hit];
            }
            if (len > pool_capacity - zippedSize) goto Level3Invalid;
            memmove(p + zippedSize, src + pos, 3);
            pos = zippedSize;
            zpaths[i].str = p + pos;
            *pHit = (t_uint32)pos;
        } else {
            t_size hashMod = nlt_unaligned_load_u32(src + pos) % nBucket;
            t_uint32 *pHit = &bucket4[hashMod];
            while (UINT32_MAX != *pHit) {
                t_size hit = *pHit;
                if (hit + len <= zippedSize &&
                    memcmp(p + hit, src + pos, len) == 0) {
                    zpaths[i].str = p + hit;
                    if (zippedSize < hit + len) zippedSize = hit + len;
                    goto Level3Found;
                }
                pHit = &hhlink4[hit];
            }
            if (len > pool_capacity - zippedSize) goto Level3Invalid;
            memmove(p + zippedSize, src + pos, len);
            pos = zippedSize;
            zpaths[i].str = p + pos;
            *pHit = (t_uint32)pos;

            nlt_hash_insert_head3(p, bucket3, hhlink3, nBucket,
                                  pos, pos + len - 2, pos, pool_capacity);
            nlt_hash_insert_head4(p, bucket4, hhlink4, nBucket,
                                  pos + 1, pos + len - 3, pool_capacity);
            if (i) {
                if (pos >= 2)
                    nlt_hash_insert_head3(p, bucket3, hhlink3, nBucket,
                                          pos - 2, pos, pos, pool_capacity);
                if (pos >= 3)
                    nlt_hash_insert_head4(p, bucket4, hhlink4, nBucket,
                                          pos - 3, pos, pool_capacity);
            }
        }
        zippedSize += len;
Level3Found:
        ;
    }

    *pool_size = zippedSize;
    free(bucket3);
    free(bucket4);
    free(hhlink3);
    free(hhlink4);
    free(src);
    return NLT_OK;

Level3Invalid:
    free(bucket3);
    free(bucket4);
    free(hhlink3);
    free(hhlink4);
    free(src);
    return NLT_ERR_INVALID;
}

/*
 * level 2/3 分别移植 SortableStrVec::compress_strpool_level_2/3。
 */
t_int32 compress_core(t_zpath_str *zpaths,
                      t_size zpath_count,
                      t_uint8 **pool,
                      t_size *pool_size,
                      t_int32 compress_level)
{
    if (!zpaths || !pool || !pool_size) return NLT_ERR_INVALID;
    if (compress_level <= 0 || zpath_count == 0) return NLT_OK;

    t_size pool_capacity = *pool_size;
    t_int32 ret = compress_core_level_1(zpaths, zpath_count, pool, pool_size);
    if (ret != NLT_OK || compress_level == 1)
        return ret;
    if (compress_level == 2)
        return compress_core_level_2(zpaths, zpath_count, pool, pool_size,
                                     pool_capacity);
    return compress_core_level_3(zpaths, zpath_count, pool, pool_size,
                                 pool_capacity);
}


t_uint8 label_first_byte_nested(t_nlt_trie *trie, t_size node_id);

static inline t_uint64 nlt_trie_get_link_val_impl(t_nlt_trie* trie, t_size node_id);


t_size find_first_non_empty(t_size* key_lens,t_size count)
{
    t_size i = 0;
    while (i < count && key_lens[i] == 0) {
        i++;
    }
    return i;
}

/* popcount_trail - 计算64位整数中从低位到指定位置的1的个数 */
t_size popcount_trail(t_uint64 w, t_size pos)
{
    if (pos == 0) return 0;
    if (pos >= 64) {
#if defined(__GNUC__) || defined(__clang__)
        return (t_size)__builtin_popcountll(w);
#elif defined(_MSC_VER)
        return (t_size)__popcnt64(w);
#else
        t_size count = 0;
        while (w) { count += w & 1; w >>= 1; }
        return count;
#endif
    }
    // 创建掩码，保留 pos 位之前的所有位
    t_uint64 mask = (1ULL << pos) - 1;
    t_uint64 masked = w & mask;

    /* 使用内置函数计算 */
#if defined(__GNUC__) || defined(__clang__)
    return (t_size)__builtin_popcountll(masked);
#elif defined(_MSC_VER)
    return (t_size)__popcnt64(masked);
#else
    /* 软件实现 */
    t_size count = 0;
    while (masked)
    {
        count += masked & 1;
        masked >>= 1;
    }
    return count;
#endif
}

static t_size uint_select1_local(t_uint64 word, t_size ith) {
    for (t_size i = 0; i < 64; ++i) {
        if ((word >> i) & 1ULL) {
            if (ith == 0) return i;
            ith--;
        }
    }
    return 64;
}

static t_size ctz64_local(t_uint64 word) {
    if (!word) return 64;
#if defined(__GNUC__) || defined(__clang__)
    return (t_size)__builtin_ctzll(word);
#elif defined(_MSC_VER)
    unsigned long idx;
    _BitScanForward64(&idx, word);
    return (t_size)idx;
#else
    t_size n = 0;
    while (((word >> n) & 1ULL) == 0) n++;
    return n;
#endif
}

static t_uint8 nlt_trie_fast_label_at(t_nlt_trie *trie, t_size node_id) {
    if (!trie || node_id == 0 || node_id >= trie->m_total_states) return 0;
    t_size parent = nlt_trie_get_parent(trie, node_id);
    if (parent == NLT_NIL_STATE) return 0;
    t_size bitpos = rs_select0(trie->m_louds, parent);
    t_size child0 = bitpos - parent;
    t_size lcount = rs_seq_len1(trie->m_louds, bitpos + 1);
    t_size nth = node_id - child0;
    if (nth >= lcount) return 0;
    const t_uint8 *label = trie->m_label_data + child0;
    if (lcount < 36) return label[nth];

    if (nth < label[2]) {
        if (nth < label[1])
            return (t_uint8)(uint_select1_local(unaligned_load_u64((t_uint8*)label + 4), nth));
        return (t_uint8)(64 + uint_select1_local(unaligned_load_u64((t_uint8*)label + 12), nth - label[1]));
    }
    if (nth < label[3])
        return (t_uint8)(128 + uint_select1_local(unaligned_load_u64((t_uint8*)label + 20), nth - label[2]));
    return (t_uint8)(192 + uint_select1_local(unaligned_load_u64((t_uint8*)label + 28), nth - label[3]));
}

static t_int32 nlt_trie_build_fastlabel_bitmap(t_nlt_trie *trie) {
    if (!trie || !trie->m_use_fast_label || !trie->m_label_data) return 0;
    for (t_size parent = 0; parent < trie->m_total_states; ++parent) {
        t_size bitpos = rs_select0(trie->m_louds, parent);
        t_size child0 = bitpos - parent;
        t_size lcount = rs_seq_len1(trie->m_louds, bitpos + 1);
        if (lcount < 36) continue;
        if (child0 + lcount > trie->m_total_states) return -1;

        t_uint64 bits[4] = {0, 0, 0, 0};
        t_uint8 *label = trie->m_label_data + child0;
        for (t_size i = 0; i < lcount; ++i) {
            t_uint8 ch = label[i];
            bits[ch / 64] |= 1ULL << (ch % 64);
        }
        t_size pc = 0;
        for (t_size i = 0; i < 4; ++i) {
            label[i] = (t_uint8)pc;
            pc += popcount_trail(bits[i], 64);
        }
        if (pc != lcount) return -1;
        memcpy(label + 4, bits, sizeof(bits));
        for (t_size i = 36; i < lcount; ++i) {
            label[i] = 0;
        }
    }
    return 0;
}

/* ============================================================================
 * 生命周期管理
 * ============================================================================ */
t_nlt_trie *nlt_trie_create(t_bool use_fast_label)
{
    t_nlt_trie* trie = (t_nlt_trie*)calloc(1,sizeof(t_nlt_trie));
    if(NULL == trie) return NULL;

    trie->m_louds = rs_create();
    trie->m_is_link = rs_create();
    trie->m_is_term = rs_create();
    trie->m_next_link = nlt_uint_vector_create();
    if (!trie->m_louds || !trie->m_is_link || !trie->m_is_term || !trie->m_next_link) {
        nlt_trie_destroy(trie);
        return NULL;
    }
    trie->m_use_fast_label = use_fast_label ? 1 : 0;
    trie->m_owns_memory = true;

    return trie;
}

t_void nlt_trie_destroy(t_nlt_trie *trie)
{
    if(NULL == trie) return;
    rs_destroy(trie->m_louds);
    rs_destroy(trie->m_is_link);
    rs_destroy(trie->m_is_term);
    nlt_uint_vector_destroy(trie->m_next_link);

    if (trie->m_owns_memory && trie->m_label_data) {
        free(trie->m_label_data);
    }

    if (trie->m_next_trie) {
        nlt_trie_destroy(trie->m_next_trie);
    }

    free(trie->m_layer_id_rank);
    free(trie->m_layer_ref);
    free(trie->m_zpath_cache);

    free(trie);
}

t_void nlt_trie_clear(t_nlt_trie *trie)
{
    if(NULL == trie) return;

    rs_clear(trie->m_louds);
    rs_clear(trie->m_is_link);
    rs_clear(trie->m_is_term);
    nlt_uint_vector_clear(trie->m_next_link);

    if (trie->m_owns_memory && trie->m_label_data) {
        free(trie->m_label_data);
    }

    if (trie->m_next_trie) {
        nlt_trie_destroy(trie->m_next_trie);
        trie->m_next_trie = NULL;
    }

    trie->m_label_data = NULL;
    trie->m_label_size = 0;
    trie->m_core_data = NULL;
    trie->m_core_size = 0;
    trie->m_core_len_mask = 0;
    trie->m_core_len_bits = 0;
    trie->m_core_min_len = 0;
    trie->m_core_max_link_val = 0;
    trie->m_total_states = 0;
    trie->m_total_zpath_len = 0;
    trie->m_max_strlen = 0;
    free(trie->m_layer_id_rank);
    free(trie->m_layer_ref);
    trie->m_layer_id_rank = NULL;
    trie->m_layer_id_rank_size = 0;
    trie->m_layer_id_rank_cap = 0;
    trie->m_layer_ref = NULL;
    trie->m_max_layer_id = 0;
    trie->m_max_layer_size = 0;
    free(trie->m_zpath_cache);
    trie->m_zpath_cache = NULL;
    trie->m_zpath_cache_cap = 0;
}

/* ============================================================================
 * 构建函数 - BFS 构建 Trie
 * ============================================================================ */

typedef struct {
    t_size begRow;
    t_size endRow;
    t_size begCol;
} t_bfs_range;

/* 动态数组队列，用于 q1/q2 */
typedef struct {
    t_bfs_range *buf;
    t_size       size;
    t_size       cap;
} t_range_queue;

static t_int32 rq_push(t_range_queue *q, t_bfs_range r) {
    if (q->size == q->cap) {
        t_size new_cap = q->cap ? q->cap * 2 : 64;
        t_bfs_range *nb = (t_bfs_range *)realloc(q->buf, new_cap * sizeof(t_bfs_range));
        if (!nb) return -1;
        q->buf = nb; q->cap = new_cap;
    }
    q->buf[q->size++] = r;
    return 0;
}

/* 交换两个队列 */
static void swap_range_queue(t_range_queue *q1, t_range_queue *q2) {
    t_bfs_range *tmp_buf = q1->buf;
    t_size tmp_size = q1->size;
    t_size tmp_cap = q1->cap;

    q1->buf = q2->buf;
    q1->size = q2->size;
    q1->cap = q2->cap;

    q2->buf = tmp_buf;
    q2->size = tmp_size;
    q2->cap = tmp_cap;
}

/* 反转键数组 */
static void reverse_keys(t_uint8 **keys, t_size *key_lens, t_size count) {
    for (t_size i = 0; i < count; i++) {
        t_uint8 *str = keys[i];
        t_size len = key_lens[i];
        for (t_size j = 0; j < len / 2; j++) {
            t_uint8 tmp = str[j];
            str[j] = str[len - 1 - j];
            str[len - 1 - j] = tmp;
        }
    }
}

/* 插入排序 */
static t_size get_real_min_link_str_len(const t_nlt_config* config) {
    if (config->useMixedCoreLink) {
        return config->minLinkStrLen >= 2 ? config->minLinkStrLen : 2;
    }
    return config->minLinkStrLen;
}

static void sort_keys(t_uint8 **keys, t_size *key_lens, t_size *seq_ids, t_size count) {
    for (t_size i = 1; i < count; i++) {
        t_uint8 *ks = keys[i];
        t_size kl = key_lens[i];
        t_size sid = seq_ids ? seq_ids[i] : 0;
        t_size j = i;
        while (j > 0) {
            t_size ml = key_lens[j-1] < kl ? key_lens[j-1] : kl;
            int cmp = memcmp(keys[j-1], ks, ml);
            if (cmp < 0 || (cmp == 0 && key_lens[j-1] <= kl)) break;
            keys[j] = keys[j-1];
            key_lens[j] = key_lens[j-1];
            if (seq_ids) seq_ids[j] = seq_ids[j-1];
            j--;
        }
        keys[j] = ks;
        key_lens[j] = kl;
        if (seq_ids) seq_ids[j] = sid;
    }
}

static t_int32 clone_input_keys(t_uint8 **keys, const t_size *key_lens, t_size count,
                                t_uint8 ***out_keys, t_size **out_lens,
                                t_size **out_seq_ids, t_uint8 **out_pool) {
    if (!keys || !key_lens || !out_keys || !out_lens || !out_seq_ids || !out_pool)
        return NLT_ERR_INVALID;
    *out_keys = NULL;
    *out_lens = NULL;
    *out_seq_ids = NULL;
    *out_pool = NULL;

    t_size total = 0;
    for (t_size i = 0; i < count; ++i) {
        if (key_lens[i] && !keys[i]) return NLT_ERR_INVALID;
        total += key_lens[i];
    }

    t_uint8 *pool = (t_uint8 *)malloc(total ? total : 1);
    t_uint8 **wkeys = (t_uint8 **)malloc(sizeof(t_uint8 *) * count);
    t_size *wlens = (t_size *)malloc(sizeof(t_size) * count);
    t_size *seq_ids = (t_size *)malloc(sizeof(t_size) * count);
    if (!pool || !wkeys || !wlens || !seq_ids) {
        free(pool); free(wkeys); free(wlens); free(seq_ids);
        return NLT_ERR_OOM;
    }

    t_size off = 0;
    for (t_size i = 0; i < count; ++i) {
        wkeys[i] = pool + off;
        wlens[i] = key_lens[i];
        seq_ids[i] = i;
        if (key_lens[i]) {
            memcpy(pool + off, keys[i], key_lens[i]);
            off += key_lens[i];
        }
    }

    *out_keys = wkeys;
    *out_lens = wlens;
    *out_seq_ids = seq_ids;
    *out_pool = pool;
    return NLT_OK;
}

static void free_work_keys(t_uint8 **keys, t_size *lens, t_size *seq_ids, t_uint8 *pool) {
    free(keys);
    free(lens);
    free(seq_ids);
    free(pool);
}

static t_int32 nlt_trie_build_term_from_link_vec(t_nlt_trie *trie,
                                                 const t_size *link_vec,
                                                 t_size count)
{
    if (!trie || (count && !link_vec)) return NLT_ERR_INVALID;
    t_size state_count = trie->m_total_states ? trie->m_total_states : rs_size(trie->m_is_link);
    if (state_count == 0) return NLT_OK;
    trie->m_total_states = state_count;

    t_uint8 *bits = (t_uint8 *)calloc(state_count, 1);
    if (!bits) return NLT_ERR_OOM;
    for (t_size i = 0; i < count; ++i) {
        t_size state = link_vec[i];
        if (state >= state_count) {
            free(bits);
            return NLT_ERR_INVALID;
        }
        bits[state] = 1;
    }
    t_int32 ret = re_build_from_bits(trie->m_is_term, bits, state_count);
    free(bits);
    if (ret != 0) return ret;
    return nlt_trie_init_for_term(trie);
}

static t_int32 nlt_validate_build_config(const t_nlt_config *config) {
    if (!config) return NLT_ERR_INVALID;
    if (config->maxFragLen < 0) return NLT_ERR_UNSUPPORTED;
    if (config->minFragLen <= 0) return NLT_ERR_INVALID;
    if (config->nestLevel <= 0) return NLT_ERR_INVALID;
    if (config->nestScale < 0) return NLT_ERR_INVALID;
    if (config->minLinkStrLen < 0) return NLT_ERR_INVALID;
    if (config->corestrCompressLevel < 0) return NLT_ERR_INVALID;
    if (config->saFragMinFreq > 0 || config->bzMinLen > 0) return NLT_ERR_UNSUPPORTED;
    if (config->speedupNestTrieBuild) return NLT_ERR_UNSUPPORTED;
    if (config->commonPrefixLen > sizeof(config->commonPrefix))
        return NLT_ERR_UNSUPPORTED;
    return NLT_OK;
}

/* upper_bound_at_pos: 在 keys[lo..hi) 中找第一个 keys[i][pos] > ch 的 i */
static t_size upper_bound_at_pos(t_uint8 **keys, t_size *key_lens,
                                  t_size lo, t_size hi, t_size pos, t_uint8 ch) {
    while (lo < hi) {
        t_size mid = lo + (hi - lo) / 2;
        t_uint8 c = (pos < key_lens[mid]) ? keys[mid][pos] : 0;
        if (c <= ch) lo = mid + 1;
        else         hi = mid;
    }
    return lo;
}

/* 动态字节数组 */
typedef struct
{
    t_uint8 *data;
    t_size size;
    t_size cap;
} t_bytevec;

static t_int32 bv_push(t_bytevec *v, t_uint8 b) {
    if (v->size == v->cap) {
        t_size nc = v->cap ? v->cap * 2 : 64;
        t_uint8 *nb = (t_uint8 *)realloc(v->data, nc);
        if (!nb) return -1;
        v->data = nb; v->cap = nc;
    }
    v->data[v->size++] = b;
    return 0;
}


typedef struct
{
    t_size offset;
    t_uint32 length;
} t_ol;

static t_int32 zpath_push(t_zpath_str **pzpaths,
                          t_size *pz_size,
                          t_size *pz_cap,
                          t_uint8 **pzp_pool,
                          t_size *pzp_pool_sz,
                          t_size *pzp_pool_cap,
                          const t_uint8 *src,
                          t_size zlen) {
    if (*pz_size == *pz_cap) {
        t_size new_cap = *pz_cap ? *pz_cap * 2 : 64;
        t_zpath_str *nb = (t_zpath_str *)realloc(*pzpaths, new_cap * sizeof(t_zpath_str));
        if (!nb) return -1;
        *pzpaths = nb;
        *pz_cap = new_cap;
    }
    if (*pzp_pool_sz + zlen > *pzp_pool_cap) {
        t_size new_cap = (*pzp_pool_cap ? *pzp_pool_cap * 2 : 4096) + zlen;
        t_size *offsets = NULL;
        if (*pz_size) {
            offsets = (t_size *)malloc(sizeof(t_size) * (*pz_size));
            if (!offsets) return -1;
        }
        for (t_size i = 0; i < *pz_size; i++) {
            offsets[i] = (t_size)((*pzpaths)[i].str - *pzp_pool);
        }
        t_uint8 *nb = (t_uint8 *)realloc(*pzp_pool, new_cap);
        if (!nb) { free(offsets); return -1; }
        *pzp_pool = nb;
        *pzp_pool_cap = new_cap;
        for (t_size i = 0; i < *pz_size; i++) {
            (*pzpaths)[i].str = *pzp_pool + offsets[i];
        }
        free(offsets);
    }
    memcpy(*pzp_pool + *pzp_pool_sz, src, zlen);
    (*pzpaths)[*pz_size].str = *pzp_pool + *pzp_pool_sz;
    (*pzpaths)[*pz_size].len = zlen;
    (*pzpaths)[*pz_size].seq_id = *pz_size;
    *pzp_pool_sz += zlen;
    (*pz_size)++;
    return 0;
}

t_size unmatch_pos(t_uint8* s1, t_uint8* s2, t_size start, t_size end) {
    t_size i = start;
    while (i < end && s1[i] == s2[i]) i++;
    return i;
}

/*
 * nest_louds_trie.cpp:2161-2629
 *
 * keys/key_lens 已按字典序排序；seq_ids[i] 是 keys[i] 的原始序列号。
 * out_link_vec[seq_id] = node_id，由调用方分配，大小 = count。
 * out->label/out->label_size 和 out->zpaths/out->zpath_count 由调用方接管释放。
 */
t_int32 build_self_trie_tpl(t_nlt_trie *trie,
                        t_uint8 **keys,
                        t_size  *key_lens,
                        t_size  *seq_ids,
                        t_size   count,
                        t_size   curNestLevel,
                        t_nlt_config *config,
                        t_self_trie_out *out,
                        t_size  *out_link_vec)
{
    if (!trie || !keys || !key_lens || !config || !out || count == 0)
        return -1;
    if (out->label || out->zpaths || out->label_size != 0 || out->zpath_count != 0)
        return -1;
    if (trie->m_label_data)
        return -1;

    trie->m_max_strlen = 0;
    for (t_size i = 0; i < count; i++) {
        if (key_lens[i] > trie->m_max_strlen) {
            trie->m_max_strlen = (t_uint32)key_lens[i];
        }
    }

    /* ---- 动态分片阈值 (cpp:2190-2211) ---- */
    t_size maxFragLen0, maxFragLen1, maxFragLen2, maxFragLen3, minFragLen1;
    {
        double realMax = (double)config->maxFragLen;
        double minF = (double)config->minFragLen;
        double q  = pow(realMax / minF, 1.0 / (config->nestLevel + 1));
        double f1 = minF * pow(q, (double)curNestLevel + 1);
        double f2 = f1 / q;
        double f3 = f2 / q;
        t_size confMaxFrag = (t_size)config->maxFragLen;
        maxFragLen0 = confMaxFrag < MAX_FRAG ? confMaxFrag : MAX_FRAG;
        maxFragLen1 = (t_size)ceil(f1); if (maxFragLen1 > MAX_FRAG) maxFragLen1 = MAX_FRAG;
        maxFragLen2 = (t_size)ceil(f2); if (maxFragLen2 > MAX_FRAG) maxFragLen2 = MAX_FRAG;
        maxFragLen3 = (t_size)ceil(f3); if (maxFragLen3 > MAX_FRAG) maxFragLen3 = MAX_FRAG;
        minFragLen1 = (t_size)(config->minFragLen > 4 ? config->minFragLen : 4);
    }
    if (minFragLen1 > maxFragLen1)
        return -1;
    t_size minLinkStrLen = get_real_min_link_str_len(config);

    config->isHiFreqFragSize = 0;

    /* ---- 根节点哨兵 (cpp:2273-2276) ---- */
    rs_push_back(trie->m_is_link, 0);
    rs_push_back(trie->m_louds, 1);
    rs_push_back(trie->m_louds, 0);

    /* labelStore: 每个节点一个字节，与 m_is_link 同步增长 */
    t_bytevec labelStore = {NULL, 0, 0};
    if (bv_push(&labelStore, 0) < 0) return -1; /* reserved */

    /* zpath pool: BFS 期间直接 memcpy 片段内容 */
    t_zpath_str *zpaths    = NULL;
    t_size       zp_size   = 0, zp_cap = 0;
    t_uint8     *zp_pool   = NULL;
    t_size       zp_pool_sz = 0, zp_pool_cap = 0;

    /* ---- 公共前缀 writePrefixFrag (cpp:2278-2317, FastLabel=false) ---- */
    if (curNestLevel == (t_size)config->nestLevel && config->commonPrefixLen > 0) {
        trie->m_max_strlen += (t_uint32)config->commonPrefixLen;
        t_uint8 *pref = (t_uint8*)config->commonPrefix;
        t_size   rem  = config->commonPrefixLen;
        while (rem > 0) {
            t_size flen = rem > MAX_FRAG ? MAX_FRAG : rem;
            rs_push_back(trie->m_louds, 1);
            rs_push_back(trie->m_louds, 0);
            if (flen > 1) {
                if (bv_push(&labelStore, trie->m_use_fast_label ? pref[0] : 0) < 0) goto oom;
                rs_push_back(trie->m_is_link, 1);
                t_size zoff = trie->m_use_fast_label ? 1 : 0;
                if (zpath_push(&zpaths, &zp_size, &zp_cap,
                               &zp_pool, &zp_pool_sz, &zp_pool_cap,
                               pref + zoff, flen - zoff) < 0) {
                    goto oom;
                }
                if (nlt_config_push_hi_freq(config, 1) != 0) goto oom;
            } else {
                if (bv_push(&labelStore, pref[0]) < 0) goto oom;
                rs_push_back(trie->m_is_link, 0);
            }
            pref += flen; rem -= flen;
        }
    }

    /* ---- 空字符串 bfsPutRoot (cpp:2237-2251) ---- */
    t_size firstNonEmpty = find_first_non_empty(key_lens, count);
    if (out_link_vec) {
        t_size root_node = rs_size(trie->m_is_link) - 1;
        for (t_size i = 0; i < firstNonEmpty; i++)
            out_link_vec[seq_ids ? seq_ids[i] : i] = root_node;
    }

    /* ---- BFS 两队列 (cpp:2357-2531) ---- */
    {
        t_range_queue q1 = {NULL,0,0}, q2 = {NULL,0,0};
        if (rq_push(&q1, (t_bfs_range){firstNonEmpty, count, 0}) < 0) goto oom;

        while (q1.size > 0) {
            for (t_size qi = 0; qi < q1.size; qi++) {
                t_bfs_range parent   = q1.buf[qi];
                t_size parentBegCol  = parent.begCol;
                t_size childBegRow   = parent.begRow;

                while (childBegRow < parent.endRow) {
                    t_uint8 *childBegStr    = keys[childBegRow];
                    t_size   childBegStrLen = key_lens[childBegRow];
                    assert(parentBegCol < childBegStrLen);
                    t_uint8  ch = childBegStr[parentBegCol];

                    /* upper_bound_at_pos (cpp:2367) */
                    t_size childEndRow = upper_bound_at_pos(keys, key_lens,
                                            childBegRow, parent.endRow, parentBegCol, ch);

                    /* childEndCol = min(childBegStrLen, parentBegCol + maxFragLen0) (cpp:2370) */
                    t_size childEndCol = parentBegCol + maxFragLen0;
                    if (childEndCol > childBegStrLen) childEndCol = childBegStrLen;

                    t_size childBegCol;

                    if (childEndRow - childBegRow > 1) {
                        /* 策略 A: 多串，找第一个不匹配位置 (cpp:2371-2374) */
                        childBegCol = unmatch_pos(childBegStr, keys[childEndRow - 1],
                                                  parentBegCol + 1, childEndCol);
                    }
#if defined(NestLoudsTrie_EnableDelim)
                    else if (childEndCol - parentBegCol > maxFragLen3) {
                        /* 策略 C: 分隔符感知切分 (cpp:2423-2453) */
                        t_size endCol2 = parentBegCol + maxFragLen1;
                        if (endCol2 > childEndCol) endCol2 = childEndCol;
                        if (config->flags & NLT_OPT_SEARCH_DELIM_FORWARD) {
                            childBegCol = parentBegCol + maxFragLen3;
                            while (childBegCol < endCol2) {
                                t_uint8 c = childBegStr[childBegCol];
                                if (nlt_config_is_delimiter(config, c)) break;
                                if (childBegCol >= parentBegCol + maxFragLen2 &&
                                    (config->flags & NLT_OPT_CUT_FRAG_ON_PUNCT) && ispunct(c)) break;
                                childBegCol++;
                            }
                        } else {
                            t_size lastPunctPos = 0;
                            t_size min_pos = parentBegCol + minFragLen1;
                            childBegCol = endCol2;
                            while (childBegCol > min_pos) {
                                t_uint8 c = childBegStr[childBegCol - 1];
                                if (nlt_config_is_delimiter(config, c)) goto backward_done;
                                if (!lastPunctPos && (config->flags & NLT_OPT_CUT_FRAG_ON_PUNCT) && ispunct(c))
                                    lastPunctPos = childBegCol;
                                childBegCol--;
                            }
                            childBegCol = lastPunctPos ? lastPunctPos : endCol2;
                            backward_done:;
                        }
                    }
#endif
                    else {
                        /* 策略 D: 默认 (cpp:2456-2458) */
                        childBegCol = childEndCol;
                        assert(childBegCol > parentBegCol);
                    }

                    /* ---- link vs plain (cpp:2461-2492) ---- */
                    t_size fragFullLen = childBegCol - parentBegCol;
                    t_size fragStrLen = fragFullLen - (trie->m_use_fast_label ? 1 : 0);
                    assert(fragFullLen <= MAX_FRAG);

                    if (fragStrLen >= minLinkStrLen) {
                        if (bv_push(&labelStore, trie->m_use_fast_label ? ch : 0) < 0) goto oom;
                        rs_push_back(trie->m_is_link, 1);
                        t_size nestBegCol = parentBegCol + (trie->m_use_fast_label ? 1 : 0);
                        if (zpath_push(&zpaths, &zp_size, &zp_cap,
                                       &zp_pool, &zp_pool_sz, &zp_pool_cap,
                                       childBegStr + nestBegCol, fragStrLen) < 0) {
                            goto oom;
                        }
                        /* isHiFreqFrag (cpp:2479-2480): push_back(freq >= fragStrLen) for every link node */
                        {
                            t_size freq = childEndRow - childBegRow;
                            if (nlt_config_push_hi_freq(config, freq >= fragStrLen) != 0) goto oom;
                        }
                    } else {
                        /* plain node: single char label (cpp:2489-2491) */
                        childBegCol = parentBegCol + 1;
                        if (bv_push(&labelStore, ch) < 0) goto oom;
                        rs_push_back(trie->m_is_link, 0);
                    }

                    /* ---- 终止字符串 → linkVec[seq_id] (cpp:2502-2513) ---- */
                    if (childBegStrLen == childBegCol) {
                        t_size node_id = rs_size(trie->m_is_link) - 1;
                        do {
                            if (out_link_vec)
                                out_link_vec[seq_ids ? seq_ids[childBegRow] : childBegRow] = node_id;
                            childBegRow++;
                        } while (childBegRow < childEndRow &&
                                 key_lens[childBegRow] == childBegCol);
                    }

                    rs_push_back(trie->m_louds, 1);
                    if (childBegRow < childEndRow) {
#if !defined(NDEBUG)
                        for (t_size i = childBegRow; i < childEndRow; ++i) {
                            assert(key_lens[i] > childBegCol);
                        }
#endif
                    }

                    /* Queue the child as a future parent. Empty ranges are leaves
                     * and will contribute only their LOUDS terminating 0. */
                    if (rq_push(&q2, (t_bfs_range){childBegRow, childEndRow, childBegCol}) < 0) {
                        free(q1.buf); free(q2.buf); goto oom;
                    }
                    childBegRow = childEndRow;
                }
                rs_push_back(trie->m_louds, 0); /* LOUDS 0 per parent (cpp:2526) */
            }

            /* swap q1 <-> q2 (cpp:2528-2531) */
            q1.size = 0;  /* q1.rewind_for_write() */
            swap_range_queue(&q1, &q2);
        }
        free(q1.buf);
        free(q2.buf);
    }

    /* ---- 验证不变量 (cpp:2543-2544) ---- */
    assert(rs_size(trie->m_is_link) == labelStore.size);
    assert(rs_size(trie->m_louds)   == 2 * labelStore.size + 1);

    /* ---- 收尾 (cpp:2597-2628) ---- */
    trie->m_total_zpath_len = zp_pool_sz;

    rs_build_cache(trie->m_is_link, 0, 0);

    assert(rs_max_rank1(trie->m_is_link) == zp_size); /* cpp:2600 */

    out->label = labelStore.data;
    out->label_size = labelStore.size;
    out->zpaths = zpaths;
    out->zpath_count = zp_size;
    out->zpath_pool = zp_pool;
    out->zpath_pool_size = zp_pool_sz;
    return 0;

oom:
    free(labelStore.data);
    free(zpaths);
    free(zp_pool);
    return -1;
}

t_int32 build_self_trie(t_nlt_trie *trie,
                        t_uint8 **keys, t_size *key_lens, t_size *seq_ids,
                        t_size count, t_size curNestLevel,
                        t_nlt_config *config,
                        t_self_trie_out *out,
                        t_size *out_link_vec)
{
    return build_self_trie_tpl(trie, keys, key_lens, seq_ids, count, curNestLevel,
                               config, out, out_link_vec);
}


t_int32 build_link(t_nlt_trie *trie, t_uint64 *link_vals, t_size link_count,
                   t_uint8 *label, t_size label_size,
                   const t_core_build_result *core)
{
    if (!trie || !label || label_size == 0)
        return -1;
    if (rs_size(trie->m_is_link) != label_size)
        return -1;
    if (trie->m_label_data)
        return -1;

    t_size expected_count = rs_max_rank1(trie->m_is_link);
    if (link_count != expected_count)
        return -1;

    if (link_count == 0) {
        nlt_uint_vector_clear(trie->m_next_link);
    }
    else if (!trie->m_use_fast_label)
    {
        if (!link_vals) return -1;
        // 非 FastLabel：低 8 位写入 label，剩余高位写入 m_next_link
        t_uint64 *high_vals = (t_uint64 *)malloc(sizeof(t_uint64) * link_count);
        if (!high_vals)
            return -1;

        for (t_size j = 0, k = 0; k < rs_size(trie->m_is_link); k++)
        {
            if (rs_is1(trie->m_is_link, k))
            {
                label[k] = (t_uint8)(link_vals[j] & 0xFF);
                high_vals[j] = link_vals[j] >> 8;
                j++;
            }
        }
        t_int32 ret = nlt_uint_vector_build_from_u64(trie->m_next_link, high_vals, link_count);
        free(high_vals);
        if (ret != 0)
            return ret;
    }
    else
    {
        if (!link_vals) return -1;
        // FastLabel：完整值存入 m_next_link
        t_int32 ret = nlt_uint_vector_build_from_u64(trie->m_next_link, link_vals, link_count);
        if (ret != 0)
            return ret;
    }

    t_size core_size = core ? core->core_size : 0;
    if (core_size > 0) {
        t_uint8 *combined = (t_uint8 *)realloc(label, label_size + core_size);
        if (!combined) {
            return -1;
        }
        memcpy(combined + label_size, core->core_data, core_size);
        label = combined;
    }

    trie->m_label_data = label;
    trie->m_label_size = label_size;
    trie->m_total_states = label_size;
    trie->m_core_size = core_size;
    if (core_size > 0) {
        trie->m_core_data = trie->m_label_data + label_size;
        trie->m_core_len_bits = core->core_len_bits;
        trie->m_core_len_mask = core->core_len_mask;
        trie->m_core_min_len = core->core_min_len;
        trie->m_core_max_link_val = core->core_max_link_val;
    } else {
        trie->m_core_data = NULL;
        trie->m_core_len_bits = 0;
        trie->m_core_len_mask = 0;
        trie->m_core_min_len = 0;
        trie->m_core_max_link_val = 0;
    }
    return 0;
}

static t_int32 build_strpool_loop_from_zpaths(t_nlt_trie *trie,
                           t_zpath_str *zpaths,
                           t_size zpath_count,
                           t_size curNestLevel,
                           t_nlt_config *config,
                           t_size *out_link_vec)
{
    if (!trie || !config || (zpath_count > 0 && !zpaths))
        return -1;
    if (zpath_count == 0)
        return 0;

    t_uint8 **keys = (t_uint8 **)malloc(zpath_count * sizeof(t_uint8 *));
    t_size *key_lens = (t_size *)malloc(zpath_count * sizeof(t_size));
    t_size *seq_ids = (t_size *)malloc(zpath_count * sizeof(t_size));
    if (!keys || !key_lens || !seq_ids) {
        free(keys);
        free(key_lens);
        free(seq_ids);
        return -1;
    }

    for (t_size i = 0; i < zpath_count; i++) {
        keys[i] = zpaths[i].str;
        key_lens[i] = zpaths[i].len;
        seq_ids[i] = i;
    }

    t_int32 ret = build_strpool_loop(trie, keys, key_lens, seq_ids, zpath_count,
                                     curNestLevel, config, out_link_vec);
    free(keys);
    free(key_lens);
    free(seq_ids);
    return ret;
}

/* 比较函数：按 seq_id 排序 */
static t_int32 zpath_cmp_seq_id(const t_void *a, const t_void *b) {
    const t_zpath_str *za = (const t_zpath_str *)a;
    const t_zpath_str *zb = (const t_zpath_str *)b;
    return (za->seq_id > zb->seq_id) - (za->seq_id < zb->seq_id);
}

/* 构建核心字符串池元数据，返回 link_vals（调用方负责 free 和调用 build_link）*/
static t_int32 build_core_no_reverse_keys(t_nlt_trie *trie,
                                    t_zpath_str *zpath,
                                    t_size zpath_count,
                                    t_nlt_config *config,
                                    t_core_build_result *out_core,
                                    t_bool reverse_bytes)
{
    (void)trie;
    if (!out_core) return -1;
    memset(out_core, 0, sizeof(*out_core));
    if (0 == zpath_count) { return 0; }

    t_zpath_str *zpath_copy = (t_zpath_str *)malloc(sizeof(t_zpath_str) * zpath_count);
    if (!zpath_copy) return -1;
    memcpy(zpath_copy, zpath, zpath_count * sizeof(t_zpath_str));

    t_size min_len = (t_size)-1, max_len = 0, total_bytes = 0;
    for (t_size i = 0; i < zpath_count; i++) {
        if (zpath_copy[i].len < min_len) min_len = zpath_copy[i].len;
        if (zpath_copy[i].len > max_len) max_len = zpath_copy[i].len;
        total_bytes += zpath_copy[i].len;
    }
    if (min_len > 255) min_len = 255;

    t_uint8 len_bits = 0;
    t_size len_range = max_len - min_len;
    while (len_range > 0) { len_bits++; len_range >>= 1; }

    t_uint8 *core_pool = (t_uint8 *)malloc(total_bytes ? total_bytes : 1);
    if (!core_pool) { free(zpath_copy); return -1; }

    /* 复制字符串到 pool，并反转
     * zpath 片段是从反转后的 key 中提取的，再次反转恢复原始顺序存入 core pool */
    t_size offset = 0;
    for (t_size i = 0; i < zpath_count; i++) {
        t_size len = zpath_copy[i].len;
        const t_uint8 *src = zpath_copy[i].str;
        if (reverse_bytes) {
            for (t_size j = 0; j < len; j++)
                core_pool[offset + j] = src[len - 1 - j];
        } else if (len) {
            memcpy(core_pool + offset, src, len);
        }
        zpath_copy[i].str = core_pool + offset;
        offset += zpath_copy[i].len;
    }

    t_int32 comp_ret = compress_core(zpath_copy, zpath_count, &core_pool, &offset,
                                     config->corestrCompressLevel);
    if (comp_ret != NLT_OK) {
        free(core_pool);
        free(zpath_copy);
        return comp_ret;
    }

    qsort(zpath_copy, zpath_count, sizeof(t_zpath_str), zpath_cmp_seq_id);

    t_uint64 *link_vals = (t_uint64 *)malloc(zpath_count * sizeof(t_uint64));
    if (!link_vals) { free(core_pool); free(zpath_copy); return -1; }

    for (t_size i = 0; i < zpath_count; i++) {
        t_size str_offset = zpath_copy[i].str - core_pool;
        link_vals[i] = ((t_uint64)str_offset << len_bits) | (zpath_copy[i].len - min_len);
    }
    out_core->link_vals = link_vals;
    out_core->link_count = zpath_count;
    out_core->core_data = core_pool;
    out_core->core_size = offset;
    out_core->core_len_bits = len_bits;
    out_core->core_len_mask = len_bits ? ((1ULL << len_bits) - 1) : 0;
    out_core->core_min_len = (t_uint8)min_len;
    out_core->core_max_link_val = (t_uint64)offset << len_bits;
    free(zpath_copy);
    return 0;
}

// 构建核心字符串池
t_int32 build_core(t_nlt_trie *trie,
                        t_zpath_str *zpath,
                        t_size zpath_count,
                        t_nlt_config *config,
                        t_uint8 *label,
                        t_size label_size)
{
    if (!trie || !config || !label || label_size == 0)
        return -1;

    t_core_build_result core;
    if (build_core_no_reverse_keys(trie, zpath, zpath_count, config, &core, 1) != 0)
        return -1;
    t_int32 ret = build_link(trie, core.link_vals, core.link_count, label, label_size, &core);
    core_build_result_clear(&core);
    return ret;
}

t_int32 build_mixed(t_nlt_trie *trie, t_zpath_str *zpaths, t_size zpath_count,
                    t_nlt_config *config, t_size curNestLevel,
                    t_uint8 *label, t_size label_size)
{
    if (!trie || !config || !label || label_size == 0)
        return -1;
    if (0 == zpath_count)
        return build_link(trie, NULL, 0, label, label_size, NULL);

    t_uint8 *is_in_core = (t_uint8 *)calloc(zpath_count, 1);
    if (!is_in_core) return -1;

    t_size core_count = 0, nest_count = 0;
    for (t_size i = 0; i < zpath_count; i++) {
        t_size seq_id = zpaths[i].seq_id;
        if (seq_id >= zpath_count) {
            free(is_in_core);
            return -1;
        }
        t_bool hi_freq = nlt_config_is_hi_freq(config, seq_id);
        if (zpaths[i].len <= MAX_SHORT_STR_LEN || hi_freq) {
            is_in_core[seq_id] = 1;
            core_count++;
        } else {
            nest_count++;
        }
    }

    t_zpath_str *core_zpaths = core_count > 0 ? (t_zpath_str *)malloc(core_count * sizeof(t_zpath_str)) : NULL;
    t_zpath_str *nest_zpaths = nest_count > 0 ? (t_zpath_str *)malloc(nest_count * sizeof(t_zpath_str)) : NULL;
    if ((core_count > 0 && !core_zpaths) || (nest_count > 0 && !nest_zpaths)) {
        free(is_in_core); free(core_zpaths); free(nest_zpaths);
        return -1;
    }
    for (t_size i = 0, ci = 0, ni = 0; i < zpath_count; i++) {
        if (is_in_core[zpaths[i].seq_id]) core_zpaths[ci++] = zpaths[i];
        else                nest_zpaths[ni++] = zpaths[i];
    }
    if (core_count > 1)
        qsort(core_zpaths, core_count, sizeof(t_zpath_str), zpath_cmp_seq_id);
    if (nest_count > 1)
        qsort(nest_zpaths, nest_count, sizeof(t_zpath_str), zpath_cmp_seq_id);

    /* 构建 core pool，获取 core link_vals（按原始 seq_id 升序的 core 子序列） */
    t_core_build_result core;
    memset(&core, 0, sizeof(core));
    if (core_count > 0) {
        if (build_core_no_reverse_keys(trie, core_zpaths, core_count, config, &core, 1) != 0) {
            free(is_in_core); free(core_zpaths); free(nest_zpaths);
            return -1;
        }
    }

    /* 构建 next trie，next_link_vec 按 nest_zpaths 当前顺序（即原始 seq_id 升序）索引 */
    t_size *next_link_vec = NULL;
    if (nest_count > 0) {
        trie->m_next_trie = nlt_trie_create(0);
        next_link_vec       = (t_size *)malloc(nest_count * sizeof(t_size));
        if (!trie->m_next_trie || !next_link_vec) {
            free(is_in_core); free(core_zpaths); free(nest_zpaths);
            core_build_result_clear(&core); free(next_link_vec);
            return -1;
        }
        t_int32 r = build_strpool_loop_from_zpaths(trie->m_next_trie, nest_zpaths, nest_count,
                                                   curNestLevel - 1, config, next_link_vec);
        if (r != 0) {
            free(is_in_core); free(core_zpaths); free(nest_zpaths);
            core_build_result_clear(&core); free(next_link_vec);
            return -1;
        }
    }

    t_uint64 *all_link_vals = (t_uint64 *)malloc(zpath_count * sizeof(t_uint64));
    t_uint64 *core_link_by_seq = (t_uint64 *)malloc(zpath_count * sizeof(t_uint64));
    t_uint64 *nest_link_by_seq = (t_uint64 *)malloc(zpath_count * sizeof(t_uint64));
    if (!all_link_vals || !core_link_by_seq || !nest_link_by_seq) {
        free(is_in_core); free(core_zpaths); free(nest_zpaths);
        core_build_result_clear(&core); free(next_link_vec);
        free(all_link_vals); free(core_link_by_seq); free(nest_link_by_seq);
        return -1;
    }
    for (t_size i = 0; i < zpath_count; ++i) {
        core_link_by_seq[i] = (t_uint64)NLT_NIL_STATE;
        nest_link_by_seq[i] = (t_uint64)NLT_NIL_STATE;
    }
    for (t_size i = 0; i < core_count; ++i) {
        t_size seq_id = core_zpaths[i].seq_id;
        if (seq_id >= zpath_count || !is_in_core[seq_id] ||
            core_link_by_seq[seq_id] != (t_uint64)NLT_NIL_STATE) {
            free(all_link_vals); free(core_link_by_seq); free(nest_link_by_seq);
            free(is_in_core); free(core_zpaths); free(nest_zpaths);
            core_build_result_clear(&core); free(next_link_vec);
            return -1;
        }
        core_link_by_seq[seq_id] = core.link_vals[i];
    }
    for (t_size i = 0; i < nest_count; ++i) {
        t_size seq_id = nest_zpaths[i].seq_id;
        if (seq_id >= zpath_count || is_in_core[seq_id] ||
            nest_link_by_seq[seq_id] != (t_uint64)NLT_NIL_STATE) {
            free(all_link_vals); free(core_link_by_seq); free(nest_link_by_seq);
            free(is_in_core); free(core_zpaths); free(nest_zpaths);
            core_build_result_clear(&core); free(next_link_vec);
            return -1;
        }
        nest_link_by_seq[seq_id] = (t_uint64)next_link_vec[i];
    }
    for (t_size seq_id = 0; seq_id < zpath_count; ++seq_id) {
        if (is_in_core[seq_id]) {
            if (core_link_by_seq[seq_id] == (t_uint64)NLT_NIL_STATE) {
                free(all_link_vals); free(core_link_by_seq); free(nest_link_by_seq);
                free(is_in_core); free(core_zpaths); free(nest_zpaths);
                core_build_result_clear(&core); free(next_link_vec);
                return -1;
            }
            all_link_vals[seq_id] = core_link_by_seq[seq_id];
        } else {
            if (nest_link_by_seq[seq_id] == (t_uint64)NLT_NIL_STATE) {
                free(all_link_vals); free(core_link_by_seq); free(nest_link_by_seq);
                free(is_in_core); free(core_zpaths); free(nest_zpaths);
                core_build_result_clear(&core); free(next_link_vec);
                return -1;
            }
            all_link_vals[seq_id] = nest_link_by_seq[seq_id] + core.core_max_link_val;
        }
    }

    t_int32 ret = build_link(trie, all_link_vals, zpath_count, label, label_size, &core);

    free(all_link_vals);
    free(core_link_by_seq);
    free(nest_link_by_seq);
    core_build_result_clear(&core);
    free(next_link_vec);
    free(core_zpaths);
    free(nest_zpaths);
    free(is_in_core);
    return ret;
}

t_int32 build_nested(t_nlt_trie *trie, t_zpath_str *zpaths,
                     t_size zpath_count, t_nlt_config *config,
                     t_size curNestLevel,
                     t_uint8 *label, t_size label_size)
{
    if (!trie || !config || !label || label_size == 0)
        return -1;

    if (config->useMixedCoreLink)
        return build_mixed(trie, zpaths, zpath_count, config, curNestLevel, label, label_size);

    if (zpath_count == 0)
        return build_link(trie, NULL, 0, label, label_size, NULL);

    /* 全嵌套模式 */
    trie->m_next_trie = nlt_trie_create(0);
    if (!trie->m_next_trie) return -1;

    t_size   *next_link_vec = (t_size *)malloc(sizeof(t_size) * zpath_count);
    if (!next_link_vec) {
        return -1;
    }
    t_int32 r = build_strpool_loop_from_zpaths(trie->m_next_trie, zpaths, zpath_count,
                                               curNestLevel - 1, config, next_link_vec);
    if (r != 0) { free(next_link_vec); return -1; }

    t_uint64 *link_vals = (t_uint64 *)malloc(sizeof(t_uint64) * zpath_count);
    if (!link_vals) { free(next_link_vec); return -1; }
    for (t_size i = 0; i < zpath_count; i++)
        link_vals[i] = (t_uint64)next_link_vec[i];
    r = build_link(trie, link_vals, zpath_count, label, label_size, NULL);
    free(link_vals); free(next_link_vec);
    return r;
}

t_int32 build_strpool_loop(t_nlt_trie *trie,
                           t_uint8 **keys, t_size *key_lens, t_size *seq_ids,
                           t_size count, t_size curNestLevel,
                           t_nlt_config *config, t_size *out_link_vec)
{
    if (!trie || !keys || !key_lens || !config) {
        return -1;
    }
    if (count == 0) {
        return 0;
    }

    t_int32 ret = -1;
    t_size inputStrVecBytes = 0;
    t_self_trie_out self_out = {0};

    for (t_size i = 0; i < count; i++) inputStrVecBytes += key_lens[i];

    /* sort (cpp:1426) */
    sort_keys(keys, key_lens, seq_ids, count);

    /* 调用 build_self_trie 而不是 build_self_trie_tpl (cpp:1427) */
    if (build_self_trie(trie, keys, key_lens, seq_ids, count, curNestLevel, config,
                        &self_out, out_link_vec) != 0)
        goto cleanup;

    if (rs_build_cache(trie->m_louds, 0, 1) != 0) {
        ret = -1;
        goto cleanup;
    }
    if (out_link_vec) {
        ret = nlt_trie_build_term_from_link_vec(trie, out_link_vec, count);
        if (ret != 0) goto cleanup;
    }

    t_bool need_nest = (trie->m_total_zpath_len * (t_size)config->nestScale > inputStrVecBytes)
                       && (curNestLevel > 1);
    if (need_nest && self_out.zpath_count > 0)
        ret = build_nested(trie, self_out.zpaths, self_out.zpath_count, config, curNestLevel,
                           self_out.label, self_out.label_size);
    else if (self_out.zpath_count == 0)
        ret = build_link(trie, NULL, 0, self_out.label, self_out.label_size, NULL);
    else
        ret = build_core(trie, self_out.zpaths, self_out.zpath_count, config,
                         self_out.label, self_out.label_size);
    if (ret == 0) {
        self_out.label = NULL; /* ownership transferred to trie */
    }

    /* 成功后再构建 cache，避免失败路径写入不完整状态 */
    if (ret == 0) {
        rs_build_cache(trie->m_louds, 0, 1); 
    }

cleanup:
    free(self_out.zpaths);
    free(self_out.zpath_pool);
    free(self_out.label);
    return ret;
}

t_int32 build_strpool(t_nlt_trie *trie,
                      t_uint8 **keys, t_size *key_lens,
                      t_size count, t_nlt_config *config,
                      t_size *out_link_vec)
{
    t_size *seq_ids = (t_size *)malloc(count * sizeof(t_size));
    if (!seq_ids)
    {
        return -1;
    }

    /* 直接原地 reverse 输入容器 */
    for (t_size i = 0; i < count; i++)
    {
        seq_ids[i] = i;
    }

    /* reverse_keys (cpp:1407) */
    reverse_keys(keys, key_lens, count);

    t_int32 ret = build_strpool_loop(trie, keys, key_lens, seq_ids, count,
                                     config->nestLevel, config, out_link_vec);
    free(seq_ids);
    return ret;
}

t_int32 nlt_trie_build_strpool(t_nlt_trie *trie,
                      t_uint8 **keys, t_size *key_lens,
                      t_size count, t_nlt_config *config,
                      t_size *out_link_vec)
{
    if (!trie || !keys || !key_lens || !config || count == 0) return NLT_ERR_INVALID;
    if (trie->m_use_fast_label || config->fastLabel) return NLT_ERR_UNSUPPORTED;
    t_int32 cfg_status = nlt_validate_build_config(config);
    if (cfg_status != NLT_OK) return cfg_status;
    nlt_trie_clear(trie);

    /* 计算 m_max_strlen */
    trie->m_max_strlen = 0;
    for (t_size i = 0; i < count; i++)
        if (key_lens[i] > trie->m_max_strlen)
            trie->m_max_strlen = (t_uint32)key_lens[i];

    t_uint8 **work_keys = NULL;
    t_size *work_lens = NULL;
    t_size *seq_ids = NULL;
    t_uint8 *pool = NULL;
    t_size *term_link_vec = out_link_vec;
    t_int32 rc = clone_input_keys(keys, key_lens, count, &work_keys, &work_lens, &seq_ids, &pool);
    if (rc != NLT_OK) return rc;
    if (!term_link_vec) {
        term_link_vec = (t_size *)malloc(sizeof(t_size) * count);
        if (!term_link_vec) {
            free_work_keys(work_keys, work_lens, seq_ids, pool);
            return NLT_ERR_OOM;
        }
    }

    reverse_keys(work_keys, work_lens, count);
    rc = build_strpool_loop(trie, work_keys, work_lens, seq_ids, count,
                            config->nestLevel, config, term_link_vec);
    if (!out_link_vec) free(term_link_vec);
    free_work_keys(work_keys, work_lens, seq_ids, pool);
    return rc;
}

t_int32 nlt_trie_build_patricia(t_nlt_trie *trie,
                      t_uint8 **keys, t_size *key_lens,
                      t_size count, t_nlt_config *config,
                      t_size *out_link_vec)
{
    if (!trie || !keys || !key_lens || !config || count == 0) return NLT_ERR_INVALID;
    t_int32 cfg_status = nlt_validate_build_config(config);
    if (cfg_status != NLT_OK) return cfg_status;

    t_bool use_fast = (trie->m_use_fast_label || config->fastLabel) ? 1 : 0;
    nlt_trie_clear(trie);
    trie->m_use_fast_label = use_fast;

    t_uint8 **work_keys = NULL;
    t_size *work_lens = NULL;
    t_size *seq_ids = NULL;
    t_uint8 *pool = NULL;
    t_size *term_link_vec = out_link_vec;
    t_self_trie_out self_out = {0};
    t_int32 ret = clone_input_keys(keys, key_lens, count, &work_keys, &work_lens, &seq_ids, &pool);
    if (ret != NLT_OK) return ret;
    if (!term_link_vec) {
        term_link_vec = (t_size *)malloc(sizeof(t_size) * count);
        if (!term_link_vec) {
            free_work_keys(work_keys, work_lens, seq_ids, pool);
            return NLT_ERR_OOM;
        }
    }

    trie->m_max_strlen = 0;
    t_size inputBytes = 0;
    for (t_size i = 0; i < count; ++i) {
        if (work_lens[i] > trie->m_max_strlen)
            trie->m_max_strlen = (t_uint32)work_lens[i];
        inputBytes += work_lens[i];
    }

    if (!config->isInputSorted) {
        sort_keys(work_keys, work_lens, seq_ids, count);
    }

    ret = build_self_trie_tpl(trie, work_keys, work_lens, seq_ids, count,
                              config->nestLevel, config, &self_out, term_link_vec);
    if (ret != 0) goto cleanup;

    if (rs_build_cache(trie->m_louds, 1, 1) != 0) {
        ret = -1;
        goto cleanup;
    }
    ret = nlt_trie_build_term_from_link_vec(trie, term_link_vec, count);
    if (ret != 0) goto cleanup;

    if (self_out.zpath_count > 0) {
        t_bool need_nest = (self_out.zpath_pool_size * (t_size)config->nestScale > inputBytes)
                           && (config->nestLevel > 1);
        if (need_nest) {
            for (t_size i = 0; i < self_out.zpath_count; ++i) {
                t_uint8 *beg = self_out.zpaths[i].str;
                t_uint8 *end = beg + self_out.zpaths[i].len;
                while (beg < end && beg < --end) {
                    t_uint8 tmp = *beg;
                    *beg++ = *end;
                    *end = tmp;
                }
            }
            ret = build_nested(trie, self_out.zpaths, self_out.zpath_count, config,
                               config->nestLevel, self_out.label, self_out.label_size);
        } else {
            t_core_build_result core;
            if (build_core_no_reverse_keys(trie, self_out.zpaths, self_out.zpath_count,
                                           config, &core, 0) != 0) {
                ret = -1;
            } else {
                ret = build_link(trie, core.link_vals, core.link_count,
                                 self_out.label, self_out.label_size, &core);
                core_build_result_clear(&core);
            }
        }
    } else {
        ret = build_link(trie, NULL, 0, self_out.label, self_out.label_size, NULL);
    }

    if (ret == 0) {
        self_out.label = NULL;
        if (rs_build_cache(trie->m_louds, 1, 1) != 0) {
            ret = -1;
            goto cleanup;
        }
        if (trie->m_use_fast_label && nlt_trie_build_fastlabel_bitmap(trie) != 0) {
            ret = -1;
            goto cleanup;
        }
    }

cleanup:
    free(self_out.zpaths);
    free(self_out.zpath_pool);
    free(self_out.label);
    if (!out_link_vec) free(term_link_vec);
    free_work_keys(work_keys, work_lens, seq_ids, pool);
    return ret;
}

t_int32 nlt_trie_build(t_nlt_trie *trie,
                      t_uint8 **keys, t_size *key_lens,
                      t_size count, t_nlt_config *config,
                      t_size *out_link_vec)
{
    if ((trie && trie->m_use_fast_label) || (config && config->fastLabel))
        return nlt_trie_build_patricia(trie, keys, key_lens, count, config, out_link_vec);
    return nlt_trie_build_strpool(trie, keys, key_lens, count, config, out_link_vec);
}

/* ============================================================================ 
 * 查询核心函数
 * ============================================================================ */



// 通过链接秩获取链接值
t_uint64 nlt_trie_get_link_val_by_rank(t_nlt_trie *trie, t_size node_id, t_size link_rank)
{
    assert(trie && node_id > 0);
    assert(link_rank < rs_max_rank1(trie->m_is_link));

    if(trie->m_use_fast_label)
    {
        return nlt_uint_vector_get(trie->m_next_link, link_rank);
    }
    else
    {
        /* 非 FastLabel：高位在 m_next_link，低8位在 m_label_data */
        t_uint64 high = nlt_uint_vector_get(trie->m_next_link, link_rank);
        t_uint64 low = trie->m_label_data[node_id];
        return (high << 8) | low;
    }
}


// 获取链接值（内部实现）
static inline
t_uint64 nlt_trie_get_link_val_impl(t_nlt_trie* trie, t_size node_id)
{
    assert(trie && node_id > 0);
    assert(node_id < rs_size(trie->m_is_link));

    t_size link_rank = rs_rank1(trie->m_is_link, node_id);
    return nlt_trie_get_link_val_by_rank(trie, node_id, link_rank);
}

// 获取链接值（公共接口）
t_uint64 nlt_trie_get_link_val(t_nlt_trie *trie, t_size node_id)
{
    return nlt_trie_get_link_val_impl(trie, node_id);
}

/* 递归获取首字符（处理嵌套）*/
t_uint8 label_first_byte_nested(t_nlt_trie* trie, t_size node_id)
{
    assert(trie && node_id > 0);
    if (trie->m_use_fast_label)
        return nlt_trie_fast_label_at(trie, node_id);

    /* 循环处理链接节点链 */
    while(rs_is1(trie->m_is_link, node_id))
    {
        t_size link_rank = rs_rank1(trie->m_is_link, node_id);
        t_uint64 link_val = nlt_trie_get_link_val_by_rank(trie, node_id, link_rank);

        /* 判断链接值含义 */
        if(link_val >= trie->m_core_max_link_val)
        {
            // 指向下一层trie
            node_id = link_val - trie->m_core_max_link_val;
            trie = trie->m_next_trie;
            if(!trie)
                return 0;
        }
        else
        {
            // 指向核心池，返回首字节
            t_size offset = link_val >> trie->m_core_len_bits;
            return trie->m_core_data[offset];
        }
    }
    /* 非链接节点，返回标签 */
    return trie->m_label_data[node_id];
}

/* 获取节点首字符 */
t_uint8 nlt_trie_label_first_byte(t_nlt_trie* trie, t_size node_id)
{
    assert(trie && node_id > 0);
    assert(node_id < rs_size(trie->m_is_link));
    if (trie->m_use_fast_label)
        return nlt_trie_fast_label_at(trie, node_id);

    /* 如果是链接节点，需要递归获取 */
    if(rs_is1(trie->m_is_link,node_id))
    {
        t_uint64 link_val = nlt_trie_get_link_val(trie, node_id);

        if(link_val >= trie->m_core_max_link_val)
        {
            // 指向下一层trie
            t_size next_id = link_val - trie->m_core_max_link_val;
            if(trie->m_next_trie)
            {
                return label_first_byte_nested(trie->m_next_trie, next_id);
            }
            return 0;
        }
        else
        {
            // 指向核心池，直接返回首字符
            t_size offset = link_val >> trie->m_core_len_bits;
            return trie->m_core_data[offset];
        }
    }

    // 普通节点，直接返回标签
    return trie->m_label_data[node_id];
}

/* 获取核心字符串 */
t_int32 nlt_trie_get_core_str(t_nlt_trie *trie,
                              t_size node_id,
                              t_uint8 **out_str,
                              t_size *out_len)
{
    if(!trie || !out_str || !out_len)
        return -1;
    if(!rs_is1(trie->m_is_link, node_id))
        return -1;

    t_uint64 link_val = nlt_trie_get_link_val(trie, node_id);

    if(link_val >= trie->m_core_max_link_val)
    {
        // 指向下一层，无核心字符串
        return -1;
    }

    /* 解码核心字符串 */
    t_size offset = link_val >> trie->m_core_len_bits;
    t_size length = (link_val & trie->m_core_len_mask) + trie->m_core_min_len;

    *out_str = trie->m_core_data + offset;
    *out_len = length;

    return 0;
}

static t_int32 nlt_trie_match_zpath_loop(t_nlt_trie *trie,
                                         t_size node_id,
                                         t_ssize pos,
                                         const t_uint8 *str,
                                         t_ssize slen);

static t_int32 nlt_trie_match_zpath_link(t_nlt_trie *trie,
                                         t_uint64 link_val,
                                         const t_uint8 *str,
                                         t_size slen)
{
    if (!trie || !str) return -1;
    if (link_val < trie->m_core_max_link_val) {
        if (!trie->m_core_data) return -1;
        t_size length = (link_val & trie->m_core_len_mask) + trie->m_core_min_len;
        t_size offset = link_val >> trie->m_core_len_bits;
        if (offset > trie->m_core_size || length > trie->m_core_size - offset)
            return -1;

        t_size skip = 0;
        if (!trie->m_use_fast_label && length > 0) {
            length--;
            skip = 1;
        }
        const t_uint8 *zpath = trie->m_core_data + offset + skip;
        t_size lim = slen < length ? slen : length;
        t_size pos = 0;
        while (pos < lim && str[pos] == zpath[pos]) ++pos;
        return (pos < length) ? -(t_int32)pos : (t_int32)pos;
    }

    if (!trie->m_next_trie) return -1;
    t_size nest_id = (t_size)(link_val - trie->m_core_max_link_val);
    if (trie->m_use_fast_label)
        return nlt_trie_match_zpath_loop(trie->m_next_trie, nest_id, 0,
                                         str, (t_ssize)slen);
    return nlt_trie_match_zpath_loop(trie->m_next_trie, nest_id, -1,
                                     str, (t_ssize)slen);
}

static t_int32 nlt_trie_match_zpath_loop(t_nlt_trie *trie,
                                         t_size node_id,
                                         t_ssize pos,
                                         const t_uint8 *str,
                                         t_ssize slen)
{
    if (!trie || !str) return -1;
    if (node_id >= trie->m_total_states) return -1;
    if (pos > slen) return -(t_int32)pos;

    t_size parent = node_id;
    while (parent != NLT_ROOT_STATE) {
        if (parent >= trie->m_total_states) return -1;
        if (pos == slen)
            return -(t_int32)pos;

        if (rs_is1(trie->m_is_link, parent)) {
            t_size linkRank1 = rs_rank1(trie->m_is_link, parent);
            t_uint64 high_bits = nlt_uint_vector_get(trie->m_next_link, linkRank1);
            t_uint64 linkVal = trie->m_use_fast_label
                             ? high_bits
                             : ((high_bits << 8) | trie->m_label_data[parent]);

            if (linkVal < trie->m_core_max_link_val) {
                if (!trie->m_core_data) return -1;
                t_size length = (linkVal & trie->m_core_len_mask) + trie->m_core_min_len;
                t_size offset = linkVal >> trie->m_core_len_bits;
                if (offset > trie->m_core_size || length > trie->m_core_size - offset)
                    return -1;

                const t_uint8 *zpath = trie->m_core_data + offset;
                const t_uint8 *pstr = str + pos;
                t_ssize remain = slen - pos;
                if (remain < 0) return -(t_int32)pos;
                t_size lim = (t_size)remain < length ? (t_size)remain : length;
                t_size i = 0;
                while (i < lim && zpath[i] == pstr[i]) ++i;
                pos += (t_ssize)i;
                if (i < length)
                    return -(t_int32)pos;
            } else {
                if (!trie->m_next_trie) return -1;
                t_size link_id = (t_size)(linkVal - trie->m_core_max_link_val);
                t_int32 pos2 = nlt_trie_match_zpath_loop(trie->m_next_trie,
                                                         link_id, pos,
                                                         str, slen);
                if (pos2 > 0)
                    pos = pos2;
                else
                    return pos2;
            }
        } else if (!trie->m_use_fast_label) {
            if (pos == slen) return -(t_int32)pos;
            if (str[pos] == trie->m_label_data[parent])
                pos++;
            else
                return -(t_int32)pos;
        }

        t_size one_bitpos = rs_select1(trie->m_louds, parent);
        if (trie->m_use_fast_label) {
            if (pos == slen) return -(t_int32)pos;
            t_uint8 ch = nlt_trie_fast_label_at(trie, parent);
            if (str[pos] == ch)
                pos++;
            else
                return -(t_int32)pos;
        }
        if (pos > slen) return -(t_int32)pos;
        parent = one_bitpos - parent - 1;
    }
    return (t_int32)pos;
}

t_int32 nlt_trie_match_zpath(t_nlt_trie *trie, t_size state, t_uint8 *str, t_size len)
{
    assert(trie && str);
    if (!rs_is1(trie->m_is_link, state)) return 0;
    t_uint64 link_val = nlt_trie_get_link_val(trie, state);
    return nlt_trie_match_zpath_link(trie, link_val, str, len);
}

t_size state_move_fast(t_nlt_trie *trie,
                       t_uint8 ch,
                       t_size child0,
                       t_size lcount)
{
    if(0 == lcount)
        return -1;

    if(trie->m_use_fast_label)
    {
        /* FastLabel 模式：标签连续存储 */
        t_uint8* label = trie->m_label_data + child0;

        if(lcount < 36)
        {
            // 少量子节点，线性扫描
            for(t_size i = 0;i<lcount;i++)
            {
                if(label[i]==ch)
                    return child0 + i;
                if(label[i]> ch)
                    break;
            }
        }
        else
        {
            /* 大量子节点：位图索引
             * 布局: labels[0..3] = 4字节头部（每个字节存储对应64位字的popcount）
             *       labels[4..35] = 4×64位位图 (256 bits total)
             */
            t_size i = ch / 64;
            t_size j = ch % 64;

            // 读取对应的64位字
            t_uint64 w;
            memcpy(&w, label + 4 + i * 8, 8);

            // 检查高位是否设置
            if((w>>j)&1)
            {
                // 位已设置，计算rank
                t_size rank = label[i] + popcount_trail(w,j);
                return child0 + rank;
            }
            return -1;
        }
    }
    else
    {
        /* 非 FastLabel：二分查找，每次调用 label_first_byte */
        t_size lo = child0;
        t_size hi = child0 + lcount;
        while (lo < hi)
        {
            t_size mid = (lo+hi)/2;
            t_uint8 mid_ch = nlt_trie_label_first_byte(trie,mid);

            if(mid_ch < ch)
            {
                lo = mid + 1;
            }
            else if(mid_ch > ch)
            {
                hi = mid;
            }
            else
            {
                return mid;
            }
        }
    }
    return -1;
}

/* 状态转移 */
t_size nlt_trie_state_move(t_nlt_trie *trie, t_size parents, t_uint8 ch)
{
    assert(trie);
    assert(parents < rs_size(trie->m_louds)/2);

    /* 1. 通过 LOUDS 的 select0 找到父节点的分界位置 */
    t_size bitpos = rs_select0(trie->m_louds, parents);

    /* 2. 利用 LOUDS 性质计算第一个子节点 ID */
    t_size child0 = bitpos - parents;

    /* 3. 计算子节点数量（连续 1 的长度） */
    t_size lcount = rs_seq_len1(trie->m_louds, bitpos+1);

    /* 4. 在子节点中查找字符 ch */
    return state_move_fast(trie, ch, child0, lcount);
}

/*  查找第一个 >= ch 的子节点 */
t_size nlt_trie_state_move_lower_bound_ex(t_nlt_trie* trie, t_size parent, t_uint8 ch, t_bool *out_found)
{
    assert(trie);
    assert(parent < rs_size(trie->m_louds) / 2);

    /* 1. 通过 LOUDS 的 select0 找到父节点的分界位置 */
    t_size bitpos = rs_select0(trie->m_louds, parent);

    /* 2. 利用 LOUDS 性质计算第一个子节点 ID */
    t_size child0 = bitpos - parent;

    /* 3. 计算子节点数量（连续 1 的长度） */
    t_size lcount = rs_seq_len1(trie->m_louds, bitpos + 1);

    if(0 == lcount) {
        if (out_found) *out_found = 0;
        return NLT_NIL_STATE;
    }

    if (trie->m_use_fast_label) {
        t_uint8 *label = trie->m_label_data + child0;
        if (lcount < 36) {
            t_size lo = 0, hi = lcount;
            while (lo < hi) {
                t_size mid = (lo + hi) / 2;
                if (label[mid] < ch) lo = mid + 1;
                else hi = mid;
            }
            if (out_found) *out_found = (lo < lcount && label[lo] == ch);
            return child0 + lo;
        }
        t_size word_idx = ch / 64;
        t_size bit_pos = ch % 64;
        for (t_size wi = word_idx; wi < 4; ++wi) {
            t_uint64 word_orig, word;
            memcpy(&word_orig, label + 4 + wi * 8, 8);
            word = word_orig;
            if (wi == word_idx) {
                word &= (~0ULL << bit_pos);
            }
            if (word) {
                t_size pos = ctz64_local(word);
                t_size rank = label[wi] + popcount_trail(word_orig, pos);
                if (out_found) *out_found = (wi == word_idx && pos == bit_pos);
                return child0 + rank;
            }
        }
        if (out_found) *out_found = 0;
        return child0 + lcount;
    }
    
    /* 4. 二分查找第一个 >= ch 的子节点 */
    t_size lo = child0;
    t_size hi = child0 + lcount;
    while (lo < hi) {
        t_size mid = (lo + hi) / 2;
        t_uint8 mid_ch = nlt_trie_label_first_byte(trie, mid);
        if (mid_ch < ch)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < child0 + lcount) {
        if (out_found) {
            *out_found = (nlt_trie_label_first_byte(trie, lo) == ch);
        }
        return lo;
    }
    if (out_found) *out_found = 0;
    return child0 + lcount;
}

t_size nlt_trie_state_move_lower_bound(t_nlt_trie* trie, t_size parent, t_uint8 ch)
{
    t_bool found = 0;
    return nlt_trie_state_move_lower_bound_ex(trie, parent, ch, &found);
}

t_size nlt_trie_state_move_no_link(t_nlt_trie *trie, t_size parent, t_uint8 ch)
{
    assert(trie);
    assert(!trie->m_use_fast_label);
    assert(rs_max_rank1(trie->m_is_link) == 0);
    return nlt_trie_state_move(trie, parent, ch);
}

t_size nlt_trie_state_move_lower_bound_no_link(t_nlt_trie *trie, t_size parent,
                                               t_uint8 ch, t_bool *out_found)
{
    assert(trie);
    assert(!trie->m_use_fast_label);
    assert(rs_max_rank1(trie->m_is_link) == 0);

    t_size bitpos = rs_select0(trie->m_louds, parent);
    t_size child0 = bitpos - parent;
    t_size lcount = rs_seq_len1(trie->m_louds, bitpos + 1);
    if (!lcount) {
        if (out_found) *out_found = 0;
        return NLT_NIL_STATE;
    }

    t_uint8 *label = trie->m_label_data + child0;
    t_size lo = 0, hi = lcount;
    while (lo < hi) {
        t_size mid = (lo + hi) / 2;
        if (label[mid] < ch) lo = mid + 1;
        else hi = mid;
    }
    if (out_found) *out_found = (lo < lcount && label[lo] == ch);
    return child0 + lo;
}

t_size nlt_trie_state_move_lower_bound_smart(t_nlt_trie *trie, t_size parent,
                                             t_uint8 ch, t_bool *out_found)
{
    if (!trie) {
        if (out_found) *out_found = 0;
        return NLT_NIL_STATE;
    }
    if (!trie->m_use_fast_label && rs_max_rank1(trie->m_is_link) == 0)
        return nlt_trie_state_move_lower_bound_no_link(trie, parent, ch, out_found);
    return nlt_trie_state_move_lower_bound_ex(trie, parent, ch, out_found);
}

/* ============================================================================
 * 辅助查询函数
 * ============================================================================ */

 // 获取子节点数量
t_size nlt_trie_num_children(t_nlt_trie *trie, t_size parent)
{
    if(!trie || parent >= rs_size(trie->m_louds) / 2)
        return 0;
    t_size bitpos = rs_select0(trie->m_louds, parent);

    return rs_seq_len1(trie->m_louds, bitpos + 1);
}

// 获取父节点 ID
t_size nlt_trie_get_parent(t_nlt_trie *trie, t_size child)
{
    if(!trie || 0 == child || child >= trie->m_total_states)
        return NLT_NIL_STATE;
    return rs_select1(trie->m_louds, child) - child - 1;
}

// 获取嵌套层数
t_size nlt_trie_nest_level(t_nlt_trie *trie)
{
    t_size level = 0;
    while (trie)
    {
        level++;
        trie = trie->m_next_trie;
    }
    return level;
}

// 计算内存占用
t_size nlt_trie_mem_size(t_nlt_trie *trie)
{
    if(!trie)
        return 0;
    
    t_size size = 0;
    size += rs_mem_size(trie->m_louds);
    size += rs_mem_size(trie->m_is_link);
    size += rs_mem_size(trie->m_is_term);
    size += nlt_uint_vector_mem_size(trie->m_next_link);
    size += trie->m_total_states;
    size += trie->m_layer_id_rank_size * sizeof(t_nlt_layer_id_rank);
    size += trie->m_layer_id_rank_size * sizeof(t_nlt_layer_ref);
    size += trie->m_zpath_cache_cap;
    size += trie->m_next_trie ? nlt_trie_mem_size(trie->m_next_trie) : trie->m_core_size;
    return size;
}

t_size nlt_trie_core_mem_size(t_nlt_trie *trie)
{
    for (t_nlt_trie *cur = trie ? trie->m_next_trie : NULL; cur; cur = cur->m_next_trie) {
        if (cur->m_core_size)
            return cur->m_core_size;
    }
    return 0;
}


/* ============================================================================
 * 字符串恢复接口实现
 * ============================================================================ */

/* 辅助：原地反转 [beg, end) */
static void reverse_range(t_uint8 *beg, t_uint8 *end) {
    while (beg < --end) { t_uint8 t = *beg; *beg++ = *end; *end = t; }
}

static t_int32 tpl_restore_string_loop(t_nlt_trie *trie, t_size node_id,
                                       t_uint8 *str, t_size *len, t_size capacity);

static t_int32 tpl_restore_string_loop_ex(t_nlt_trie *trie, t_size node_id,
                                          t_uint8 *str, t_size *len,
                                          t_size capacity, t_bool reverse)
{
    if (!trie || !str || !len || node_id >= trie->m_total_states) return -1;
    t_size str_old_size = *len;
    t_size parent = node_id;
    while (parent != NLT_ROOT_STATE) {
        t_size old_size = *len;
        if (rs_is1(trie->m_is_link, parent)) {
            t_uint64 link_val = nlt_trie_get_link_val(trie, parent);
            if (link_val < trie->m_core_max_link_val) {
                t_size offset = link_val >> trie->m_core_len_bits;
                t_size zlen = (link_val & trie->m_core_len_mask) + trie->m_core_min_len;
                if (!trie->m_core_data || offset > trie->m_core_size ||
                    zlen > trie->m_core_size - offset || *len + zlen > capacity)
                    return -1;
                memcpy(str + *len, trie->m_core_data + offset, zlen);
                *len += zlen;
            } else {
                t_size link_id = link_val - trie->m_core_max_link_val;
                if (!trie->m_next_trie ||
                    tpl_restore_string_loop(trie->m_next_trie, link_id, str, len, capacity) != 0)
                    return -1;
            }
            if (reverse) reverse_range(str + old_size, str + *len);
        } else {
            if (!trie->m_use_fast_label) {
                if (*len >= capacity) return -1;
                str[(*len)++] = trie->m_label_data[parent];
            }
        }
        if (trie->m_use_fast_label) {
            if (*len >= capacity) return -1;
            str[(*len)++] = nlt_trie_fast_label_at(trie, parent);
        }
        parent = nlt_trie_get_parent(trie, parent);
    }
    if (reverse) reverse_range(str + str_old_size, str + *len);
    return 0;
}

static t_int32 tpl_restore_string_loop(t_nlt_trie *trie, t_size node_id,
                                       t_uint8 *str, t_size *len, t_size capacity)
{
    return tpl_restore_string_loop_ex(trie, node_id, str, len, capacity, false);
}

t_int32 nlt_trie_restore_string(t_nlt_trie *trie, t_size node_id,
                                 t_uint8 *str, t_size capacity)
{
    if (!trie || !str || node_id >= rs_size(trie->m_louds) / 2) return -1;
    t_size len = 0;
    if (tpl_restore_string_loop_ex(trie, node_id, str, &len, capacity, false) != 0)
        return -1;
    return (t_int32)len;
}

t_int32 nlt_trie_restore_dawg_string(t_nlt_trie *trie, t_size node_id,
                                      t_uint8 *str, t_size capacity)
{
    if (!trie || !str || node_id >= rs_size(trie->m_louds) / 2) return -1;
    t_size len = 0;
    if (tpl_restore_string_loop_ex(trie, node_id, str, &len, capacity, true) != 0)
        return -1;
    return (t_int32)len;
}

t_int32 nlt_trie_restore_next_string(t_nlt_trie *trie, t_size node_id,
                                     t_uint8 *str, t_size capacity)
{
    if (!trie || !str || node_id == 0 || node_id >= trie->m_total_states) return -1;
    if (!rs_is1(trie->m_is_link, node_id)) return -1;
    t_uint64 link_val = nlt_trie_get_link_val(trie, node_id);
    t_size len = 0;
    if (link_val < trie->m_core_max_link_val) {
        t_size offset = link_val >> trie->m_core_len_bits;
        t_size zlen = (link_val & trie->m_core_len_mask) + trie->m_core_min_len;
        if (!trie->m_core_data || offset + zlen > trie->m_core_size || zlen > capacity) return -1;
        memcpy(str, trie->m_core_data + offset, zlen);
        return (t_int32)zlen;
    }
    if (!trie->m_next_trie) return -1;
    t_size link_id = link_val - trie->m_core_max_link_val;
    if (tpl_restore_string_loop(trie->m_next_trie, link_id, str, &len, capacity) != 0)
        return -1;
    return (t_int32)len;
}

t_void nlt_match_context_init(t_nlt_match_context *ctx)
{
    if (!ctx) return;
    memset(ctx, 0, sizeof(*ctx));
}

t_void nlt_match_context_destroy(t_nlt_match_context *ctx)
{
    if (!ctx) return;
    free(ctx->zbuf);
    memset(ctx, 0, sizeof(*ctx));
}

static t_int32 nlt_match_context_reserve(t_nlt_match_context *ctx, t_size cap)
{
    if (!ctx) return -1;
    if (ctx->zbuf_cap >= cap) return 0;
    t_uint8 *nb = (t_uint8 *)realloc(ctx->zbuf, cap ? cap : 1);
    if (!nb) return -1;
    ctx->zbuf = nb;
    ctx->zbuf_cap = cap;
    return 0;
}

static t_int32 nlt_trie_reserve_zpath_cache(t_nlt_trie *trie, t_size cap)
{
    if (!trie) return -1;
    if (trie->m_zpath_cache_cap >= cap) return 0;
    t_uint8 *nb = (t_uint8 *)realloc(trie->m_zpath_cache, cap ? cap : 1);
    if (!nb) return -1;
    trie->m_zpath_cache = nb;
    trie->m_zpath_cache_cap = cap;
    return 0;
}

t_int32 nlt_trie_get_zpath_data(t_nlt_trie *trie, t_size node_id,
                                t_nlt_match_context *ctx,
                                t_uint8 **out_str, t_size *out_len)
{
    if (!trie || !out_str || !out_len || node_id == 0 ||
        node_id >= trie->m_total_states || !rs_is1(trie->m_is_link, node_id))
        return -1;

    t_uint64 link_val = nlt_trie_get_link_val(trie, node_id);
    if (link_val < trie->m_core_max_link_val) {
        t_size offset = link_val >> trie->m_core_len_bits;
        t_size zlen = (link_val & trie->m_core_len_mask) + trie->m_core_min_len;
        if (!trie->m_core_data || offset > trie->m_core_size ||
            zlen > trie->m_core_size - offset)
            return -1;
        t_size skip = trie->m_use_fast_label ? 0 : 1;
        if (zlen < skip) return -1;
        *out_str = trie->m_core_data + offset + skip;
        *out_len = zlen - skip;
        return 0;
    }

    if (!trie->m_next_trie) return -1;
    t_size nest_id = link_val - trie->m_core_max_link_val;
    t_size cap = trie->m_next_trie->m_max_strlen + 1;
    t_uint8 *buf = NULL;
    if (ctx) {
        if (nlt_match_context_reserve(ctx, cap) != 0) return -1;
        buf = ctx->zbuf;
    } else {
        if (nlt_trie_reserve_zpath_cache(trie, cap) != 0) return -1;
        buf = trie->m_zpath_cache;
    }

    t_size len = 0;
    if (tpl_restore_string_loop(trie->m_next_trie, nest_id, buf, &len, cap) != 0)
        return -1;
    t_size skip = trie->m_use_fast_label ? 0 : 1;
    if (len < skip) return -1;
    if (ctx) ctx->zbuf_size = len;
    *out_str = buf + skip;
    *out_len = len - skip;
    return 0;
}

t_int32 nlt_trie_get_zpath_len(t_nlt_trie* trie, t_size node_id, t_uint8** out_str, t_size* out_len)
{
    return nlt_trie_get_zpath_data(trie, node_id, NULL, out_str, out_len);
}

t_int32 nlt_trie_get_zpath_fixed(t_nlt_trie *trie, t_size node_id,
                                 t_uint8 *out, t_size capacity,
                                 t_size *out_len)
{
    if (!trie || !out || !out_len || node_id == 0 || node_id >= trie->m_total_states)
        return -1;
    t_nlt_match_context ctx;
    nlt_match_context_init(&ctx);
    t_uint8 *zstr = NULL;
    t_size zlen = 0;
    t_int32 ret = nlt_trie_get_zpath_data(trie, node_id, &ctx, &zstr, &zlen);
    if (ret != 0) {
        nlt_match_context_destroy(&ctx);
        return ret;
    }
    if (zlen > capacity) {
        nlt_match_context_destroy(&ctx);
        return -1;
    }
    if (zlen) memcpy(out, zstr, zlen);
    *out_len = zlen;
    nlt_match_context_destroy(&ctx);
    return 0;
}

/* ============================================================================
 * 序列化函数
 * ============================================================================ */
t_ssize nlt_trie_serialize(t_nlt_trie *trie, t_file_handle fp)
{
    if(!trie || !fp)
        return -1;
    t_ssize total = 0;

    /* 写入元数据 */
    t_uint64 meta[10];
    meta[0] = trie->m_total_states;
    meta[1] = trie->m_core_size;
    meta[2] = trie->m_core_len_bits;
    meta[3] = trie->m_core_min_len;
    meta[4] = trie->m_core_max_link_val;
    meta[5] = trie->m_total_zpath_len;
    meta[6] = trie->m_max_strlen;
    meta[7] = trie->m_use_fast_label ? 1 : 0;
    meta[8] = trie->m_next_trie ? 1 : 0;
    meta[9] = 0; /* 预留位 */

    if (fwrite(meta, sizeof(t_uint64), 10, fp) != 10)
        return -1;
    total += sizeof(meta);

    /* 序列化 m_louds */
    t_ssize n = rs_serialize(trie->m_louds, fp);
    if (n < 0)
        return -1;
    total += n;

    /* 序列化 m_is_link */
    n = rs_serialize(trie->m_is_link, fp);
    if (n < 0)
        return -1;
    total += n;

    /* 序列化 m_is_term */
    n = rs_serialize(trie->m_is_term, fp);
    if (n < 0)
        return -1;
    total += n;

    /* 序列化 m_next_link */
    n = nlt_uint_vector_serialize(trie->m_next_link, fp);
    if (n < 0)
        return -1;
    total += n;

    /* 序列化 m_label_data 和 m_core_data（分两段写入）*/
    t_size label_size = trie->m_total_states + trie->m_core_size;
    if (trie->m_total_states > 0)
    {
        if (fwrite(trie->m_label_data, 1, trie->m_total_states, fp) != trie->m_total_states)
            return -1;
        total += trie->m_total_states;
    }
    if (trie->m_core_size > 0)
    {
        if (fwrite(trie->m_core_data, 1, trie->m_core_size, fp) != trie->m_core_size)
            return -1;
        total += trie->m_core_size;
    }
    if (label_size > 0)
    {
        /* 8 字节对齐 */
        t_size padding = (8 - (label_size % 8)) % 8;
        if (padding > 0)
        {
            t_uint8 pad[8] = {0};
            if (fwrite(pad, 1, padding, fp) != padding)
                return -1;
            total += padding;
        }
    }

    /* 递归序列化下一层 */
    if (trie->m_next_trie)
    {
        n = nlt_trie_serialize(trie->m_next_trie, fp);
        if (n < 0)
            return -1;
        total += n;
    }

    return total;
}

t_ssize nlt_trie_deserialize(t_nlt_trie *trie, t_file_handle fp)
{
    if (!trie || !fp)
        return -1;

    nlt_trie_clear(trie);
    t_ssize total = 0;

    /* 读取元数据 */
    t_uint64 meta[10];
    if (fread(meta, sizeof(t_uint64), 10, fp) != 10)
        return -1;
    total += sizeof(meta);

    trie->m_total_states = meta[0];
    trie->m_core_size = meta[1];
    trie->m_core_len_bits = (t_uint8)meta[2];
    trie->m_core_min_len = (t_uint8)meta[3];
    trie->m_core_max_link_val = meta[4];
    trie->m_total_zpath_len = meta[5];
    trie->m_max_strlen = (t_uint32)meta[6];
    if ((meta[7] & ~1ULL) != 0) {
        return -1;
    }
    trie->m_use_fast_label = (meta[7] & 1ULL) ? 1 : 0;
    t_bool has_next = (t_bool)meta[8];

    trie->m_core_len_mask = trie->m_core_len_bits ? ((1ULL << trie->m_core_len_bits) - 1) : 0;

    /* 反序列化 m_louds */
    t_ssize n = rs_deserialize(trie->m_louds, fp);
    if (n < 0)
        return -1;
    total += n;

    /* 反序列化 m_is_link */
    n = rs_deserialize(trie->m_is_link, fp);
    if (n < 0)
        return -1;
    total += n;

    /* 反序列化 m_is_term */
    n = rs_deserialize(trie->m_is_term, fp);
    if (n < 0)
        return -1;
    total += n;

    /* 反序列化 m_next_link */
    n = nlt_uint_vector_deserialize(trie->m_next_link, fp);
    if (n < 0)
        return -1;
    total += n;

    /* 反序列化 m_label_data 和 m_core_data（分两段读取，连续分配）*/
    t_size label_size = trie->m_total_states + trie->m_core_size;
    if (label_size > 0)
    {
        trie->m_label_data = (t_uint8 *)malloc(label_size);
        if (!trie->m_label_data)
            return -1;

        if (trie->m_total_states > 0 &&
            fread(trie->m_label_data, 1, trie->m_total_states, fp) != trie->m_total_states)
        {
            free(trie->m_label_data); trie->m_label_data = NULL;
            return -1;
        }
        if (trie->m_core_size > 0 &&
            fread(trie->m_label_data + trie->m_total_states, 1, trie->m_core_size, fp) != trie->m_core_size)
        {
            free(trie->m_label_data); trie->m_label_data = NULL;
            return -1;
        }
        total += label_size;
        trie->m_core_data = trie->m_label_data + trie->m_total_states;

        /* 跳过对齐填充 */
        t_size padding = (8 - (label_size % 8)) % 8;
        if (padding > 0)
        {
            fseek(fp, padding, SEEK_CUR);
            total += padding;
        }

        trie->m_core_data = trie->m_label_data + trie->m_total_states;
    }

    /* 递归反序列化下一层 */
    if (has_next)
    {
        trie->m_next_trie = nlt_trie_create(0);
        if (!trie->m_next_trie)
            return -1;

        n = nlt_trie_deserialize(trie->m_next_trie, fp);
        if (n < 0)
            return -1;
        total += n;
    }

    if (rs_size(trie->m_is_term) == trie->m_total_states)
        nlt_trie_init_for_term(trie);

    return total;
}

t_void nlt_trie_print_stats(t_nlt_trie *trie, FILE *fp)
{
    if (!trie || !fp)
        return;

    t_size level = 0;
    t_nlt_trie *cur = trie;
    while (cur)
    {
        if (level == 0)
            fprintf(fp, "NestLoudsTrie Statistics:\n");
        else
            fprintf(fp, "\n  [Nested Level %zu]:\n", level);

        fprintf(fp, "  TotalStates : %zu\n", cur->m_total_states);
        fprintf(fp, "  CoreSize    : %zu bytes\n", cur->m_core_size);
        fprintf(fp, "  MemSize     : %zu bytes\n", nlt_trie_mem_size(cur));
        fprintf(fp, "  MaxStrLen   : %u\n", cur->m_max_strlen);
        fprintf(fp, "  FastLabel   : %s\n", cur->m_use_fast_label ? "Yes" : "No");
        fprintf(fp, "  LinkNodes   : %zu\n", rs_max_rank1(cur->m_is_link));
        fprintf(fp, "  ZPathLen    : %llu\n", (unsigned long long)cur->m_total_zpath_len);

        cur = cur->m_next_trie;
        level++;
    }
    fprintf(fp, "  NestLevel   : %zu\n", level);
}

t_bool nlt_trie_verify(t_nlt_trie *trie)
{
    if (!trie)
        return 0;

    /* 验证基本约束 */
    if (!trie->m_louds || !trie->m_is_link || !trie->m_is_term || !trie->m_next_link)
    {
        printf("Verification failed: !trie->m_louds || !trie->m_is_link || !trie->m_is_term || !trie->m_next_link\n");
        return 0;
    }
        
    if (!rs_verify(trie->m_louds) || !rs_verify(trie->m_is_link) ||
        (rs_size(trie->m_is_term) && !rs_verify(trie->m_is_term)))
        {
        printf("Verification failed: rank_select verify failed\n");
        return 0;
    }
    if (!nlt_uint_vector_verify(trie->m_next_link))
    {
        printf("Verification failed: !nlt_uint_vector_verify(trie->m_next_link)\n");
        return 0;
    }

    /* 验证 m_next_link 大小 */
    t_size expected_link_size = rs_max_rank1(trie->m_is_link);
    if (nlt_uint_vector_size(trie->m_next_link) != expected_link_size)
    {
        printf("Verification failed: nlt_uint_vector_size(trie->m_next_link) != expected_link_size\n");
        return 0;
    }

    /* 验证 LOUDS 大小 */
    if (rs_size(trie->m_louds) != 2 * trie->m_total_states + 1)
        return 0;

    /* 验证 m_is_link 大小 */
    if (rs_size(trie->m_is_link) != trie->m_total_states)
        return 0;

    if (rs_size(trie->m_is_term) != 0 && rs_size(trie->m_is_term) != trie->m_total_states)
        return 0;

    if (trie->m_label_data == NULL && trie->m_total_states != 0)
        return 0;

    for (t_size node = 1; node < trie->m_total_states; ++node) {
        if (rs_is1(trie->m_is_link, node)) {
            t_uint64 link_val = nlt_trie_get_link_val(trie, node);
            if (link_val < trie->m_core_max_link_val) {
                if (!trie->m_core_data) return 0;
                t_size offset = link_val >> trie->m_core_len_bits;
                t_size zlen = (link_val & trie->m_core_len_mask) + trie->m_core_min_len;
                if (offset > trie->m_core_size || zlen > trie->m_core_size - offset)
                    return 0;
            } else {
                if (!trie->m_next_trie) return 0;
                t_size next_id = (t_size)(link_val - trie->m_core_max_link_val);
                if (next_id >= trie->m_next_trie->m_total_states)
                    return 0;
            }
        }
    }

    for (t_size parent = 0; parent < trie->m_total_states; ++parent) {
        t_size bitpos = rs_select0(trie->m_louds, parent);
        t_size child0 = bitpos - parent;
        t_size lcount = rs_seq_len1(trie->m_louds, bitpos + 1);
        if (child0 + lcount > trie->m_total_states) return 0;
        if (trie->m_use_fast_label && lcount >= 36) {
            const t_uint8 *label = trie->m_label_data + child0;
            t_size pc = 0;
            for (t_size wi = 0; wi < 4; ++wi) {
                if (label[wi] != pc) return 0;
                t_uint64 word;
                memcpy(&word, label + 4 + wi * 8, 8);
                pc += popcount_trail(word, 64);
            }
            if (pc != lcount) return 0;
        }
    }

    /* 递归验证下一层 */
    if (trie->m_next_trie)
    {
        if (!nlt_trie_verify(trie->m_next_trie))
            return 0;
    }

    return 1;
}

/**
 * @file nlt_trie.h
 * @brief NestLoudsTrie 核心结构的完整 C 语言实现
 *
 * 对应 ToplingZip 中的 NestLoudsTrieTpl
 * 实现完整的 LOUDS 编码 Trie 树，支持：
 * 1. 链接节点（DAWG 压缩）
 * 2. 核心字符串池（Core String Pool）
 * 3. 嵌套 Trie（Nested Trie）
 * 4. FastLabel 优化
 */

#ifndef NLT_TRIE_H
#define NLT_TRIE_H

#include "utils.h"
#include "nlt_config.h"
#include "nlt_intvector.h"
#include "nlt_types.h"
#include "rank_select.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define NLT_NIL_STATE ((t_size) - 1) /* 无效状态 */
#define NLT_ROOT_STATE 0             /* 根节点 */
#define NLT_MAX_CHILDREN 256         /* 最大子节点数 */

#define NLT_OK 0
#define NLT_ERR (-1)
#define NLT_ERR_UNSUPPORTED (-2)
#define NLT_ERR_OOM (-3)
#define NLT_ERR_INVALID (-4)

    /* ====================================== 核心数据结构 =========================================== */

    typedef struct nlt_trie t_nlt_trie;
    typedef struct nlt_match_context t_nlt_match_context;
    typedef struct nlt_layer_id_rank t_nlt_layer_id_rank;
    typedef struct nlt_layer_ref t_nlt_layer_ref;

    struct nlt_match_context
    {
        t_size root;
        t_size pos;
        t_size zidx;
        t_uint8 *zbuf;
        t_size zbuf_size;
        t_size zbuf_cap;
    };

    struct nlt_layer_id_rank
    {
        t_size id;
        t_size rank;
    };

    struct nlt_layer_ref
    {
        t_size beg;
        t_size end;
        t_size mid;
    };

    struct nlt_trie
    {
        // louds编码相关
        t_rank_select *m_louds;         // LOUDS 位向量，编码 Trie 拓扑结构
        t_rank_select *m_is_link;       // 标记节点是否为链接节点
        t_rank_select *m_is_term;       // 标记终止节点
        t_nlt_uint_vector *m_next_link; // 链接值数组（高位部分）

        // 标签数据
        t_uint8 *m_label_data; // 节点标签数组 + 核心字符串池  m_label_data[0]是逻辑根节点，它不包含任何有效的数据信息
        t_size m_label_size;  // 用于存储节点标签（label）的数组的实际元素个数
        t_uint8 *m_core_data;  // 指向核心字符串池起始位置

        // 核心池参数
        t_size m_core_size;         // 核心字符串池总字节数
        t_size m_core_len_mask;     // 长度掩码：(1 << m_core_len_bits) - 1
        t_uint8 m_core_len_bits;    // 长度编码所需位数
        t_uint8 m_core_min_len;     // 核心字符串最小长度
        t_size m_core_max_link_val; // 分界值：< 此值指向核心池，>= 此值指向下一层

        // 嵌套结构
        t_nlt_trie *m_next_trie; // 指向下一层

        // 统计信息
        t_size m_total_states;      // 节点总数
        t_uint64 m_total_zpath_len; // 压缩路径总长度
        t_uint32 m_max_strlen;      // 最大字符串长度

        t_bool m_use_fast_label; // 是否使用 FastLabel 模式
        t_bool m_owns_memory;    // 是否拥有内存（非mmap模式）

        // lower_bound / dict_rank 辅助结构
        t_nlt_layer_id_rank *m_layer_id_rank;
        t_size m_layer_id_rank_size;
        t_size m_layer_id_rank_cap;
        t_nlt_layer_ref *m_layer_ref;
        t_size m_max_layer_id;
        t_size m_max_layer_size;

        // get_zpath_data 在无外部 MatchContext 时使用的临时缓冲
        t_uint8 *m_zpath_cache;
        t_size m_zpath_cache_cap;
    };

    // 创建空的 NestLoudsTrie
    t_nlt_trie *nlt_trie_create(t_bool m_use_fast_label);

    // 销毁 NestLoudsTrie，释放所有内存
    t_void nlt_trie_destroy(t_nlt_trie *trie);

    // 清空 Trie，重置为空状态
    t_void nlt_trie_clear(t_nlt_trie *trie);

    // /**
    //  * @brief 从排序的 Key 数组构建 Trie
    //  * @param keys Key 数组指针数组（必须已按字典序排序）
    //  * @param key_lens 每个 Key 的长度数组
    //  * @param count Key 数量
    //  * @param config 配置参数
    //  * @return 0 成功，-1 失败
    //  * - keys 必须按字典序排序
    //  * - 会自动构建 LOUDS、链接节点、核心池
    //  * - 根据 config 决定是否嵌套
    //  */
    t_int32 nlt_trie_build_strpool(t_nlt_trie *trie,
                      t_uint8 **keys, t_size *key_lens,
                      t_size count, t_nlt_config *config,
                      t_size *out_link_vec);

    /*
     * Patricia-style build entry. This is the stage-1 FastLabel-capable build
     */
    t_int32 nlt_trie_build_patricia(t_nlt_trie *trie,
                      t_uint8 **keys, t_size *key_lens,
                      t_size count, t_nlt_config *config,
                      t_size *out_link_vec);

    t_int32 nlt_trie_build(t_nlt_trie *trie,
                      t_uint8 **keys, t_size *key_lens,
                      t_size count, t_nlt_config *config,
                      t_size *out_link_vec);

    /**
     * @brief 状态转移：从 parent 节点通过字符 ch 转移到子节点
     * @param parent 父节点 ID
     * @param ch 转移字符
     * @return 子节点 ID，失败返回 NLT_NIL_STATE
     *
     * 这是查询的核心函数，用于逐字符匹配 Key
     * 算法流程：
     * 1. 通过 m_louds.select0(parent) 找到父节点的子节点范围
     * 2. 计算第一个子节点 ID：child0 = bitpos - parent
     * 3. 计算子节点数量：lcount = m_louds.one_seq_len(bitpos+1)
     * 4. 在 [child0, child0+lcount) 范围内查找字符 ch
     */
    t_size nlt_trie_state_move(t_nlt_trie *trie, t_size parents, t_uint8 ch);

    /**
     * @brief 匹配压缩路径（ZPath）
     * @param state 当前节点
     * @param str 待匹配字符串
     * @param len 字符串长度
     * @return 匹配的字符数；不匹配返回 -pos（pos 为首次不匹配位置）
     * 用于处理链接节点的压缩路径。如果 state 是链接节点且指向核心池，则匹配核心字符串
     */
    t_int32 nlt_trie_match_zpath(t_nlt_trie *trie, t_size state, t_uint8 *str, t_size len);

    /**
     * @brief 检查节点是否为链接节点（压缩节点）
     * @param node_id 节点 ID
     * @return true 表示是链接节点
     * 位置: nest_louds_trie.hpp:253-256
     */
    static inline t_bool nlt_trie_is_pzip(t_nlt_trie *trie, t_size node_id)
    {
        return trie && node_id < rs_size(trie->m_is_link) && rs_is1(trie->m_is_link, node_id);
    }

    /**
     * @brief 获取链接值
     *
     * @param node_id 节点 ID
     * @return 链接值（64位）

     * 位置: nest_louds_trie.hpp:178
     *
     * 链接值有两种含义：
     * - < m_core_max_link_val: 指向核心字符串池
     *   - 高位：offset = linkVal >> m_core_len_bits
     *   - 低位：length = (linkVal & m_core_len_mask) + m_core_min_len
     * - >= m_core_max_link_val: 指向下一层 Trie
     *   - node_id = linkVal - m_core_max_link_val
     */
    t_uint64 nlt_trie_get_link_val(t_nlt_trie *trie, t_size node_id);

    /**
     * @brief 通过链接秩获取链接值（优化版本）
     * @param node_id 节点 ID
     * @param link_rank 链接秩（已计算好的 rank1 值）
     * @return 链接值
     */
    t_uint64 nlt_trie_get_link_val_by_rank(t_nlt_trie *trie, t_size node_id, t_size link_rank);

    /**
     * @brief 获取节点的首字符
     * @param node_id 节点 ID
     * @return 首字符
     * 非 FastLabel 模式下，可能需要递归到下一层或核心池
     */
    t_uint8 nlt_trie_label_first_byte(t_nlt_trie *trie, t_size node_id);

    /**
     * @brief 获取核心字符串
     * @param node_id 节点 ID
     * @param out_str 输出字符串指针
     * @param out_len 输出字符串长度
     * @return 0 成功，-1 失败
     */
    t_int32 nlt_trie_get_core_str(t_nlt_trie *trie,
                                  t_size node_id,
                                  t_uint8 **out_str,
                                  t_size *out_len);

    /**
     * @brief 状态转移：查找第一个 >= ch 的子节点
     * @param parent 父节点 ID
     * @param ch 目标字符
     * @return 第一个 >= ch 的子节点 ID；无子节点返回 NLT_NIL_STATE。
     *         未精确命中时仍返回 lower_bound state，不返回 NIL。
     */
    t_size nlt_trie_state_move_lower_bound(t_nlt_trie *trie, t_size parent, t_uint8 ch);

    t_size nlt_trie_state_move_lower_bound_ex(t_nlt_trie *trie, t_size parent, t_uint8 ch, t_bool *out_found);
    t_size nlt_trie_state_move_no_link(t_nlt_trie *trie, t_size parent, t_uint8 ch);
    t_size nlt_trie_state_move_lower_bound_no_link(t_nlt_trie *trie, t_size parent, t_uint8 ch, t_bool *out_found);
    t_size nlt_trie_state_move_lower_bound_smart(t_nlt_trie *trie, t_size parent, t_uint8 ch, t_bool *out_found);

    /**
     * @brief 获取节点的子节点数量
     * @param parent 父节点 ID
     * @return 子节点数量
     */
    t_size nlt_trie_num_children(t_nlt_trie *trie, t_size parent);

    /**
     * @brief 检查节点是否有子节点
     * @param parent 父节点 ID
     * @return true 表示有子节点
     */
    static inline t_bool nlt_trie_has_children(t_nlt_trie *trie, t_size parent)
    {
        return nlt_trie_num_children(trie, parent) > 0;
    }

    /**
     * @brief 获取父节点
     * @param child 子节点 ID
     * @return 父节点 ID
     */
    t_size nlt_trie_get_parent(t_nlt_trie *trie, t_size child);

    /**
     * @brief 获取总节点数
     *
     * @param trie Trie 结构
     * @return 节点总数
     * 位置: nest_louds_trie.hpp:169
     */
    static inline t_size nlt_trie_get_states(t_nlt_trie *trie)
    {
        return trie ? trie->m_total_states : 0;
    }

    // 获取嵌套层数
    t_size nlt_trie_nest_level(t_nlt_trie *trie);

    // 获取占用的内存（字节）
    t_size nlt_trie_mem_size(t_nlt_trie *trie);

    // 获取核心池内存占用
    t_size nlt_trie_core_mem_size(t_nlt_trie *trie);

    /**
     * @brief 从节点还原完整字符串
     * @param trie Trie 结构
     * @param node_id 节点 ID
     * @param str 输出缓冲区
     * @param capacity 缓冲区容量
     * @return 字符串长度，失败返回 -1
     *
     * 通过回溯父节点路径还原从根到指定节点的完整字符串
     */
    t_int32 nlt_trie_restore_string(t_nlt_trie *trie, t_size node_id, t_uint8 *str, t_size capacity);

    t_int32 nlt_trie_restore_dawg_string(t_nlt_trie *trie, t_size node_id, t_uint8 *str, t_size capacity);

    t_int32 nlt_trie_restore_next_string(t_nlt_trie *trie, t_size node_id, t_uint8 *str, t_size capacity);

    /**
     * @brief 获取链接节点的 zpath 长度和指针
     * @param trie Trie 结构
     * @param node_id 节点 ID（必须是链接节点）
     * @param out_str 输出字符串指针
     * @param out_len 输出字符串长度
     * @return 0 成功，-1 失败
     *
     * 支持核心池链接和下一层 Trie 链接。下一层 Trie 链接返回的指针指向
     * trie 内部临时缓冲，下次调用可能失效。
     */
    t_int32 nlt_trie_get_zpath_len(t_nlt_trie *trie, t_size node_id, t_uint8 **out_str, t_size *out_len);

    t_int32 nlt_trie_get_zpath_data(t_nlt_trie *trie, t_size node_id,
                                    t_nlt_match_context *ctx,
                                    t_uint8 **out_str, t_size *out_len);

    t_int32 nlt_trie_get_zpath_fixed(t_nlt_trie *trie, t_size node_id,
                                     t_uint8 *out, t_size capacity,
                                     t_size *out_len);

    t_void nlt_match_context_init(t_nlt_match_context *ctx);
    t_void nlt_match_context_destroy(t_nlt_match_context *ctx);

    t_int32 nlt_trie_init_for_term(t_nlt_trie *trie);
    t_size nlt_trie_state_begin(t_nlt_trie *trie);
    t_size nlt_trie_state_end(t_nlt_trie *trie);
    t_size nlt_trie_state_next(t_nlt_trie *trie, t_size state);
    t_size nlt_trie_state_prev(t_nlt_trie *trie, t_size state);
    t_size nlt_trie_state_to_dict_rank(t_nlt_trie *trie, t_size state);
    t_size nlt_trie_dict_rank_to_state(t_nlt_trie *trie, t_size rank);
    /**
     * @brief 精确点查压缩后的 Trie。
     * @return 1 表示命中，0 表示未命中，负数表示参数或结构错误。
     */
    t_int32 nlt_trie_exact_match(t_nlt_trie *trie,
                                 const t_uint8 *word, t_size len,
                                 t_size *out_state,
                                 t_size *out_index,
                                 t_size *out_dict_rank);
    t_int32 nlt_trie_lower_bound(t_nlt_trie *trie,
                                 const t_uint8 *word, t_size len,
                                 t_size *out_state,
                                 t_size *out_index,
                                 t_size *out_dict_rank,
                                 t_bool *out_found);
    t_int32 nlt_trie_lower_bound_impl(t_nlt_trie *trie,
                                      t_nlt_match_context *ctx,
                                      const t_uint8 *word, t_size len,
                                      t_size *out_state,
                                      t_size *out_index,
                                      t_size *out_dict_rank,
                                      t_bool *out_found);

    // 序列化到文件：当前为 C-only 格式
    t_ssize nlt_trie_serialize(t_nlt_trie *trie, t_file_handle fp);

    // 从文件反序列化：当前为 C-only 格式
    t_ssize nlt_trie_deserialize(t_nlt_trie *trie, t_file_handle fp);

    // 打印统计信息
    t_void nlt_trie_print_stats(t_nlt_trie *trie, FILE *fp);

    // 验证数据完整性
    t_bool nlt_trie_verify(t_nlt_trie *trie);

#ifdef __cplusplus
}
#endif

#endif // NLT_TRIE_H

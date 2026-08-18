# NestLoudsTrie

基于 **LOUDS（Level-Order Unary Degree Sequence）** 编码的紧凑 Trie 树 C 语言实现，用于为海量有序字符串建立压缩索引。在极低内存占用下提供 O(|query|) 的精确匹配、前缀匹配、下界查找与字典序遍历，并支持序列化到磁盘后零拷贝加载。

核心思路：用**三个紧凑位图**替代传统 Trie 中的大量指针，用**片段压缩**消除公共前缀冗余，用**递归嵌套**处理长尾字符串。

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
![Language](https://img.shields.io/badge/language-C11-blue.svg)

## 核心特性

- **LOUDS 位图编码**：用 `2N+1` 位表示整棵树的拓扑结构，配合 O(1) Rank / O(log n) Select 的位向量实现无指针节点导航
- **三层压缩机制**：
  - 普通节点：单字符标签，适合短前缀
  - 核心字符串池：中等长度公共片段压缩存储，支持 3 级去重压缩
  - 嵌套 Trie：长片段递归构建下一层 Trie，深度可配置
- **丰富的查询能力**：
  - 精确匹配 / 前缀匹配 / lower_bound 下界查找
  - 字典序排名双射（state ↔ dict_rank），无需遍历即可回答「第 k 个键是什么」
  - 正反向迭代器（seek / next / prev）
- **FastLabel 加速**：对子节点数 ≥ 36 的大度数节点使用 256 bit 位图，实现 O(1) 子节点查找
- **序列化支持**：紧凑二进制格式，支持 mmap 零拷贝加载
- **高层 C ABI 封装**：
  - **FullKV Store**：压缩键索引 + 值池的完整键值存储
  - **LevelDB Block Index**：可直接嵌入 LevelDB 的 SSTable 块索引

## 快速开始

### 环境要求

- C11 编译器（gcc / clang）
- GNU Make
- libm（数学库）

### 构建

```bash
# 构建静态库 lib/libnestloudstrie.a
make

# 仅构建核心库（不含 LevelDB/FullKV 封装）
make core-lib
```

### 运行测试

```bash
# 构建并运行全部单元测试（基于 Unity 框架）
make test
```

### 安装

```bash
# 拷贝头文件与静态库到 dist/（可用 PREFIX=... 指定目录）
make install
```

安装后在你的项目中链接：

```bash
gcc -I dist/include your_app.c dist/lib/libnestloudstrie.a -lm -o your_app
```

## 使用示例

### 基础 Trie

```c
#include <stdio.h>
#include <string.h>
#include "nlt_trie.h"

int main(void) {
    /* 键必须预先按字典序排序 */
    const char *words[] = {"apple", "apply", "banana", "band", "cat"};
    t_size count = sizeof(words) / sizeof(words[0]);

    t_uint8 *keys[8];
    t_size key_lens[8];
    for (t_size i = 0; i < count; i++) {
        keys[i] = (t_uint8 *)words[i];
        key_lens[i] = strlen(words[i]);
    }

    t_nlt_trie *trie = nlt_trie_create(0);
    t_nlt_config *config = nlt_config_create();
    config->isInputSorted = 1;  /* 输入已按字典序排序 */

    if (nlt_trie_build_patricia(trie, keys, key_lens, count, config, NULL) != NLT_OK) {
        fprintf(stderr, "build failed\n");
        return 1;
    }

    /* 精确匹配 */
    t_size state, index, dict_rank;
    const char *query = "banana";
    if (nlt_trie_exact_match(trie, (const t_uint8 *)query, strlen(query),
                             &state, &index, &dict_rank) == 1) {
        printf("found '%s', dict_rank = %zu\n", query, dict_rank);
    }

    /* 下界查找：第一个 >= 查询串的键 */
    t_bool found;
    const char *lb = "banc";
    if (nlt_trie_lower_bound(trie, (const t_uint8 *)lb, strlen(lb),
                             &state, &index, &dict_rank, &found) == NLT_OK) {
        printf("lower_bound('%s') -> dict_rank = %zu, exact = %d\n",
               lb, dict_rank, found);
    }

    nlt_config_destroy(config);
    nlt_trie_destroy(trie);
    return 0;
}
```

### LevelDB 块索引

```c
#include <stdio.h>
#include <string.h>
#include "nlt_leveldb_index.h"

int main(void) {
    /* 索引键必须严格按字节序排序且无重复 */
    const char *keys[] = {"block_0001", "block_0002", "block_0003"};
    nlt_index_entry_t entries[3];
    for (int i = 0; i < 3; i++) {
        entries[i].key = (const uint8_t *)keys[i];
        entries[i].key_len = strlen(keys[i]);
        entries[i].block.offset = (uint64_t)(i * 4096);
        entries[i].block.size = 4096;
    }

    nlt_leveldb_index_t *index = nlt_leveldb_index_create(0);
    nlt_leveldb_build_options_t options;
    nlt_leveldb_build_options_init(&options);
    options.is_input_sorted = 1;  /* 索引键已按字节序排序 */

    if (nlt_leveldb_index_build(index, entries, 3, &options) != NLT_STATUS_OK) {
        fprintf(stderr, "build failed\n");
        return 1;
    }

    /* 点查 */
    nlt_lookup_result_t result;
    if (nlt_leveldb_index_get(index, (const uint8_t *)"block_0002", 10,
                              &result) == NLT_STATUS_OK && result.found) {
        printf("block offset = %llu, size = %llu\n",
               (unsigned long long)result.block.offset,
               (unsigned long long)result.block.size);
    }

    /* 迭代遍历 */
    nlt_leveldb_iter_t *iter = nlt_leveldb_iter_create(index);
    for (nlt_leveldb_iter_seek_to_first(iter);
         nlt_leveldb_iter_valid(iter);
         nlt_leveldb_iter_next(iter)) {
        nlt_block_handle_t block = nlt_leveldb_iter_block(iter);
        printf("rank %zu -> offset %llu\n",
               nlt_leveldb_iter_rank(iter),
               (unsigned long long)block.offset);
    }

    nlt_leveldb_iter_destroy(iter);
    nlt_leveldb_index_destroy(index);
    return 0;
}
```

完整键值存储（FullKV Store）的用法与之类似，详见 [include/nlt_fullkv_store.h](include/nlt_fullkv_store.h)。

## 配置说明

通过 `t_nlt_config`（`nlt_config_create()` 创建）控制构建行为：

| 参数 | 默认值 | 说明 |
|------|--------|------|
| `nestLevel` | 4 | 最大嵌套深度 |
| `nestScale` | 8 | 嵌套触发规模系数 |
| `minFragLen` / `maxFragLen` | 8 / 512 | 片段长度范围 |
| `minLinkStrLen` | 3 | 转为链接节点的最小片段长度 |
| `corestrCompressLevel` | 1 | 核心池压缩级别（0~3，越高越省内存、构建越慢） |
| `useMixedCoreLink` | 1 | 混合策略：短/高频片段入核心池，长/低频片段入嵌套 Trie |
| `fastLabel` | 0 | FastLabel 位图加速开关 |
| `isInputSorted` | 0 | 输入键是否已排序 |

配置项也可通过环境变量覆盖，前缀为 `NestLoudsTrie_`（如 `NestLoudsTrie_nestLevel`、`NestLoudsTrie_minFragLen`），见 `nlt_config_init_from_env()`。

LevelDB / FullKV 封装层提供了对应的 `nlt_leveldb_build_options_t` / `nlt_fullkv_build_options_t`，使用 `*_build_options_init()` 初始化即可。

## 项目结构

```
NestLoudsTrie/
├── include/                # 公共头文件
│   ├── nlt_trie.h          # 核心 Trie API
│   ├── rank_select.h       # Rank-Select 位向量
│   ├── nlt_intvector.h     # 变长整数向量
│   ├── nlt_config.h        # 构建配置
│   ├── nlt_fullkv_store.h  # FullKV 键值存储 C ABI
│   └── nlt_leveldb_index.h # LevelDB 块索引 C ABI
├── src/                    # 实现
├── test/
│   ├── unit/               # 单元测试
│   └── unity/              # Unity 测试框架
├── docs/                   # 设计文档与图表
├── Makefile
└── LICENSE
```

## 文档

- [算法设计文档](NestLoudsTrie算法设计文档.md)：LOUDS 编码原理与算法推导
- [项目技术文档](docs/项目技术文档.md)：数据结构、构建/查询流程、序列化格式详解

## 注意事项

- **键必须预先按字典序（字节序）排序**后再调用构建接口，且不允许重复
- 键为长度限定的字节串，允许包含 `\0`
- 链接值小于 `m_core_max_link_val` 时指向核心池，大于等于时指向下一层嵌套 Trie
- 序列化格式为 C-only 格式，加载侧需使用匹配的构建配置

## License

本项目基于 [MIT License](LICENSE) 开源。

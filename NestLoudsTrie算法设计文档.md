# NestLoudsTrie 技术分享 — 模块详解

## 项目概述

NestLoudsTrie 是一个基于 LOUDS（Level-Order Unary Degree Sequence）编码的空间高效 Trie 树的 C 语言实现。该系统以简洁位向量编码树拓扑结构，支持单字符普通节点、可变长度片段压缩节点以及递归嵌套子 Trie 三种存储模式，为海量有序键值数据提供紧凑索引和高效查询能力。

系统整体由核心 Trie 数据结构、Rank-Select 简洁位向量、变长整数向量、构建引擎、查询引擎以及高层应用接口六个模块组成，对外暴露 C ABI 接口，可嵌入 LevelDB 等存储系统使用。

---

## 模块一：Rank-Select 位向量 — 系统的骨架引擎

### 1.1 设计目标

要在压缩 Trie 中支持节点导航（找子节点、找父节点、数子节点个数），需要能做两件事：

- **Rank**：问"位置 pos 之前有几个 1？"
- **Select**：问"第 k 个 1 在哪里？"

传统做法用数组存这些值，对 N 个节点每个操作 O(1) 但需要 O(N) 额外空间。Rank-Select 技术让这两个操作在几乎是常数时间内完成，且存储开销仅为原始 bit 本身 + 少量缓存。

### 1.2 存储结构：256-bit 分块

将整个位向量按 256 bit 一组切分为多个 **t_rs_line**。每个 line 64 字节，正好对齐一条 CPU 缓存行：

```
┌───────────┬──────────────────┬─────────────────────┬──────────────┐
│ rlev1 (4B)│ rlev2[4] (4×1B)   │ bits[4] (4×8B=32B)  │ padding (24B)│
│全局rank1计数│4个字内增量rank1   │  256 bit 实际位数据    │ 对齐至64B     │
└───────────┴──────────────────┴─────────────────────┴──────────────┘
```

- **rlev1**：在该 line 开始**之前**，整个位向量中已经出现了多少个 1。
- **rlev2[0..3]**：当前 line 内，在每个 64-bit 字**之前**，该 line 内已经出现了多少个 1（值范围 0~64，用 uint8 足够）。
- **bits[0..3]**：4 个 uint64，承载 256 bit 的实际数据。
- **padding[24]**：把整结构体凑到 64 字节，对齐 CPU 缓存行。

### 1.3 Rank 操作的实现（O(1) 三步法）

以 `rs_rank1(pos)` 为例（pos 是位下标），问"pos 位置之前有几个 1"：

```
Step 1: line_idx = pos / 256          → 找到所在块
        base_rank = lines[line_idx].rlev1   → 该块之前的全局 rank1

Step 2: word_idx = (pos % 256) / 64   → 块内第几个 64 位字
        base_rank += lines[line_idx].rlev2[word_idx]  → 加上字前增量

Step 3: bit_in_word = pos % 64
        取 word 的低 bit_in_word 位，做 popcount
        base_rank += popcount(word & mask)
```

**关键技巧**：

- mask 的生成利用了"全 1 移位"技巧：`(1ULL << (bw+1)) - 1` 得到一个低位全 1 掩码。
- popcount 用编译器内置 `__builtin_popcountll`，在 x86 上编译为单条 `POPCNT` 指令。
- 如果编译器不支持则用软件实现（分治并行加法：`(x & 0x5555...) + ((x>>1) & 0x5555...)` 模式）。

**时间复杂度**：3 次数组查表 + 1 次 popcount = 常数 O(1)。

### 1.4 Select 操作的实现（O(log n) 两级跳）

以 `rs_select1(id)` 为例，问"第 id 个 1 在哪？"：

**第一级：采样加速**

构建时按 4096 bit 间隔（`NLT_RS_SELECT_SAMPLE`）记录采样。例如第 0、4096、8192...个 1 分别落在哪个 line。

```
samp = id / 4096
lo_line = sel1_cache[samp]      // 第 id 个 1 一定在这之后的某个 line 里
hi_line = sel1_cache[samp + 1] + 1  // 且一定在这之前的某个 line 里
```

直接跳过中间绝大部分 line。

**第二级：line 间二分**

在 [lo_line, hi_line) 内，用 `rlev1` 二分查找。因为 `rlev1[i]` 记录的是第 i 个 line 开始前的 rank1，它是单调的，所以可以二分。

```
while lo_line < hi_line:
    mid = (lo_line + hi_line) / 2
    if lines[mid].rlev1 <= id:  lo_line = mid + 1
    else:                       hi_line = mid
```

最终确定 id 落在 `li = lo_line - 1` 这个 line 里。

**第三级：字内扫描**

```
offset = id - lines[li].rlev1       // 在该 line 内的第几个 1
for wi in 0..3:
    wc = popcount(lines[li].bits[wi])
    if offset < wc:                 // 找到了，在这个字里
        while offset > 0:           // 用 "w &= w-1" 技巧逐个消掉最低位的 1
            w &= w - 1
            offset--
        return li*256 + wi*64 + ctz(w)   // __builtin_ctzll 找到最终位位置
    else:
        offset -= wc
```

**关键技巧**：

- `ctz`（count trailing zeros）同样用编译器内置 `__builtin_ctzll`，编译为 `TZCNT` 或 `BSF` 指令。
- 字内消 1 用 `w &= w - 1`，这是经典的位运算技巧，每次消掉最低位的 1。

### 1.5 seq_len1 / seq_len0 — LOUDS 导航的核心操作

这两个操作在 Trie 导航中频繁使用（如计算子节点数量）。

**seq_len1(pos)**：从位置 pos 开始，连续有多少个 1。

实现方式：

```
// 从 pos 所在的 64 位字开始
w = bits[li].bits[wi] >> bw            // 右移消掉低位
while true:
    zeroes = ~w                          // 取反找 0
    if zeroes != 0:
        return cnt + ctz(zeroes)         // 第一个 0 出现的位置 = 连续 1 的数量
    cnt += 64 - bw                       // 整个字全是 1，跳过
    bw = 0; wi++;                        // 换下一个字
    if wi >= 4: li++; wi = 0;           // 换下一行
```

**为什么重要**：在 LOUDS 编码中，每个节点的子节点序列是"k个1+0"，seq_len1 可以直接得到子节点数量。

### 1.6 一个容易被忽略的细节：最后一行的零填充

```
if nlines > 0 && (num_bits % 256):
    rem = num_bits % 256
    sw = rem / 64
    last->bits[sw] &= (1ULL << (rem % 64)) - 1    // 只保留有效位
    for w > sw: last->bits[w] = 0                  // 后面的字全部清零
```

如果不做这一步，`seq_len1` 在到达有效位末尾后继续读"垃圾位"，就可能返回错误结果。这个 bug 在原 C++ 代码中就有。

---

## 模块二：变长整数向量 — 差分编码压缩

### 2.1 设计目标

Trie 中的 link 节点需要存储一个 uint64 的"跳转目标"，可能是核心池偏移，也可能是下一层 Trie 的节点 ID。如果所有 link 值都完整存 8 字节，浪费巨大。变长整数向量根据实际值的范围自适应选择 1~64 位的宽度来存储。

### 2.2 核心思路

对一组 uint64 值 `{v0, v1, ..., vn-1}`：

1. **找到 min_val = 最小值**
2. **delta_i = v_i - min_val**（差分编码，所有 delta >= 0）
3. **bits_per_elem = ceil(log2(max_delta + 1))**（表示所有 delta 需要的最少位数）
4. 将 delta 按 LSB 优先排列到连续内存中

存储效果：如果 link 值都在 [1000, 1200] 范围内，范围 200 只需要 8 bit 来表示，而不是 64 bit。

### 2.3 内存布局

元素 i 的起始位置是第 `i * bits_per_elem` 个 bit。按字节连续排列：

- 元素 0 的 delta 占 bits[0] 到 bits[bits_per_elem-1]
- 元素 1 的 delta 占 bits[bits_per_elem] 到 bits[2*bits_per_elem-1]
- ...

末尾追加 7 个字节的安全填充，使得即使在取最后一个元素时做 8 字节非对齐读取（unaligned load）也不会越界。

### 2.4 fast_get 实现（关键性能路径）

```c
// 1. 计算元素 i 的起始位置
t_size bit_pos = i * bits_per_elem;
t_size byte_off = bit_pos >> 3;     // 即 bit_pos / 8
t_size shift = bit_pos & 7;         // 即 bit_pos % 8，字节内偏移

// 2. 非对齐 8 字节加载
t_uint64 word = *(t_uint64*)(data + byte_off);   // 通过 memcpy 安全实现

// 3. 右移到目标位置，掩码取低 bits_per_elem 位
t_uint64 delta = (word >> shift) & mask;

// 4. 加回 min_val 恢复原始值
return delta + min_val;
```

**BMI2 加速**：在支持 BMI2 指令集的 x86-64 上，可以用单条 `_bextr_u64(word, shift, bits_per_elem)` 替换 `(word >> shift) & mask`，省掉一条 AND 指令。

### 2.5 存储空间计算

```c
// bits * num 是总位数，/8 转字节，+7 保证不足一字节也占一字节
// 最后的 +7 是安全填充
mem_size = ((bits_per_elem * num + 7) / 8 + 7) & ~15;  // 对齐到 16 字节
```

### 2.6 set_wire（写入路径）

写入比读取复杂，因为要同时保留目标范围内外的原有位：

```c
// 1. 读取当前 8 字节数据
t_uint64 old = unaligned_load(data + byte_off);

// 2. 清空目标位置的位
t_uint64 cleared = old & ~(mask << shift);

// 3. 写入新的 delta 值
t_uint64 new_data = cleared | (delta << shift);

// 4. 写回
memcpy(data + byte_off, &new_data, 8);
```

---

## 模块三：LOUDS 树拓扑编码 — 如何用一个位图表示整个树

### 3.1 编码规则

LOUDS = Level-Order Unary Degree Sequence。按 BFS 顺序（广度优先、逐层遍历）将每个节点的"出度"编码为一位序列：

- 每个节点编码为：**k 个 1 后面跟着 1 个 0**
  - k = 该节点的子节点数
  - 0 是终结符

- 因此根节点（可能有 k 个子节点）编码为：**1 后面 k 个 1 后面 1 个 0**
  - 最前面的 1 是"超级根"哨兵

**举例**：一颗有 3 个节点的简单 Trie：

```
     root
    /    \
   a      b
  / \      \
 c   d      e

实际上编码在 LOUDS 中是 BFS 序：
1. root: 2 个子节点 (a,b) → "110"
2. a: 2 个子节点 (c,d)     → "110"
3. b: 1 个子节点 (e)       → "10"
4. c: 0 个子节点            → "0"
5. d: 0 个子节点            → "0"
6. e: 0 个子节点            → "0"

最终 LOUDS 序列：10 (root哨兵) + 110 110 10 0 0 0 = "10 110 110 10 0 0 0"
                                             根  a   b  c d e
```

### 3.2 节点导航公式推导

从 LOUDS 编码中推导关键公式，**这是整个查询引擎的数学基础**：

**公式 1：节点 p 的第一个子节点**

```
first_child(p) = select0(p) - p

推导：
- select0(p) 是 LOUDS 中第 p 个 0 的位置
- LOUDS 中第 p 个 0 正好是节点 p 的子序列的终结符
- 因此 p 的第一个子节点 = 该终结符位置 - p
```

**公式 2：节点 p 的子节点数**

```
num_children(p) = seq_len1(select0(p) + 1)

推导：
- select0(p) + 1 是 p 的终结 0 之后的下一个 bit
- 紧接着就是 p 的子节点的开始
- 数接下来连续有多少个 1，就是有多少个子节点
```

**公式 3：节点 p 的父节点**

```
parent(p) = select1(p) - p - 1

推导：
- select1(p) 是第 p 个 1 的位置
- 第 p 个 1 代表节点 p
- select1(p) - p - 1 = 排在这个 1 前面的 0 的数量
- 这些 0 中，最后一个 0 即代表父节点的终结符
```

### 3.3 代码中的实际构建

在 `build_self_trie_tpl` 中每处理一个节点：

```c
// 一个子节点 → push 1
rs_push_back(trie->m_louds, 1);

// 所有子节点处理完 → push 0（终结符）
rs_push_back(trie->m_louds, 0);
```

**不变量**：

- `|m_louds| == 2 * N + 1` （N = 节点总数，多一个根哨兵 1）
- `|m_is_link| == N`
- `max_rank1(m_is_link) == link 节点数`

---

## 模块四：多层压缩架构 — 三种节点 + 三种链接策略

### 4.1 三种存储模式

NestLoudsTrie 中每个非根节点在物理上有三种形态：

| 形态 | 条件 | 标签 | 跳转信息 |
|------|------|------|---------|
| **普通节点** | 片段长度 < minLinkStrLen | label_data[node] = 单字符 | 无 |
| **核心池链接** | 片段 ≥ minLinkStrLen | label_data[node] = 首字符（非FastLabel时） | link_val < core_max_link_val |
| **嵌套Trie链接** | 长片段+嵌套层数>1 | label_data[node] = 首字符（非FastLabel时） | link_val >= core_max_link_val |

### 4.2 链接值编码

```
link_val = (offset << len_bits) | (len - min_len)

其中：
- len_bits = ceil(log2(max_len - min_len + 1))  // 长度编码所需位数
- min_len   = 片段中最短长度
- offset    = 压缩后的字符串在核心池中的起始位置
- len       = 片段的实际长度
```

**区分核心池与嵌套Trie**：

- 如果 `link_val < core_max_link_val`：是核心池引用，`core_max_link_val = core_pool_size << len_bits`
- 如果 `link_val >= core_max_link_val`：是嵌套 Trie 引用，实际节点 ID = `link_val - core_max_link_val`

**非 FastLabel 模式下的编码拆分**：

因为 label 数组只有 1 字节，而 link_val 可能是 64 位值。拆分策略：

```c
label_data[node]    = link_val & 0xFF;           // 低 8 位覆写到标签位置
m_next_link[rank]   = link_val >> 8;              // 高位存入整数向量
```

查询时重建：

```c
link_val = (m_next_link[rank] << 8) | label_data[node];
```

这是一个非常巧妙的"借位复用"技巧：普通节点的 `label_data[node]` 已经是字符值，链接节点的 `label_data[node]` 则被借用存储 link_val 的低 8 位，恰好也是首字符（如果不强制置 0 的话）。

### 4.3 动态分片阈值（等比数列缩放）

每个嵌套层级使用不同的分片上限，越深层级分片越短：

```
q = pow(maxFragLen / minFragLen, 1.0 / (nestLevel + 1))
f1 = minFragLen * q^(curNestLevel+1)
f2 = f1 / q
f3 = f2 / q
maxFragLen0/1/2/3 = ceil(f1/f2/f3)  且上限不超过 MAX_FRAG(253)
```

**为什么这样做**：外层节点占空间比例大，应该用更长的片段获得更高的压缩率；内层片段本来就短，截得太长反而碎片化。

### 4.4 三种链接构建策略的切换逻辑

构建完 LOUDS 拓扑后，根据**判断条件**选择策略：

```
需要嵌套吗？= (核心池数据量 * nestScale > 原始输入字符串总字节数) 且 (curNestLevel > 1)
```

- **是 → build_nested**（或 build_mixed 如果 useMixedCoreLink=true）：
  - 创建一个新的 `m_next_trie`，将所有 zpath 片段作为新 key 递归构建
  - 构建出的 `next_link_vec` 就是每个片段在下层 Trie 中的终止节点 ID

- **否 → build_core**：
  - 将所有 zpath 片段写入核心字符串池
  - 调用 compress_core 压缩冗余
  - 生成 `(offset << len_bits) | (len - min_len)` 格式的 link_val

### 4.5 build_mixed 混合策略详细逻辑

这是最复杂的策略。核心思想是"短的进池，长的嵌套"：

```c
// 分类规则
for i in zpath_count:
    if zpaths[i].len <= MAX_SHORT_STR_LEN  or  isHiFreq(seq_id):
        → 进核心池
    else:
        → 进嵌套Trie
```

分类后分别构建，最后 merge：核心池的 link_vals 保持原值（< core_max_link_val），嵌套的 next_link_vec 每个值加上 core_max_link_val 作为偏移（>= core_max_link_val）。

查询时通过 `link_val >= core_max_link_val` 直接判断指向哪一边。

---

## 模块五：核心字符串池三级压缩 — 最精彩的部分

### 5.1 问题背景

假设我们有这些 key 片段：

```
depreciation
depository
deprive
connectivity
concert
conclude
condemnation
```

如果直接拼接（depreciationdepositorydepriveconnectivityconcertconcludecondemnation），大量子串重复出现。

### 5.2 Level 1 — 前缀消除（Sort + Dedup）

**步骤**：

1. **按内容排序**：将所有片段按字符串内容 ASCII 顺序排序

   ```
   concert, conclude, condemnation, connectivity, depreciation, depository, deprive
   ```

2. **反转字符串**：变成逆序（方便后续前缀比较）

   ```
   trecnoc, edulcnoc, noitanmednoc, ytivitcennoc, noitaicerped, yrotisoped, evirped
   ```

3. **消除相邻前缀重复**：逐对比较相邻字符串

   ```c
   if (zpaths[i-1].len >= zpaths[i].len &&
       memcmp(zpaths[i].str, zpaths[i-1].str, zpaths[i].len) == 0) {
       // 当前串完全被前一个串覆盖（是其前缀）
       zpaths[i].str = zpaths[i-1].str;  // 共享指针
   } else {
       // 不重叠，写入新位置
       memmove(new_pool + offset, zpaths[i].str, zpaths[i].len);
   }
   ```

4. **再次反转**恢复原始顺序

**效果**：消除相同后缀（反转后变前缀）的冗余。类似字典序排列后相邻字符串共享前缀。

### 5.3 Level 2 — 双遍 3-byte 哈希去重

**核心数据结构**：

- `bucket[]`：数组实现的哈希表（开放寻址），大小取尽量大的质数
- `hhlink[]`：链表指针数组，处理哈希冲突（位置 i 存储冲突链表的下一个索引）

**第一遍（Pass 1）**：

对每个长度 >= 3 的字符串，遍历其每个 3-byte 窗口（滑动步长 1）：

```c
for j = 0 to len-3:
    hash = nlt_binary_to_int_high3(src + pos + j) % nBucket
    // 映射高3字节到hash值，避免 ASCII 低位重复
    // nlt_binary_to_int_high3 = (b[0]<<16) | (b[1]<<8) | (b[2])

    // 在冲突链中查找
    while bucket[hash] != UINT32_MAX:
        hit = bucket[hash]
        if memcmp(p[hit], src+pos+j, 3) == 0:
            goto found  // 已存在相同的3字节序列
        hash = hhlink[hit]

    // 不存在，插入
    bucket[hash] = zippedSize + j   // 记录这个 3-byte 窗口在输出池中的位置
```

如果找到了已存在的 3-byte 窗口，说明可以从已有数据中引用。如果没找到，就写入新位置并更新哈希表。

**关键点**：`nlt_binary_to_int_high3` 用高 3 字节做 hash（big-endian），能有效区分不同的 3 字节组合，而低位字符往往集中在相同范围（如都是小写字母）。

**第二遍（Pass 2）**：

第一遍去重后，重新哈希、用更长的前缀（4-byte 或最多 8-byte）在更小的池中再做一次去重。因为第一次压缩后池变小了，可能有新的重叠可以消除。

```c
// 最多匹配 maxZipLen=8 字节的前缀
for j = ...:
    hashMod = unaligned_load_u32(src2 + pos + j) % nBucket  // 4字节做hash
    while bucket[hashMod] != UINT32_MAX:
        hit = bucket[hashMod]
        if memcmp(p + hit, src2 + pos + j, prefixLen) == 0:
            goto found  // 找到了 prefixLen 字节的前缀匹配
```

**效果**：第二遍用更长的匹配窗口，消除第一遍无法处理的 4~8 字节重叠。

### 5.4 Level 3 — 双向 3+4 byte 哈希重叠搜索

Level 2 是"单向"哈希（只在插入前查已存在的数据），Level 3 实现**双向搜索**：

**数据结构**（同时维护两张表）：

- `bucket3 + hhlink3`：3-byte 指纹哈希表
- `bucket4 + hhlink4`：4-byte 指纹（uint32 整行读取）哈希表

**正向搜索**（插入时的已有数据匹配，和 Level 2 相同）：

```c
// 4-byte 匹配
hashMod = unaligned_load_u32(src + pos) % nBucket
while (bucket4[hashMod] not empty):
    hit = bucket4[hashMod]
    if hit + len <= zippedSize && memcmp(p + hit, src + pos, len) == 0:
        // 完全匹配！直接引用已有数据
        zpaths[i].str = p + hit
        goto found
```

**反向搜索**（插入后把自身也加入哈希表，供后面的数据回搜）：

```c
// 插入当前字符串的每个 3-byte 窗口
nlt_hash_insert_head3(p, bucket3, hhlink3, nBucket,
                       pos, pos + len - 2,  // 范围
                       pos, pool_capacity)

// 插入当前字符串的每个 4-byte 窗口
nlt_hash_insert_head4(p, bucket4, hhlink4, nBucket,
                       pos + 1, pos + len - 3,
                       pool_capacity)

// 交叉区域：检查新数据的尾部是否与前一个数据的开头重叠
if i > 0:
    if pos >= 2:
        hash_insert_head3(bucket3, pos-2, pos, ...)  // 前向2字节的3-byte窗口
    if pos >= 3:
        hash_insert_head4(bucket4, pos-3, pos, ...)  // 前向3字节的4-byte窗口
```

**效果**：能捕捉到"新串的前缀 = 老串的后缀"或"老串的前缀 = 新串的后缀"两种重叠方向，比单向哈希更彻底地消除冗余。

### 5.5 三级压缩效果对比

| Level | 方法 | 时间复杂度 | 空间压缩率 | 适用场景 |
|-------|------|-----------|-----------|---------|
| 1 | ASCII 排序 + 前缀消除 | O(n log n) | 中等 | 消除后缀/前缀重复 |
| 2 | 3-byte 哈希双遍 | O(n) | 较好 | 任意位置短字串重叠 |
| 3 | 3+4-byte 双向哈希 | O(n) | 最好 | 最彻底的冗余消除 |

### 5.6 compress_core 调度函数

```c
compress_core(zpaths, count, &pool, &pool_size, level) {
    // Level 1 总是执行（排序去重是基础）
    ret = compress_core_level_1(...)
    if ret != OK || level == 1: return ret

    // Level 2/3 可选
    if level == 2: return compress_core_level_2(...)
    return compress_core_level_3(...)
}
```

---

## 模块六：BFS 拓扑构建 — 如何从 sorted keys 构建 Trie

### 6.1 输入约定

输入：排序后的键集合（按字典序升序）。

```
排序示例：
  concert
  conclude
  condemnation
  connectivity
  depreciation
  depository
  deprive
```

### 6.2 BFS 区间表示

用三元组 `t_bfs_range{begRow, endRow, begCol}` 表示一个 BFS 区间：

- `begRow`：排好序的 keys 中，从第几行开始属于当前区间
- `endRow`：到第几行（不包含）结束
- `begCol`：当前比较到了第几个字符列（前缀深度）

### 6.3 逐列推进算法

维护 q1 和 q2 两个队列。每轮处理 q1 中所有区间：

**步骤 1：在当前列按字符分组**

对区间 `{begRow, endRow, begCol}`，在 begCol 列扫描每个 key 的字符：

```c
while childBegRow < endRow:
    ch = keys[childBegRow][parentBegCol]
    childEndRow = upper_bound(keys, childBegRow, endRow, parentBegCol, ch)
    // childEndRow 是第一个不同于 ch 的行，即 [childBegRow, childEndRow) 都是 ch
```

**步骤 2：判定片段长度**

对每组同字符 key，用以下策略决定 childBegCol：

- **策略 A（多串）**：`childBegCol = unmatch_pos(first, last, begCol+1, endCol)`
  - 找 group 中 first 和 last 的**第一个不同字符位置**
  - 因为 keys 是有序的，first 和 last 是字典序最远的两条，它们之间所有 key 至少在该深度内一致

- **策略 C（分隔符感知）**：在 [minFragLen1, maxFragLen1] 区间内扫描
  - 正向：从 min 开始找第一个分隔符（`\r\n\0` 等）
  - 反向：从 max 开始往前找第一个分隔符或标点符号

- **策略 D（默认）**：`childBegCol = childEndCol = parentBegCol + maxFragLen0`
  - 直接用最大片段长度切分

**步骤 3：标记 link 或 plain 节点**

```c
fragStrLen = childBegCol - parentBegCol  // 片段全长
fragStrLen -= (fastLabel ? 1 : 0)        // FastLabel 首字符在 bitmap 中，不计入

if fragStrLen >= minLinkStrLen:
    // 链接节点：push label + is_link=1 + zpath
    rs_push_back(m_is_link, 1)
    push zpath {内容 = keys[begRow][nestBegCol .. childBegCol]}
else:
    // 普通节点：push label + is_link=0
    rs_push_back(m_is_link, 0)
```

**步骤 4：推入子队列**

```c
rs_push_back(m_louds, 1)                  // 一个子节点标记
if childBegRow < childEndRow:
    push q2 {beg=childBegRow, end=childEndRow, col=childBegCol}
```

**步骤 5：当前区间收敛**

所有子节点处理完：

```c
rs_push_back(m_louds, 0)  // 子序列终结符
```

**步骤 6：换层**

`swap(q1, q2)` — 下一轮 BFS 层处理 q2 中刚推入的子区间。

### 6.4 终止字符串处理

当一个区间中某一行的 key 恰好到达末尾（key_len == childBegCol），说明这个 key 已经被完全匹配：

```c
if childBegStrLen == childBegCol:
    node_id = |m_is_link| - 1                // 当前节点 ID
    for j in [childBegRow .. childEndRow)    // 可能多行同值
        if key_lens[j] == childBegCol:
            out_link_vec[seq_ids[j]] = node_id   // key j 终止于此节点
```

---

## 模块七：FastLabel 加速 — 大度数节点的 O(1) 查找

### 7.1 动机

LOUDS 的标准子节点查找需要用 `label_first_byte()` 对子节点区间做二分查找。当某个节点的子节点数很大（如 200+ 个子节点）时，即使二分也是 O(log 200) ≈ 8 次比较。

### 7.2 实现原理

当节点的子节点数 >= 36（经验阈值），不使用逐个标签的方式，而是改为一个 **256-bit 位图 + 4 字节 popcount 头**（共 36 字节）：

```
Byte 0-3:  bitmap[0]  = 低 64 位（字符 0~63 的存在性）
Byte 4-7:  bitmap[1]  = 中 64 位（字符 64~127）
Byte 8-11: bitmap[2]  = 中 64 位（字符 128~191）
Byte 12-15: bitmap[3] = 高 64 位（字符 192~255）
Byte 16-19: popcount 头 bytes[0..3] = 每个64位字之前的 popcount 累计
Byte 20-27: 填充对齐
Byte 28-35: 填充
```

### 7.3 子节点查找

```c
// 测试字符 ch 是否在某些子节点中
word_idx = ch / 64
bit_pos = ch % 64
if (bitmap[word_idx] & (1ULL << bit_pos)) == 0:
    return 不存在

// 找到了，计算它是第几个子节点
count = popcount_header[word_idx]    // 前 word_idx 个64位字的总 popcount
mask = (1ULL << bit_pos) - 1
count += popcount(bitmap[word_idx] & mask)  // 当前字内该位之前的 popcount
return count
```

时间复杂度：**O(1)**，只需要查 2 次数组、2 次 popcount。

---

## 模块八：查询引擎 — 完整查询流程

### 8.1 字符级状态转移 `nlt_trie_state_move(parent, ch)`

```c
// 1. 定位子节点区间
zero_terminator = rs_select0(m_louds, parent)  // 父节点的子序列终结 0
child0 = zero_terminator - parent              // 第一个子节点 ID
count = rs_seq_len1(m_louds, zero_terminator + 1)  // 子节点数量

// 2. 在子节点 [child0, child0+count) 中二分查找 ch
//    每次比较调用 label_first_byte(node) 获取节点首字符

// 3. 找到了返回子节点 ID，没找到返回 NLT_NIL_STATE
```

### 8.2 压缩路径匹配 `nlt_trie_match_zpath(trie, node, input, len)`

对于链接节点，需要匹配压缩片段：

**核心池链接**：

```c
offset = link_val >> len_bits
frag_len = (link_val & len_mask) + min_len
// 逐字节比较 input 和 core_data[offset .. offset+frag_len)
matched_len = 首次失配的位置  // 返回匹配长度
```

**嵌套 Trie 链接**：

```c
// 递归进入 m_next_trie
// 从目标节点向根遍历，收集沿途标签
// 逐层匹配
```

### 8.3 精确匹配 `nlt_trie_exact_match`

完整流程：

```c
current_node = 0              // 根节点
pos = 0                       // 输入字符串位置
while pos < input_len:
    if is_link(current_node):
        // 先匹配压缩片段
        matched = match_zpath(current_node, input + pos, remaining)
        if matched < 0: return NOT_FOUND
        pos += matched

    // 单字符状态转移
    current_node = state_move(current_node, input[pos])
    if current_node == NIL: return NOT_FOUND
    pos++

// 检查是否是终止节点
if is_term(current_node):
    return {state = current_node, dict_rank = rank1(m_is_term, current_node)}
else:
    return NOT_FOUND
```

### 8.4 字典序排名双射

**state → dict_rank**（状态 → 排名）：

```c
// 从当前节点向根回溯，累加每个"分支"之前的终结节点数
// 在每层中，累加比当前节点更小的兄弟子树的终结节点数
```

**dict_rank → state**（排名 → 状态）：

```c
// BFS层 + layer_ref 二分
// 先确定在哪一层 → 再确定在该层的哪个位置
```

这使得可以 O(log n) 地随机访问第 k 个 key，无需遍历。

---

## 模块九：序列化/反序列化

### 9.1 二进制格式

```
[Header: 10 × uint64 = 80 bytes]
  ├── m_total_states
  ├── m_core_size
  ├── m_core_len_bits
  ├── m_core_min_len
  ├── m_core_max_link_val
  ├── m_total_zpath_len
  ├── m_max_strlen
  ├── m_use_fast_label
  ├── has_next_trie
  └── reserved (0)

[m_louds 序列化数据]       ← 含 sel0/1 采样缓存
[m_is_link 序列化数据]
[m_is_term 序列化数据]
[m_next_link 序列化数据]
[m_label_data: total_states 字节]
[m_core_data: core_size 字节]
[8 字节对齐填充]
[递归: m_next_trie 序列化数据]  ← 仅当 has_next_trie=1
```

### 9.2 mmap 零拷贝加载

`deserialize` 可以接受一块已映射的内存指针，直接将内部指针指向它（`m_owns_memory = false`），无需 malloc + memcpy。

---

## 模块十：配置系统

通过环境变量覆盖所有配置（前缀 `NestLoudsTrie_`）：

| 环境变量 | 含义 | 默认值 |
|---------|------|--------|
| `NestLoudsTrie_nestLevel` | 最大嵌套层数 | 4 |
| `NestLoudsTrie_minFragLen` | 最小片段长度 | 8 |
| `NestLoudsTrie_maxFragLen` | 最大片段长度 | 512 |
| `NestLoudsTrie_minLinkStrLen` | 成为链接节点的最小长度 | 3 |
| `NestLoudsTrie_corestrCompressLevel` | 核心池压缩级别（1/2/3） | 1 |
| `NestLoudsTrie_useMixedCoreLink` | 启用混合链接策略 | true |
| `NestLoudsTrie_debugLevel` | 调试级别 | 0 |
| `NestLoudsTrie_nestScale` | 嵌套触发比例 | 8 |
| `NestLoudsTrie_fastLabel` | 启用 FastLabel 加速 | false |
| `NestLoudsTrie_isInputSorted` | 输入是否已排序 | false |
| `NestLoudsTrie_enableQueueCompression` | 队列压缩 | true |
| `NestLoudsTrie_tmpDir` | 临时目录 | "" |
| `NestLoudsTrie_tmpLevel` | 临时文件级别 | 0 |

---

## 总结

NestLoudsTrie 的压缩策略是多层次的：

1. **LOUDS 编码**：用 2N+1 个 bit 表示 N 个节点的树拓扑，lattice compression。
2. **变长整数向量**：差分编码 + 自适应位宽，link 值不用全 64 位存储。
3. **片段压缩**：将多条 key 的公共长前缀合并为一个 link 节点，原始字符串存于核心池。
4. **核心池三级压缩**：排序去重 → 3-byte 哈希去重 → 双向哈希去重，逐步消除冗余。
5. **递归嵌套**：大型片段不直接压缩存储，而是递归构建下层 Trie，利用更深的层级结构进一步压缩。
6. **DAWG 后缀压缩**：反向构建 Trie，消除公共后缀。

整个系统的核心 trade-off 是：构建时间换查询时间和存储空间。通过预计算 Rank-Select 缓存、FastLabel 位图、layer_ref 二分结构等，换取查询时的 O(1) 或 O(log n) 性能。这正是 LOUDS Trie 系列数据结构的精髓。

---

## 技术分享重点建议

建议在分享过程中，重点突出以下四个最精彩的实现细节：

1. **Rank-Select 的 256-bit 分块设计**：如何用两级 rank 缓存实现 O(1) rank，以及 select 的采样加速
2. **LOUDS 节点导航公式推导**：`first_child = select0(p) - p` 这三条公式背后的数学原理
3. **核心池三级压缩算法**：每一级的策略差异和逐步消除冗余的思路
4. **链接值编码的借位复用技巧**：如何在不增加存储的情况下，在同一个 byte 位置同时支持普通字符和链接值

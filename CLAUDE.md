# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

NestLoudsTrie is a C implementation of a space-efficient trie data structure using LOUDS (Level-Order Unary Degree Sequence) encoding. This is an in-progress port from the C++ ToplingZip implementation, providing compressed string indexing with nested trie support.

**Current Status:** Core data structures implemented, but compilation errors exist and testing infrastructure is incomplete.

## Architecture

### Core Components

**LOUDS Trie Structure** ([nlt_trie.h](include/nlt_trie.h), [nlt_trie.c](src/nlt_trie.c))
- Main trie implementation using LOUDS bit-vector encoding for topology
- Supports three storage modes:
  - Direct labels: Single characters stored in `m_label_data`
  - Core string pool: Compressed strings in `m_core_data` for fragments ≥ minLinkStrLen
  - Nested tries: Recursive trie layers via `m_next_trie` pointer
- Link nodes (`m_is_link` bitmap) point to either core pool or next trie level
- Link values encode: `(offset << len_bits) | (length - min_len)` for core pool access

**Rank-Select** ([rank_select.h](include/rank_select.h), [rank_select.c](src/rank_select.c))
- Succinct bit-vector with O(1) rank/select operations
- 256-bit blocks with two-level rank caching
- Optional select acceleration via sampled indices (every 4096 bits)
- Used for LOUDS topology (`m_louds`) and link marking (`m_is_link`)

**Integer Vector** ([nlt_intvector.h](include/nlt_intvector.h), [nlt_intvector.c](src/nlt_intvector.c))
- Variable-width integer compression (1-64 bits per element)
- Delta encoding support via `min_val` baseline
- Stores high bits of link values in `m_next_link`
- BMI2 instruction optimization available on x86-64

**Configuration** ([nlt_config.h](include/nlt_config.h))
- `nestLevel`: Maximum nesting depth (default 4)
- `minFragLen`/`maxFragLen`: Fragment size bounds (8-512 bytes)
- `minLinkStrLen`: Minimum length for core pool storage (default 3)
- `useMixedCoreLink`: Short strings in core, long strings nested
- Environment variable overrides: `NestLoudsTrie_nestLevel`, `NestLoudsTrie_minFragLen`, etc.

### Build Algorithm

The trie is constructed via BFS traversal in `build_self_trie_tpl()`:
1. Group keys by common prefix at each level
2. Create link nodes for fragments ≥ minLinkStrLen
3. Collect fragments for core pool or next nesting level
4. Build LOUDS topology, link bitmap, and label array
5. Recursively build nested tries if fragments remain

### Query Operations

**State Transition** (`nlt_trie_state_move`)
- Find parent's children via `select0(parent)` on LOUDS
- Count children with `seq_len1()`
- Linear scan children comparing `label_first_byte()` with target character

**ZPath Matching** (`nlt_trie_match_zpath`)
- For link nodes pointing to core pool: extract offset/length from link value
- Compare input string against core pool fragment
- Return matched length or -1 on mismatch

## Development Commands

### Building
No Makefile currently exists. The project has active compilation issues that need resolution:

### Testing
No working test suite currently exists. `src/test.c` is C++ reference code from ToplingZip, not a runnable C test.

## Key Invariants

- Keys must be sorted lexicographically before calling `nlt_trie_build()`
- Link values < `m_core_max_link_val` point to core pool, ≥ point to next trie
- LOUDS encoding: root is "10", each node's children are "1...10"
- Node ID 0 is root, `NLT_NIL_STATE` indicates invalid state
- `m_core_data` points into `m_label_data` at offset `m_total_states`

## Memory Management

- `nlt_trie_create()` allocates with `m_owns_memory = 1`
- `nlt_trie_destroy()` recursively frees nested tries
- Serialization preserves structure for mmap-based loading
- Core pool and labels stored contiguously for cache efficiency

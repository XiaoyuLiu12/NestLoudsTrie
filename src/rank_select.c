#ifndef RANK_SELECT_H
#define RANK_SELECT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "utils.h"

#ifdef __cplusplus
extern "C"
#endif

#define NLT_RS_LINE_BITS 256u
#define NLT_RS_LINE_WORDS 4u
#define NLT_RS_LINE_BYTES 32u
#define NLT_RS_LINE_SERIAL_SIZE 40u  /* rlev1(4) + rlev2(4) + bits[4](32) */

#define NLT_RS_SELECT_SAMPLE 4096u

typedef struct nlt_rs_line t_rs_line;
struct nlt_rs_line
{
    t_uint32 rlev1;
    t_uint8 rlev2[4];
    t_uint64 bits[4];
    t_uint8 padding[24];
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((aligned(64)))
#elif defined(_MSC_VER)
__declspec(align(64))
#endif
;

typedef struct nlt_rank_select t_rank_select;
struct nlt_rank_select
{
    t_rs_line *lines;
    t_uint32* sel0_cache;
    t_uint32* sel1_cache;
    t_size num_bits;
    t_size num_lines;
    t_size max_rank0;
    t_size max_rank1;
    t_bool has_sel0_cache;
    t_bool has_sel1_cache;
    t_bool is_mmap;
};

static inline unsigned int rs_popcount64(t_uint64 x)
{
#if defined(__GNUC__) || defined(__clang__)
    return (unsigned int)__builtin_popcountll(x);
#elif defined(_MSC_VER)
    return (unsigned int)__popcnt64(x);
#else
    x = x - ((x >> 1) & 0x5555555555555555ULL);
    x = (x & 0x3333333333333333ULL) + ((x >> 2) & 0x3333333333333333ULL);
    x = (x + (x >> 4)) & 0x0F0F0F0F0F0F0F0FULL;
    return (unsigned int)((x * 0x0101010101010101ULL) >> 56);
#endif
}

t_rank_select* rs_create(t_void)
{
    t_rank_select* rs = (t_rank_select*)calloc(1, sizeof(t_rank_select));
    return rs;
}

t_void rs_destroy(t_rank_select* rs)
{
    if (!rs) return;
    if (!rs->is_mmap) {
        free(rs->lines);
        free(rs->sel0_cache);
        free(rs->sel1_cache);
    }
    free(rs);
}

t_void rs_clear(t_rank_select* rs)
{
    if (!rs) return;
    if (!rs->is_mmap) {
        free(rs->lines);
        free(rs->sel0_cache);
        free(rs->sel1_cache);
    }
    rs->lines = NULL;
    rs->sel0_cache = NULL;
    rs->sel1_cache = NULL;
    rs->num_bits = 0;
    rs->num_lines = 0;
    rs->max_rank0 = 0;
    rs->max_rank1 = 0;
    rs->has_sel0_cache = 0;
    rs->has_sel1_cache = 0;
    rs->is_mmap = 0;
}

t_int32 re_build_from_bits(t_rank_select* rs,
    t_uint8* bits,
    t_size count)
{
    if (!rs || !bits || count == 0) return -1;
    rs_clear(rs);

    t_size num_lines = (count + NLT_RS_LINE_BITS - 1) / NLT_RS_LINE_BITS;
    rs->lines = (t_rs_line*)calloc(num_lines, sizeof(t_rs_line));
    if (!rs->lines) return -1;
    rs->num_lines = num_lines;
    rs->num_bits = count;

    t_size rank1_acc = 0;
    for (t_size li = 0; li < num_lines; li++) {
        t_rs_line* line = &rs->lines[li];
        line->rlev1 = (t_uint32)rank1_acc;
        t_uint8 rlev2_acc = 0;
        for (int wi = 0; wi < 4; wi++) {
            line->rlev2[wi] = rlev2_acc;
            t_uint64 w = 0;
            for (int bi = 0; bi < 64; bi++) {
                t_size idx = li * NLT_RS_LINE_BITS + wi * 64 + bi;
                if (idx >= count) break;
                if (bits[idx]) {
                    w |= (1ULL << bi);
                    rank1_acc++;
                    rlev2_acc++;
                }
            }
            line->bits[wi] = w;
        }
    }
    rs->max_rank1 = rank1_acc;
    rs->max_rank0 = count - rank1_acc;
    return 0;
}

t_int32 rs_push_back(t_rank_select* rs, t_bool bit)
{
    if (!rs) return -1;
    t_size pos = rs->num_bits;
    t_size line_idx = pos / NLT_RS_LINE_BITS;
    t_size bit_in_line = pos % NLT_RS_LINE_BITS;
    t_size word_idx = bit_in_line / 64;
    t_size bit_in_word = bit_in_line % 64;

    if (line_idx >= rs->num_lines) {
        t_size new_lines = (line_idx + 1 + 15) & ~(t_size)15;
        t_rs_line* newb = (t_rs_line*)realloc(rs->lines, new_lines * sizeof(t_rs_line));
        if (!newb) return -1;
        memset(newb + rs->num_lines, 0, (new_lines - rs->num_lines) * sizeof(t_rs_line));
        rs->lines = newb;
        rs->num_lines = new_lines;
    }

    if (bit) {
        rs->lines[line_idx].bits[word_idx] |= (1ULL << bit_in_word);
        rs->max_rank1++;
    } else {
        rs->max_rank0++;
    }
    rs->num_bits++;
    return 0;
}

/* walk lines and fill in rlev1 / rlev2 */
t_bool rs_is1(t_rank_select* rs, t_size idx)
{
    t_size line_idx = idx / NLT_RS_LINE_BITS;
    t_size bit_idx = idx % 64;
    t_size word_idx = (idx % NLT_RS_LINE_BITS) / 64;
    return (rs->lines[line_idx].bits[word_idx] >> bit_idx) & 1u;
}

t_bool rs_is0(t_rank_select* rs, t_size idx)
{
    return !rs_is1(rs, idx);
}

static t_size rs_recompute_rank_cache(t_rank_select* rs)
{
    if (!rs || !rs->lines) return 0;
    t_size nlines = (rs->num_bits + NLT_RS_LINE_BITS - 1) / NLT_RS_LINE_BITS;
    t_size rank1_acc = 0;
    for (t_size li = 0; li < nlines; li++) {
        t_rs_line* line = &rs->lines[li];
        line->rlev1 = (t_uint32)rank1_acc;
        t_uint8 local = 0;
        for (int wi = 0; wi < 4; wi++) {
            line->rlev2[wi] = local;
            t_uint64 w = line->bits[wi];
            t_size cnt = rs_popcount64(w);
            rank1_acc += cnt;
            local = (t_uint8)(local + cnt);
        }
    }
    rs->max_rank1 = rank1_acc;
    rs->max_rank0 = rs->num_bits - rank1_acc;

    /* Fix 3: 清零最后一行的 padding bit，使 seq_len1/seq_len0 不受
     * num_bits 之后未初始化位的影响 */
    if (nlines > 0 && (rs->num_bits % NLT_RS_LINE_BITS)) {
        t_size rem = rs->num_bits % NLT_RS_LINE_BITS;
        t_size sw = rem / 64;
        t_rs_line* last = &rs->lines[nlines - 1];
        if (rem % 64)
            last->bits[sw] &= (1ULL << (rem % 64)) - 1;
        for (t_size w = sw + 1; w < 4; w++)
            last->bits[w] = 0;
    }

    return nlines;
}

t_int32 rs_build_cache(t_rank_select* rs, t_bool speed_select0, t_bool speed_select1)
{
    if (!rs) return -1;
    t_size nlines = rs_recompute_rank_cache(rs);
    if (nlines == 0) return 0;

    /* Fix 1: 预留 sentinel line + 精确缩放到 nlines+1，消除僵尸行 */
    {
        t_rs_line* new_lines = (t_rs_line*)realloc(
            rs->lines, (nlines + 1) * sizeof(t_rs_line));
        if (!new_lines) return -1;
        rs->lines = new_lines;
        rs->num_lines = nlines + 1;
    }
    memset(&rs->lines[nlines], 0, sizeof(t_rs_line));
    rs->lines[nlines].rlev1 = (t_uint32)rs->max_rank1;

    free(rs->sel0_cache);
    free(rs->sel1_cache);
    rs->sel0_cache = NULL;
    rs->sel1_cache = NULL;
    rs->has_sel0_cache = 0;
    rs->has_sel1_cache = 0;

    /* Fix 2: select cache 存储 line 索引 + 尾部 sentinel */
    if (speed_select0 && rs->max_rank0 > 0) {
        t_size nsamp = (rs->max_rank0 + NLT_RS_SELECT_SAMPLE - 1) /
                       NLT_RS_SELECT_SAMPLE;
        rs->sel0_cache = (t_uint32*)malloc((nsamp + 1) * sizeof(t_uint32));
        if (!rs->sel0_cache) return -1;
        t_size cnt = 0, samp = 0;
        for (t_size i = 0; i < rs->num_bits && samp < nsamp; i++) {
            if (!rs_is1(rs, i)) {
                if (cnt % NLT_RS_SELECT_SAMPLE == 0)
                    rs->sel0_cache[samp++] = (t_uint32)(i / NLT_RS_LINE_BITS);
                cnt++;
            }
        }
        rs->sel0_cache[nsamp] = (t_uint32)nlines;
        rs->has_sel0_cache = 1;
    }

    if (speed_select1 && rs->max_rank1 > 0) {
        t_size nsamp = (rs->max_rank1 + NLT_RS_SELECT_SAMPLE - 1) /
                       NLT_RS_SELECT_SAMPLE;
        rs->sel1_cache = (t_uint32*)malloc((nsamp + 1) * sizeof(t_uint32));
        if (!rs->sel1_cache) return -1;
        t_size cnt = 0, samp = 0;
        for (t_size i = 0; i < rs->num_bits && samp < nsamp; i++) {
            if (rs_is1(rs, i)) {
                if (cnt % NLT_RS_SELECT_SAMPLE == 0)
                    rs->sel1_cache[samp++] = (t_uint32)(i / NLT_RS_LINE_BITS);
                cnt++;
            }
        }
        rs->sel1_cache[nsamp] = (t_uint32)nlines;
        rs->has_sel1_cache = 1;
    }

    return 0;
}

t_size rs_rank1(t_rank_select* rs, t_size bitpos)
{
    if (!rs || bitpos == 0) return 0;
    if (bitpos > rs->num_bits) bitpos = rs->num_bits;
    t_size pos = bitpos - 1;
    t_size li = pos / NLT_RS_LINE_BITS;
    t_size bi = pos % NLT_RS_LINE_BITS;
    t_size wi = bi / 64;
    t_size bw = bi % 64;

    t_rs_line* line = &rs->lines[li];
    t_size r = line->rlev1 + line->rlev2[wi];
    t_uint64 mask = (bw == 63) ? ~0ULL : ((1ULL << (bw + 1)) - 1);
    r += rs_popcount64(line->bits[wi] & mask);
    return r;
}

t_size rs_rank0(t_rank_select* rs, t_size bitpos)
{
    if (!rs) return 0;
    return bitpos - rs_rank1(rs, bitpos);
}

t_size rs_select1(t_rank_select* rs, t_size id)
{
    if (!rs || id >= rs->max_rank1) return (t_size)-1;
    t_size lo_line = 0;
    t_size hi_line = (rs->num_bits + NLT_RS_LINE_BITS - 1) / NLT_RS_LINE_BITS;

    if (rs->has_sel1_cache && rs->sel1_cache) {
        t_size samp = id / NLT_RS_SELECT_SAMPLE;
        lo_line = rs->sel1_cache[samp];
        hi_line = rs->sel1_cache[samp + 1] + 1;
    }

    while (lo_line < hi_line) {
        t_size mid = lo_line + (hi_line - lo_line) / 2;
        if (rs->lines[mid].rlev1 <= id)
            lo_line = mid + 1;
        else
            hi_line = mid;
    }
    if (lo_line == 0) return (t_size)-1;
    t_size li = lo_line - 1;

    t_rs_line* line = &rs->lines[li];
    t_size offset = id - line->rlev1;
    for (int wi = 0; wi < 4; wi++) {
        t_size wc = rs_popcount64(line->bits[wi]);
        if (offset < wc) {
            t_uint64 w = line->bits[wi];
            while (offset > 0) {
                w &= w - 1;
                offset--;
            }
#if defined(__GNUC__) || defined(__clang__)
            return li * NLT_RS_LINE_BITS + wi * 64 + (t_size)__builtin_ctzll(w);
#elif defined(_MSC_VER)
            { unsigned long zpos; _BitScanForward64(&zpos, w);
              return li * NLT_RS_LINE_BITS + wi * 64 + (t_size)zpos; }
#else
            { t_size zpos = 0; while ((w & 1ULL) == 0) { w >>= 1; zpos++; }
              return li * NLT_RS_LINE_BITS + wi * 64 + zpos; }
#endif
        }
        offset -= wc;
    }
    return (t_size)-1;
}

t_size rs_select0(t_rank_select* rs, t_size id)
{
    if (!rs || id >= rs->max_rank0) return (t_size)-1;

    t_size lo_line = 0;
    t_size hi_line = rs->num_lines;

    if (rs->has_sel0_cache && rs->sel0_cache) {
        t_size samp = id / NLT_RS_SELECT_SAMPLE;
        lo_line = rs->sel0_cache[samp];
        hi_line = rs->sel0_cache[samp + 1] + 1;
        if (hi_line > rs->num_lines) hi_line = rs->num_lines;
    }

    while (lo_line < hi_line) {
        t_size mid = lo_line + (hi_line - lo_line) / 2;
        t_size rank0_at_mid = mid * NLT_RS_LINE_BITS - rs->lines[mid].rlev1;
        if (rank0_at_mid <= id)
            lo_line = mid + 1;
        else
            hi_line = mid;
    }
    if (lo_line == 0) return (t_size)-1;
    t_size li = lo_line - 1;

    t_rs_line* line = &rs->lines[li];
    t_size rank0_before = li * NLT_RS_LINE_BITS - line->rlev1;
    t_size offset = id - rank0_before;

    for (int wi = 0; wi < 4; wi++) {
        t_uint64 w = line->bits[wi];
        t_size zero_count = 64 - rs_popcount64(w);
        if (offset < zero_count) {
            for (int b = 0; b < 64; b++) {
                if (!(w & (1ULL << b))) {
                    if (offset == 0)
                        return li * NLT_RS_LINE_BITS + wi * 64 + b;
                    offset--;
                }
            }
        }
        offset -= zero_count;
    }
    return (t_size)-1;
}

t_void rs_set1(t_rank_select *rs, t_size pos)
{
    if (!rs || pos >= rs->num_bits) return;
    t_size li = pos / NLT_RS_LINE_BITS;
    t_size bi = pos % NLT_RS_LINE_BITS;
    t_size wi = bi / 64;
    t_size bw = bi % 64;
    if (!(rs->lines[li].bits[wi] & (1ULL << bw))) {
        rs->lines[li].bits[wi] |= (1ULL << bw);
        rs->max_rank1++;
        rs->max_rank0--;
        rs_recompute_rank_cache(rs);
    }
}

t_size rs_seq_len1(t_rank_select* rs, t_size idx)
{
    if (!rs || idx >= rs->num_bits) return 0;

    t_size li = idx / NLT_RS_LINE_BITS;
    t_size bi = idx % NLT_RS_LINE_BITS;
    t_size wi = bi / 64;
    t_size bw = bi % 64;

    t_uint64 w = rs->lines[li].bits[wi] >> bw;
    t_size cnt = 0;

    for (;;) {
        t_uint64 zeroes = ~w;
        if (zeroes) {
#if defined(__GNUC__) || defined(__clang__)
            cnt += (t_size)__builtin_ctzll(zeroes);
#elif defined(_MSC_VER)
            { unsigned long zpos; _BitScanForward64(&zpos, zeroes); cnt += (t_size)zpos; }
#else
            { t_size zpos = 0; while ((zeroes & 1ULL) == 0) { zeroes >>= 1; zpos++; } cnt += zpos; }
#endif
            return cnt;
        }
        cnt += 64 - bw;
        bw = 0;
        wi++;
        if (wi >= 4) { li++; if (li >= rs->num_lines) return cnt; wi = 0; }
        w = rs->lines[li].bits[wi];
    }
}

t_size rs_seq_len0(t_rank_select* rs, t_size idx)
{
    if (!rs || idx >= rs->num_bits) return 0;

    t_size li = idx / NLT_RS_LINE_BITS;
    t_size bi = idx % NLT_RS_LINE_BITS;
    t_size wi = bi / 64;
    t_size bw = bi % 64;

    t_uint64 w = rs->lines[li].bits[wi] >> bw;
    t_size cnt = 0;

    for (;;) {
        if (w) {
#if defined(__GNUC__) || defined(__clang__)
            cnt += (t_size)__builtin_ctzll(w);
#elif defined(_MSC_VER)
            { unsigned long zpos; _BitScanForward64(&zpos, w); cnt += (t_size)zpos; }
#else
            { t_size zpos = 0; while ((w & 1ULL) == 0) { w >>= 1; zpos++; } cnt += zpos; }
#endif
            return cnt;
        }
        cnt += 64 - bw;
        bw = 0;
        wi++;
        if (wi >= 4) { li++; if (li >= rs->num_lines) return cnt; wi = 0; }
        w = rs->lines[li].bits[wi];
    }
}

t_void* rs_data(t_rank_select* rs)
{
    return rs ? rs->lines : NULL;
}

t_size rs_mem_size(t_rank_select* rs)
{
    if (!rs) return 0;
    t_size sz = 0;
    sz += 4 * sizeof(t_uint64);
    sz += 2 * sizeof(t_uint32);
    sz += rs->num_lines * NLT_RS_LINE_SERIAL_SIZE;
    if (rs->has_sel0_cache && rs->sel0_cache) {
        t_size ns = (rs->max_rank0 + NLT_RS_SELECT_SAMPLE - 1) / NLT_RS_SELECT_SAMPLE;
        sz += ns * sizeof(t_uint32);
    }
    if (rs->has_sel1_cache && rs->sel1_cache) {
        t_size ns = (rs->max_rank1 + NLT_RS_SELECT_SAMPLE - 1) / NLT_RS_SELECT_SAMPLE;
        sz += ns * sizeof(t_uint32);
    }
    return sz;
}

t_ssize rs_serialize(t_rank_select* rs, t_file_handle fp)
{
    if (!rs || !fp) return -1;
    t_ssize total = 0;

    t_uint64 hdr[4];
    hdr[0] = rs->num_bits;
    hdr[1] = rs->num_lines;
    hdr[2] = rs->max_rank0;
    hdr[3] = rs->max_rank1;
    if (fwrite(hdr, sizeof(t_uint64), 4, fp) != 4) return -1;
    total += 4 * sizeof(t_uint64);

    t_uint32 flags[2];
    flags[0] = rs->has_sel0_cache ? 1 : 0;
    flags[1] = rs->has_sel1_cache ? 1 : 0;
    if (fwrite(flags, sizeof(t_uint32), 2, fp) != 2) return -1;
    total += 2 * sizeof(t_uint32);

    /* write lines (40 bytes each: rlev1+rlev2+bits) */
    for (t_size i = 0; i < rs->num_lines; i++) {
        if (fwrite(&rs->lines[i].rlev1, 1, NLT_RS_LINE_SERIAL_SIZE, fp) != NLT_RS_LINE_SERIAL_SIZE)
            return -1;
        total += NLT_RS_LINE_SERIAL_SIZE;
    }

    /* sel0_cache */
    if (rs->has_sel0_cache && rs->sel0_cache) {
        t_size ns = (rs->max_rank0 + NLT_RS_SELECT_SAMPLE - 1) / NLT_RS_SELECT_SAMPLE;
        if (fwrite(rs->sel0_cache, sizeof(t_uint32), ns, fp) != ns) return -1;
        total += (t_ssize)(ns * sizeof(t_uint32));
    }

    /* sel1_cache */
    if (rs->has_sel1_cache && rs->sel1_cache) {
        t_size ns = (rs->max_rank1 + NLT_RS_SELECT_SAMPLE - 1) / NLT_RS_SELECT_SAMPLE;
        if (fwrite(rs->sel1_cache, sizeof(t_uint32), ns, fp) != ns) return -1;
        total += (t_ssize)(ns * sizeof(t_uint32));
    }

    return total;
}

t_ssize rs_deserialize(t_rank_select* rs, t_file_handle fp)
{
    if (!rs || !fp) return -1;
    rs_clear(rs);
    t_ssize total = 0;

    t_uint64 hdr[4];
    if (fread(hdr, sizeof(t_uint64), 4, fp) != 4) return -1;
    total += 4 * sizeof(t_uint64);
    rs->num_bits = hdr[0];
    rs->num_lines = hdr[1];
    rs->max_rank0 = hdr[2];
    rs->max_rank1 = hdr[3];

    t_uint32 flags[2];
    if (fread(flags, sizeof(t_uint32), 2, fp) != 2) return -1;
    total += 2 * sizeof(t_uint32);
    rs->has_sel0_cache = (flags[0] != 0) ? 1 : 0;
    rs->has_sel1_cache = (flags[1] != 0) ? 1 : 0;

    if (rs->num_lines > 0) {
        rs->lines = (t_rs_line*)calloc(rs->num_lines, sizeof(t_rs_line));
        if (!rs->lines) return -1;
        for (t_size i = 0; i < rs->num_lines; i++) {
            if (fread(&rs->lines[i].rlev1, 1, NLT_RS_LINE_SERIAL_SIZE, fp) != NLT_RS_LINE_SERIAL_SIZE) {
                free(rs->lines); rs->lines = NULL;
                return -1;
            }
            total += NLT_RS_LINE_SERIAL_SIZE;
        }
    }

    if (rs->has_sel0_cache) {
        t_size ns = rs->max_rank0 > 0
            ? ((rs->max_rank0 + NLT_RS_SELECT_SAMPLE - 1) / NLT_RS_SELECT_SAMPLE) : 0;
        if (ns > 0) {
            rs->sel0_cache = (t_uint32*)malloc((ns + 1) * sizeof(t_uint32));
            if (!rs->sel0_cache) return -1;
            if (fread(rs->sel0_cache, sizeof(t_uint32), ns, fp) != ns) {
                free(rs->sel0_cache); rs->sel0_cache = NULL;
                return -1;
            }
            rs->sel0_cache[ns] = (t_uint32)(rs->num_lines - 1);
            total += (t_ssize)(ns * sizeof(t_uint32));
        }
    }

    if (rs->has_sel1_cache) {
        t_size ns = rs->max_rank1 > 0
            ? ((rs->max_rank1 + NLT_RS_SELECT_SAMPLE - 1) / NLT_RS_SELECT_SAMPLE) : 0;
        if (ns > 0) {
            rs->sel1_cache = (t_uint32*)malloc((ns + 1) * sizeof(t_uint32));
            if (!rs->sel1_cache) return -1;
            if (fread(rs->sel1_cache, sizeof(t_uint32), ns, fp) != ns) {
                free(rs->sel1_cache); rs->sel1_cache = NULL;
                return -1;
            }
            rs->sel1_cache[ns] = (t_uint32)(rs->num_lines - 1);
            total += (t_ssize)(ns * sizeof(t_uint32));
        }
    }

    return total;
}

t_int32 rs_risk_mmap_from(t_rank_select* rs, void* base, t_size length)
{
    if (!rs || !base) return -1;
    rs_clear(rs);
    t_uint8* p = (t_uint8*)base;
    if (length < 4 * sizeof(t_uint64) + 2 * sizeof(t_uint32)) return -1;

    t_uint64* hdr = (t_uint64*)p;
    rs->num_bits = hdr[0];
    rs->num_lines = hdr[1];
    rs->max_rank0 = hdr[2];
    rs->max_rank1 = hdr[3];
    p += 4 * sizeof(t_uint64);

    t_uint32* fl = (t_uint32*)p;
    rs->has_sel0_cache = (fl[0] != 0) ? 1 : 0;
    rs->has_sel1_cache = (fl[1] != 0) ? 1 : 0;
    p += 2 * sizeof(t_uint32);

    rs->lines = (t_rs_line*)p;
    p += rs->num_lines * NLT_RS_LINE_SERIAL_SIZE;

    if (rs->has_sel0_cache && rs->max_rank0 > 0) {
        rs->sel0_cache = (t_uint32*)p;
        p += ((rs->max_rank0 + NLT_RS_SELECT_SAMPLE - 1) / NLT_RS_SELECT_SAMPLE) * sizeof(t_uint32);
    }
    if (rs->has_sel1_cache && rs->max_rank1 > 0) {
        rs->sel1_cache = (t_uint32*)p;
    }

    rs->is_mmap = 1;
    return 0;
}

t_void rs_print_stats(t_rank_select* rs, FILE* fp)
{
    if (!rs || !fp) return;
    fprintf(fp, "RankSelect: bits=%zu lines=%zu rank1=%zu rank0=%zu sel0=%d sel1=%d\n",
            (size_t)rs->num_bits, (size_t)rs->num_lines,
            (size_t)rs->max_rank1, (size_t)rs->max_rank0,
            (int)rs->has_sel0_cache, (int)rs->has_sel1_cache);
}

t_bool rs_verify(t_rank_select* rs)
{
    if (!rs) return 0;
    if (rs->num_lines == 0) return rs->num_bits == 0 ? 1 : 0;
    t_size expected_lines = (rs->num_bits + NLT_RS_LINE_BITS - 1) / NLT_RS_LINE_BITS;
    if (rs->num_lines < expected_lines) return 0;
    t_size cnt1 = 0;
    for (t_size i = 0; i < rs->num_bits; i++) {
        if (rs_is1(rs, i)) cnt1++;
    }
    if (cnt1 != rs->max_rank1) return 0;
    if (rs->num_bits - cnt1 != rs->max_rank0) return 0;
    return 1;
}

#endif /* RANK_SELECT_H */

# -*- coding: utf-8 -*-
from PIL import Image, ImageDraw, ImageFont
import os

# Canvas
W, H = 1100, 700
img = Image.new("RGB", (W, H), "#FFFFFF")
draw = ImageDraw.Draw(img)

# ── Try to load a CJK font ──
font_file = None
for candidate in [
    "C:/Windows/Fonts/msyh.ttc",      # 微软雅黑
    "C:/Windows/Fonts/simhei.ttf",    # 黑体
    "C:/Windows/Fonts/simsun.ttc",    # 宋体
    "C:/Windows/Fonts/simfang.ttf",   # 仿宋
    "C:/Windows/Fonts/arial.ttf",
]:
    if os.path.exists(candidate):
        font_file = candidate
        break

def get_font(size, bold=False):
    if font_file:
        try:
            return ImageFont.truetype(font_file, size)
        except Exception:
            pass
    return ImageFont.load_default()

font_title   = get_font(16)
font_layer   = get_font(13)
font_comp_t  = get_font(12)
font_comp    = get_font(10)
font_comp_s  = get_font(9)
font_arrow   = get_font(9)

# ── Colors ──
C_BG      = "#FFFFFF"
C_LAYER   = "#F0F2F5"
C_BORDER  = "#444444"
C_TEXT    = "#333333"
C_TEXT_S  = "#666666"
C_FILL    = "#FFFFFF"
C_ACCENT  = "#3366CC"
C_ACCENT2 = "#2E7D32"
C_ACCENT3 = "#C62828"

def round_rect(draw, xy, r, fill, outline, width=1):
    x1, y1, x2, y2 = xy
    draw.rounded_rectangle(xy, radius=r, fill=fill, outline=outline, width=width)

def draw_layer_bg(x1, y1, x2, y2, label, label_color=None):
    """Draw a layer background strip with label."""
    round_rect(draw, (x1, y1, x2, y2), 6, C_LAYER, C_BORDER)
    lc = label_color or C_ACCENT
    draw.rectangle((x1+10, y1+1, x1+12, y2-1), fill=lc)

def draw_comp(x, y, w, h, title, lines, accent=None):
    """Draw a component box: title bar + body with text lines."""
    r = 4
    ac = accent or C_ACCENT
    # Box
    round_rect(draw, (x, y, x+w, y+h), r, C_FILL, C_BORDER)
    # Title bar
    draw.rectangle((x+1, y+1, x+w-1, y+24), fill=ac)
    draw.text((x+8, y+4), title, fill="#FFFFFF", font=font_comp_t)
    # Body lines
    ty = y + 28
    for line in lines:
        draw.text((x+8, ty), line, fill=C_TEXT, font=font_comp_s)
        ty += 14
    return x+w, y+h

def arrow_down(x, y1, y2, color=C_BORDER, label=None):
    """Vertical downward arrow."""
    draw.line((x, y1, x, y2), fill=color, width=2)
    # arrowhead
    pts = [(x-5, y2-8), (x+5, y2-8), (x, y2)]
    draw.polygon(pts, fill=color)
    if label:
        tw = draw.textlength(label, font=font_arrow)
        draw.text((x+8, (y1+y2)//2 - 6), label, fill=C_TEXT_S, font=font_arrow)

# ═══════════════════════════════════════════════
# TITLE
# ═══════════════════════════════════════════════
title_text = "NestLoudsTrie 系统总体架构图"
tw = draw.textlength(title_text, font=font_title)
draw.text(((W - tw)//2, 12), title_text, fill=C_TEXT, font=font_title)

# ═══════════════════════════════════════════════
# LAYER 4 ─── 基础数据结构层 (bottom)
# ═══════════════════════════════════════════════
L4_TOP = 560
L4_H   = 100
L_MARGIN = 40
L_WIDTH = W - 2 * L_MARGIN

draw_layer_bg(L_MARGIN, L4_TOP, L_MARGIN+L_WIDTH, L4_TOP+L4_H, "")
draw.text((L_MARGIN+20, L4_TOP+6), "基础数据结构层", fill=C_ACCENT, font=font_layer)

draw_comp(L_MARGIN+20, L4_TOP+28, 480, 60,
    "Rank-Select 位向量 (t_rank_select)",
    [
        "· 256-bit block with 2-level rank cache (rlev1 + rlev2[4])",
        "· O(1) rank1 / O(log n) select  ·  Select accel sample = 4096 bits",
        "· Core ops: push_back, seq_len1/0, serialize, mmap load",
    ])

draw_comp(L_MARGIN+520, L4_TOP+28, 480, 60,
    "变长整数向量 (t_nlt_uint_vector)",
    [
        "· 1~64 bits per element, delta encoding with min_val baseline",
        "· BMI2 _bextr_u64 single-instruction bit extraction on x86-64",
        "· 7-byte safety padding for safe unaligned 8-byte load at last elem",
    ])

# ═══════════════════════════════════════════════
# Arrow L4 → L3
# ═══════════════════════════════════════════════
arrow_down(W//2, L4_TOP, L4_TOP-44, C_BORDER, "提供 rank/select / 整数存取")

# ═══════════════════════════════════════════════
# LAYER 3 ─── Trie 核心数据层
# ═══════════════════════════════════════════════
L3_TOP = 380
L3_H   = 135
draw_layer_bg(L_MARGIN, L3_TOP, L_MARGIN+L_WIDTH, L3_TOP+L3_H, "")
draw.text((L_MARGIN+20, L3_TOP+6), "Trie 核心数据层", fill=C_ACCENT, font=font_layer)

draw_comp(L_MARGIN+20, L3_TOP+30, 240, 55,
    "LOUDS 拓扑 (m_louds)",
    [
        "· BFS-ordered degree encoding: root='10'",
        "· node N children: '1'×k + '0'",
        "· size = 2 × total_states + 1",
    ])

draw_comp(L_MARGIN+280, L3_TOP+30, 280, 55,
    "标签 & 核心池 (m_label_data / m_core_data)",
    [
        "· Single malloc: labels[N] + core_pool[M]",
        "· m_core_data = m_label_data + total_states",
        "· Low 8 bits of link_val overlay label byte",
    ])

draw_comp(L_MARGIN+580, L3_TOP+30, 240, 55,
    "FastLabel 位图加速",
    [
        "· Nodes with ≥36 children: 256-bit bitmap",
        "· 4 popcount headers → O(1) child lookup",
        "· 36 bytes per large-degree node",
    ])

draw_comp(L_MARGIN+840, L3_TOP+30, 160, 55,
    "嵌套子 Trie",
    [
        "· m_next_trie ptr",
        "· link ≥ core_max",
        "· recursive nesting",
    ], accent=C_ACCENT2)

# ═══════════════════════════════════════════════
# Arrow L3 → L2
# ═══════════════════════════════════════════════
arrow_down(W//2, L3_TOP, L3_TOP-44, C_BORDER, "数据读写接口")

# ═══════════════════════════════════════════════
# LAYER 2 ─── 构建与查询引擎层
# ═══════════════════════════════════════════════
L2_TOP = 200
L2_H   = 135
draw_layer_bg(L_MARGIN, L2_TOP, L_MARGIN+L_WIDTH, L2_TOP+L2_H, "")
draw.text((L_MARGIN+20, L2_TOP+6), "构建与查询引擎层", fill=C_ACCENT, font=font_layer)

draw_comp(L_MARGIN+20, L2_TOP+30, 490, 90,
    "构建引擎 (build)",
    [
        "· build_self_trie_tpl: BFS two-queue topology construction",
        "· Dynamic fragment sizing by nesting level (geometric progression)",
        "· 3 link strategies: build_core / build_nested / build_mixed",
        "· Core pool 3-level compression: sort → hash dedup → bidirectional overlap",
        "· Delimiter-aware fragment cutting for human-readable keys",
    ])

draw_comp(L_MARGIN+530, L2_TOP+30, 490, 90,
    "查询引擎 (query)",
    [
        "· state_move: select0 + seq_len1 → binary search children",
        "· match_zpath: core pool fragment compare or nested trie traversal",
        "· exact_match / lower_bound: stateful traversal with rank accumulation",
        "· dict_rank bijection: O(log n) node-to-index and index-to-node",
        "· Iterator: in-order terminal traversal via LOUDS bit navigation",
    ])

# ═══════════════════════════════════════════════
# Arrow L2 → L1
# ═══════════════════════════════════════════════
arrow_down(W//2, L2_TOP, L2_TOP-44, C_BORDER, "C ABI 接口")

# ═══════════════════════════════════════════════
# LAYER 1 ─── 应用接口层 (top)
# ═══════════════════════════════════════════════
L1_TOP = 50
L1_H   = 105
draw_layer_bg(L_MARGIN, L1_TOP, L_MARGIN+L_WIDTH, L1_TOP+L1_H, "")
draw.text((L_MARGIN+20, L1_TOP+6), "应用接口层 (C ABI)", fill=C_ACCENT, font=font_layer)

draw_comp(L_MARGIN+20, L1_TOP+30, 470, 60,
    "FullKV Store (nlt_fullkv_store_t)",
    [
        "· Sorted KV build: trie index + contiguous value pool",
        "· Operations: get, lower_bound, iterator (seek / next / prev)",
        "· Serialization: magic 'NLTFKV1\\0', versioned binary format",
    ])

draw_comp(L_MARGIN+510, L1_TOP+30, 490, 60,
    "LevelDB Block Index (nlt_leveldb_index_t)",
    [
        "· SSTable block index: key → {offset, size} block handle",
        "· Operations: get, lower_bound, iterator with block handle retrieval",
        "· Serialization: magic 'NLT LDB 1\\0', compatible with LevelDB",
    ])

# ═══════════════════════════════════════════════
# Right-side flow label
# ═══════════════════════════════════════════════
rx = W - 16
draw.line((rx, L1_TOP+10, rx, L4_TOP+L4_H-10), fill="#888888", width=3)
# large arrowhead at bottom
pts = [(rx-6, L4_TOP+L4_H-16), (rx+6, L4_TOP+L4_H-16), (rx, L4_TOP+L4_H-10)]
draw.polygon(pts, fill="#888888")

# Vertical label
flow_label = "调 用 流 程"
for i, ch in enumerate(flow_label):
    ch_tw = draw.textlength(ch, font=font_arrow)
    draw.text((rx + 10, L1_TOP + L1_H + 60 + i*16), ch, fill="#888888", font=font_arrow)

# ═══════════════════════════════════════════════
# Bottom: Configuration note
# ═══════════════════════════════════════════════
note_y = L4_TOP + L4_H + 15
draw.text((L_MARGIN+20, note_y),
    "配置系统: t_nlt_config (nestLevel=4, minFragLen=8, maxFragLen=512, minLinkStrLen=3, corestrCompressLevel=1)",
    fill=C_TEXT_S, font=font_comp_s)
draw.text((L_MARGIN+20, note_y+16),
    "环境变量覆盖: NestLoudsTrie_* (nestLevel / minFragLen / maxFragLen / fastLabel ...)",
    fill=C_TEXT_S, font=font_comp_s)

# ── Save ──
out_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "总体框架图.png")
img.save(out_path, "PNG", dpi=(150, 150))
print(f"Saved: {out_path}")

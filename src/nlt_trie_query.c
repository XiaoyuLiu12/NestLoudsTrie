#include "nlt_trie.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static t_bool query_is_term_state(t_nlt_trie *trie, t_size state)
{
    return trie && trie->m_is_term && state < rs_size(trie->m_is_term) &&
           rs_is1(trie->m_is_term, state);
}

static t_size query_rank_delta(t_size rank, t_size base)
{
    return rank >= base ? rank - base : 0;
}

static t_int32 query_layer_id_rank_push(t_nlt_trie *trie, t_size id, t_size rank)
{
    if (trie->m_layer_id_rank_size == trie->m_layer_id_rank_cap) {
        t_size new_cap = trie->m_layer_id_rank_cap ? trie->m_layer_id_rank_cap * 2 : 8;
        t_nlt_layer_id_rank *nb = (t_nlt_layer_id_rank *)realloc(
            trie->m_layer_id_rank, new_cap * sizeof(t_nlt_layer_id_rank));
        if (!nb) return NLT_ERR_OOM;
        trie->m_layer_id_rank = nb;
        trie->m_layer_id_rank_cap = new_cap;
    }
    trie->m_layer_id_rank[trie->m_layer_id_rank_size].id = id;
    trie->m_layer_id_rank[trie->m_layer_id_rank_size].rank = rank;
    trie->m_layer_id_rank_size++;
    return NLT_OK;
}

t_int32 nlt_trie_init_for_term(t_nlt_trie *trie)
{
    if (!trie || !trie->m_is_term || rs_size(trie->m_is_term) != trie->m_total_states)
        return NLT_ERR_INVALID;

    free(trie->m_layer_id_rank);
    free(trie->m_layer_ref);
    trie->m_layer_id_rank = NULL;
    trie->m_layer_id_rank_size = 0;
    trie->m_layer_id_rank_cap = 0;
    trie->m_layer_ref = NULL;
    trie->m_max_layer_id = 0;
    trie->m_max_layer_size = 0;

    t_size pos = 2, id = 0, rank = 0;
    while (1) {
        t_int32 r = query_layer_id_rank_push(trie, id, rank);
        if (r != NLT_OK) return r;
        id = pos - id - 1;
        if (id >= rs_max_rank1(trie->m_louds))
            break;
        pos = rs_select0(trie->m_louds, id) + 1;
        rank = rs_rank1(trie->m_is_term, id);
    }

    t_size layer_max = trie->m_layer_id_rank_size;
    trie->m_layer_ref = (t_nlt_layer_ref *)calloc(layer_max ? layer_max : 1,
                                                  sizeof(t_nlt_layer_ref));
    if (!trie->m_layer_ref) return NLT_ERR_OOM;
    for (t_size i = 0; i < layer_max; ++i) {
        t_size end_id = (i == layer_max - 1)
                      ? rs_size(trie->m_is_term)
                      : trie->m_layer_id_rank[i + 1].id;
        trie->m_layer_ref[i].beg = trie->m_layer_id_rank[i].id;
        trie->m_layer_ref[i].end = end_id;
        trie->m_layer_ref[i].mid = 0;
        t_size size = end_id - trie->m_layer_id_rank[i].id;
        if (size > trie->m_max_layer_size) {
            trie->m_max_layer_id = i;
            trie->m_max_layer_size = size;
        }
    }
    return NLT_OK;
}

static t_int32 query_ensure_layer_info(t_nlt_trie *trie)
{
    if (!trie || !trie->m_is_term || rs_size(trie->m_is_term) != trie->m_total_states)
        return NLT_ERR_INVALID;
    if (!trie->m_layer_id_rank_size || !trie->m_layer_ref)
        return nlt_trie_init_for_term(trie);
    return NLT_OK;
}

static t_size query_layer_of_state(t_nlt_trie *trie, t_size state)
{
    if (!trie || !trie->m_layer_id_rank_size)
        return NLT_NIL_STATE;
    t_size lo = 0, hi = trie->m_layer_id_rank_size;
    while (lo < hi) {
        t_size mid = lo + (hi - lo) / 2;
        if (trie->m_layer_id_rank[mid].id <= state)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo ? lo - 1 : NLT_NIL_STATE;
}

t_size nlt_trie_state_begin(t_nlt_trie *trie)
{
    if (!trie || !trie->m_is_term || rs_size(trie->m_is_term) == 0)
        return NLT_NIL_STATE;
    if (query_is_term_state(trie, 0))
        return 0;
    return nlt_trie_state_next(trie, 0);
}

t_size nlt_trie_state_end(t_nlt_trie *trie)
{
    if (!trie || trie->m_total_states == 0)
        return NLT_NIL_STATE;
    t_size state = 0;
    while (1) {
        t_size bitpos = rs_select0(trie->m_louds, state);
        t_size lcount = rs_seq_len1(trie->m_louds, bitpos + 1);
        if (!lcount)
            break;
        t_size child0 = bitpos - state;
        state = child0 + lcount - 1;
    }
    if (query_is_term_state(trie, state))
        return state;
    return nlt_trie_state_prev(trie, state);
}

t_size nlt_trie_state_next(t_nlt_trie *trie, t_size state)
{
    if (!trie || state >= trie->m_total_states)
        return NLT_NIL_STATE;
    while (1) {
        t_size bitpos = rs_select0(trie->m_louds, state);
        if (bitpos + 1 < rs_size(trie->m_louds) && rs_is1(trie->m_louds, bitpos + 1)) {
            t_size child0 = bitpos - state;
            state = child0;
            if (query_is_term_state(trie, state))
                return state;
            continue;
        }

        bitpos = rs_select1(trie->m_louds, state);
        if (bitpos + 1 < rs_size(trie->m_louds) && rs_is1(trie->m_louds, bitpos + 1)) {
            ++state;
            if (state >= trie->m_total_states) return NLT_NIL_STATE;
            if (query_is_term_state(trie, state))
                return state;
            continue;
        }

        while (1) {
            t_size parent = bitpos - state;
            state = parent - 1;
            if (state == 0)
                return NLT_NIL_STATE;
            bitpos = rs_select1(trie->m_louds, state);
            if (bitpos + 1 < rs_size(trie->m_louds) && rs_is1(trie->m_louds, bitpos + 1)) {
                ++state;
                if (state >= trie->m_total_states) return NLT_NIL_STATE;
                if (query_is_term_state(trie, state))
                    return state;
                break;
            }
        }
    }
}

t_size nlt_trie_state_prev(t_nlt_trie *trie, t_size state)
{
    if (!trie || state >= trie->m_total_states)
        return NLT_NIL_STATE;
    while (1) {
        if (state == 0)
            return NLT_NIL_STATE;
        t_size bitpos = rs_select1(trie->m_louds, state);
        if (bitpos > 0 && rs_is1(trie->m_louds, bitpos - 1)) {
            --state;
            bitpos = rs_select0(trie->m_louds, state);
            t_size lcount = rs_seq_len1(trie->m_louds, bitpos + 1);
            while (lcount > 0) {
                t_size child0 = bitpos - state;
                state = child0 + lcount - 1;
                bitpos = rs_select0(trie->m_louds, state);
                lcount = rs_seq_len1(trie->m_louds, bitpos + 1);
            }
        } else {
            t_size parent = bitpos - state;
            state = parent - 1;
        }
        if (query_is_term_state(trie, state))
            return state;
    }
}

t_size nlt_trie_state_to_dict_rank(t_nlt_trie *trie, t_size state)
{
    if (!trie || state >= trie->m_total_states || !query_is_term_state(trie, state))
        return NLT_NIL_STATE;
    if (query_ensure_layer_info(trie) != NLT_OK)
        return NLT_NIL_STATE;

    t_size layer_max = trie->m_layer_id_rank_size;
    t_size layer = query_layer_of_state(trie, state);
    if (layer == NLT_NIL_STATE || layer >= layer_max)
        return NLT_NIL_STATE;

    t_size parent_rank = 0;
    t_size parent = state;
    t_size parent_layer = layer;
    while (parent != NLT_ROOT_STATE) {
        if (parent_layer == 0) return NLT_NIL_STATE;
        parent = rs_select1(trie->m_louds, parent) - parent - 1;
        --parent_layer;
        t_size rank = rs_rank1(trie->m_is_term, parent + 1);
        parent_rank += query_rank_delta(rank, trie->m_layer_id_rank[parent_layer].rank);
    }

    t_size child_rank = query_rank_delta(rs_rank1(trie->m_is_term, state),
                                         trie->m_layer_id_rank[layer].rank);
    t_size child = state;
    t_size child_layer = layer + 1;
    while (child_layer < layer_max) {
        child = rs_select0(trie->m_louds, child) - child;
        if (child > rs_size(trie->m_is_term))
            return NLT_NIL_STATE;
        if (child == trie->m_layer_id_rank[child_layer].id)
            break;
        child_rank += query_rank_delta(rs_rank1(trie->m_is_term, child),
                                       trie->m_layer_id_rank[child_layer].rank);
        ++child_layer;
    }
    return parent_rank + child_rank;
}

t_size nlt_trie_dict_rank_to_state(t_nlt_trie *trie, t_size index)
{
    if (!trie || !trie->m_is_term || index >= rs_max_rank1(trie->m_is_term))
        return NLT_NIL_STATE;
    if (query_ensure_layer_info(trie) != NLT_OK)
        return NLT_NIL_STATE;

    t_size layer_max = trie->m_layer_id_rank_size;
    if (!layer_max || !trie->m_layer_ref)
        return NLT_NIL_STATE;

    t_nlt_layer_ref *layer = (t_nlt_layer_ref *)malloc(sizeof(t_nlt_layer_ref) * layer_max);
    if (!layer) return NLT_NIL_STATE;
    memcpy(layer, trie->m_layer_ref, sizeof(t_nlt_layer_ref) * layer_max);

    t_size layer_id = trie->m_max_layer_id;
    t_size layer_size = trie->m_max_layer_size;
    t_size guard = trie->m_total_states * (layer_max + 1) + 1;

    while (guard-- && layer_id < layer_max && layer_size > 0) {
        if (layer[layer_id].beg >= layer[layer_id].end)
            break;
        t_size state = layer[layer_id].mid =
            (layer[layer_id].beg + layer[layer_id].end) / 2;

        t_size parent_rank = 0;
        t_size parent = state;
        t_size parent_layer = layer_id;
        while (parent != NLT_ROOT_STATE) {
            if (parent_layer == 0) goto fail;
            parent = rs_select1(trie->m_louds, parent) - parent - 1;
            --parent_layer;
            layer[parent_layer].mid = parent;
            t_size rank = rs_rank1(trie->m_is_term, parent + 1);
            parent_rank += query_rank_delta(rank, trie->m_layer_id_rank[parent_layer].rank);
        }

        t_size child_rank = query_rank_delta(rs_rank1(trie->m_is_term, state),
                                             trie->m_layer_id_rank[layer_id].rank);
        t_size child = state;
        t_size child_layer = layer_id + 1;
        while (child_layer < layer_max) {
            child = rs_select0(trie->m_louds, child) - child;
            layer[child_layer].mid = child;
            if (child > rs_size(trie->m_is_term))
                goto fail;
            if (child == trie->m_layer_id_rank[child_layer].id) {
                while (++child_layer < layer_max)
                    layer[child_layer].mid = trie->m_layer_id_rank[child_layer].id;
                break;
            }
            child_rank += query_rank_delta(rs_rank1(trie->m_is_term, child),
                                           trie->m_layer_id_rank[child_layer].rank);
            ++child_layer;
        }

        t_size rank = parent_rank + child_rank;
        if (rank == index && query_is_term_state(trie, state)) {
            free(layer);
            return state;
        }
        if (layer_size == 1) {
            if (rank == index) {
                for (t_size i = layer_id + 1; i < layer_max; ++i) {
                    if (layer[i].beg != layer[i].end) {
                        state = layer[i].beg;
                        if (query_is_term_state(trie, state)) {
                            free(layer);
                            return state;
                        }
                    }
                }
            } else {
                for (t_size i = 0; i < layer_max; ++i) {
                    if (layer[i].beg != layer[i].end) {
                        state = layer[i].beg;
                        if (query_is_term_state(trie, state) &&
                            nlt_trie_state_to_dict_rank(trie, state) == index) {
                            free(layer);
                            return state;
                        }
                    }
                }
            }
            break;
        }

        t_size next_layer_id = 0;
        layer_size = 0;
        if (index < rank) {
            for (t_size i = 0; i < layer_max; ++i) {
                layer[i].end = layer[i].mid + (i < layer_id ? 1 : 0);
                t_size size = layer[i].end - layer[i].beg;
                if (size > layer_size) {
                    next_layer_id = i;
                    layer_size = size;
                }
            }
        } else {
            for (t_size i = 0; i < layer_max; ++i) {
                t_size dec = i > layer_id ? 1 : 0;
                layer[i].beg = layer[i].mid >= dec ? layer[i].mid - dec : 0;
                t_size size = layer[i].end - layer[i].beg;
                if (size > layer_size) {
                    next_layer_id = i;
                    layer_size = size;
                }
            }
        }
        layer_id = next_layer_id;
    }

fail:
    free(layer);
    return NLT_NIL_STATE;
}

static t_size query_lower_bound_trans_rank(t_nlt_trie *trie,
                                           t_size state,
                                           t_size layer,
                                           t_size rank,
                                           t_bool dec)
{
    if (!trie || !trie->m_is_term || !trie->m_layer_id_rank)
        return NLT_NIL_STATE;

    t_size layer_max = trie->m_layer_id_rank_size;
    for (++layer; layer < layer_max; ++layer) {
        if (state >= trie->m_total_states)
            return rank >= dec ? rank - dec : NLT_NIL_STATE;
        state = rs_select0(trie->m_louds, state) - state;
        if (state == trie->m_layer_id_rank[layer].id)
            break;
        if (state > rs_size(trie->m_is_term))
            return NLT_NIL_STATE;
        rank += query_rank_delta(rs_rank1(trie->m_is_term, state),
                                 trie->m_layer_id_rank[layer].rank);
    }

    return rank >= dec ? rank - dec : NLT_NIL_STATE;
}

t_int32 nlt_trie_exact_match(t_nlt_trie *trie,
                             const t_uint8 *word, t_size len,
                             t_size *out_state,
                             t_size *out_index,
                             t_size *out_dict_rank)
{
    if (out_state) *out_state = NLT_NIL_STATE;
    if (out_index) *out_index = NLT_NIL_STATE;
    if (out_dict_rank) *out_dict_rank = NLT_NIL_STATE;
    if (!trie || (!word && len)) return NLT_ERR_INVALID;
    if (!trie->m_is_term || rs_size(trie->m_is_term) != trie->m_total_states)
        return NLT_ERR_INVALID;
    if (query_ensure_layer_info(trie) != NLT_OK)
        return NLT_ERR_INVALID;

    t_nlt_match_context ctx;
    nlt_match_context_init(&ctx);
    t_size curr = NLT_ROOT_STATE;
    t_size pos = 0;

    while (1) {
        if (curr != NLT_ROOT_STATE && nlt_trie_is_pzip(trie, curr)) {
            t_uint8 *zs = NULL;
            t_size zn = 0;
            if (nlt_trie_get_zpath_data(trie, curr, &ctx, &zs, &zn) != 0) {
                nlt_match_context_destroy(&ctx);
                return NLT_ERR;
            }
            if (zn > len - pos || (zn && memcmp(word + pos, zs, zn) != 0)) {
                nlt_match_context_destroy(&ctx);
                return 0;
            }
            pos += zn;
        }

        if (pos == len)
            break;

        t_size next = nlt_trie_state_move(trie, curr, word[pos]);
        if (next == NLT_NIL_STATE || next >= trie->m_total_states) {
            nlt_match_context_destroy(&ctx);
            return 0;
        }
        curr = next;
        ++pos;
    }

    if (!query_is_term_state(trie, curr)) {
        nlt_match_context_destroy(&ctx);
        return 0;
    }

    if (out_state) *out_state = curr;
    if (out_index) *out_index = rs_rank1(trie->m_is_term, curr);
    if (out_dict_rank) *out_dict_rank = nlt_trie_state_to_dict_rank(trie, curr);
    nlt_match_context_destroy(&ctx);
    return 1;
}

t_int32 nlt_trie_lower_bound_impl(t_nlt_trie *trie,
                                  t_nlt_match_context *ctx,
                                  const t_uint8 *word, t_size len,
                                  t_size *out_state,
                                  t_size *out_index,
                                  t_size *out_dict_rank,
                                  t_bool *out_found)
{
    if (!trie || (!word && len)) return NLT_ERR_INVALID;
    if (!trie->m_is_term || rs_size(trie->m_is_term) != trie->m_total_states)
        return NLT_ERR_INVALID;
    if (query_ensure_layer_info(trie) != NLT_OK)
        return NLT_ERR_INVALID;

    t_nlt_match_context local_ctx;
    if (!ctx) {
        nlt_match_context_init(&local_ctx);
        ctx = &local_ctx;
    }

    t_size curr = ctx->root ? ctx->root : NLT_ROOT_STATE;
    t_size i = ctx->pos;
    t_size j = ctx->zidx;
    t_size layer = query_layer_of_state(trie, curr);
    if (layer == NLT_NIL_STATE) layer = 0;
    t_size rank = 0;
    t_bool exact = 0;
    t_size result_rank = NLT_NIL_STATE;

    if (curr != NLT_ROOT_STATE) {
        t_size parent = curr;
        t_size parent_layer = layer;
        do {
            if (parent_layer == 0) {
                if (ctx == &local_ctx) nlt_match_context_destroy(&local_ctx);
                return NLT_ERR_INVALID;
            }
            --parent_layer;
            rank += query_rank_delta(rs_rank1(trie->m_is_term, parent + 1),
                                     trie->m_layer_id_rank[parent_layer].rank);
            parent = rs_select1(trie->m_louds, parent) - parent - 1;
        } while (parent != NLT_ROOT_STATE);
    } else {
        rank += query_rank_delta(rs_rank1(trie->m_is_term, 1),
                                 trie->m_layer_id_rank[0].rank);
    }

    while (1) {
        if (curr != NLT_ROOT_STATE && nlt_trie_is_pzip(trie, curr)) {
            t_uint8 *zs = NULL;
            t_size zn = 0;
            if (nlt_trie_get_zpath_data(trie, curr, ctx, &zs, &zn) != 0) {
                if (ctx == &local_ctx) nlt_match_context_destroy(&local_ctx);
                return NLT_ERR;
            }
            while (i < len && j < zn) {
                t_uint8 c1 = word[i++];
                t_uint8 c2 = zs[j++];
                if (c1 != c2) {
                    t_size state = curr + (c1 > c2 ? 1 : 0);
                    t_bool dec = (t_bool)(c1 < c2 &&
                                          query_is_term_state(trie, curr));
                    result_rank = query_lower_bound_trans_rank(
                        trie, state, layer, rank, dec);
                    goto done;
                }
            }
            if (j < zn) {
                result_rank = query_lower_bound_trans_rank(
                    trie, curr, layer, rank, query_is_term_state(trie, curr));
                goto done;
            }
            j = 0;
        }

        if (i == len) {
            exact = query_is_term_state(trie, curr);
            result_rank = query_lower_bound_trans_rank(
                trie, curr, layer, rank, exact);
            goto done;
        }

        t_bool found = 0;
        t_size mr = nlt_trie_state_move_lower_bound_smart(trie, curr, word[i], &found);
        if (!found) {
            if (mr == NLT_NIL_STATE) {
                result_rank = query_lower_bound_trans_rank(
                    trie, curr, layer, rank, 0);
            } else {
                ++layer;
                if (layer < trie->m_layer_id_rank_size) {
                    rank += query_rank_delta(rs_rank1(trie->m_is_term, mr),
                                             trie->m_layer_id_rank[layer].rank);
                }
                result_rank = query_lower_bound_trans_rank(
                    trie, mr, layer, rank, 0);
            }
            goto done;
        }
        curr = mr;
        ++layer;
        if (layer < trie->m_layer_id_rank_size) {
            rank += query_rank_delta(rs_rank1(trie->m_is_term, mr + 1),
                                     trie->m_layer_id_rank[layer].rank);
        }
        ++i;
    }

done:
    t_size result = NLT_NIL_STATE;
    t_size max_rank = rs_max_rank1(trie->m_is_term);
    if (result_rank != NLT_NIL_STATE && result_rank < max_rank)
        result = nlt_trie_dict_rank_to_state(trie, result_rank);
    if (out_state) *out_state = result;
    if (out_found) *out_found = (t_bool)(exact && result != NLT_NIL_STATE);
    if (out_index) {
        *out_index = result == NLT_NIL_STATE ? NLT_NIL_STATE : rs_rank1(trie->m_is_term, result);
    }
    if (out_dict_rank) {
        *out_dict_rank = result == NLT_NIL_STATE ? NLT_NIL_STATE : result_rank;
    }
    if (ctx == &local_ctx) nlt_match_context_destroy(&local_ctx);
    return NLT_OK;
}

t_int32 nlt_trie_lower_bound(t_nlt_trie *trie,
                             const t_uint8 *word, t_size len,
                             t_size *out_state,
                             t_size *out_index,
                             t_size *out_dict_rank,
                             t_bool *out_found)
{
    t_nlt_match_context ctx;
    nlt_match_context_init(&ctx);
    t_int32 ret = nlt_trie_lower_bound_impl(trie, &ctx, word, len,
                                            out_state, out_index,
                                            out_dict_rank, out_found);
    nlt_match_context_destroy(&ctx);
    return ret;
}

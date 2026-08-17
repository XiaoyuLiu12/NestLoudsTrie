#include "nlt_intvector.h"

t_nlt_uint_vector *nlt_uint_vector_create(void)
{
    t_nlt_uint_vector *vec = (t_nlt_uint_vector *)malloc(sizeof(t_nlt_uint_vector));
    if (NULL == vec)
        return NULL;
    nullize(vec);
    return vec;
};

t_void nlt_uint_vector_destroy(t_nlt_uint_vector *vec)
{
    if (NULL == vec)
        return;
    if (vec->data)
        free(vec->data);
    free(vec);
};

t_void nlt_uint_vector_clear(t_nlt_uint_vector *vec)
{
    if (NULL == vec)
        return;
    if (vec->data)
        free(vec->data);
    nullize(vec);
};

t_int32 nlt_uint_vector_build_from_u64(t_nlt_uint_vector *vec, t_uint64 *values, t_size count)
{
    if (NULL == vec || (NULL == values && count > 0))
        return -1;

    nlt_uint_vector_clear(vec);
    if (count == 0)
        return 0;
    // 计算最大值和最小值
    t_uint64 max_val = values[0];
    t_uint64 min_val = values[0];
    for (t_size i = 0; i < count; i++)
    {
        if (values[i] > max_val)
            max_val = values[i];
        if (values[i] < min_val)
            min_val = values[i];
    }
    // 计算所需位宽和内存大小
    t_size bits = compute_uintbits(max_val - min_val);
    t_size mem_size = compute_mem_size(bits, count);
    t_uint8 *data = mem_size ? (t_uint8 *)calloc(1, mem_size) : NULL;
    if (mem_size && NULL == data)
        return -1;

    // 掩码
    t_uint64 mask = (bits == 64) ? UINT64_MAX : ((1ULL << bits) - 1);
    // 存储插值
    if (bits != 0) {
        for (t_size i = 0; i < count; i++)
        {
            t_uint64 wire_val = values[i] - min_val;
            set_wire(data, i, bits, mask, wire_val);
        }
    }
    vec->data = data;
    vec->data_size = mem_size;
    vec->bits_per_elem = bits;
    vec->mask = mask;
    vec->size = count;
    vec->min_val = min_val;
    return 0;
}

t_int32 nlt_uint_vector_build_from_u32(t_nlt_uint_vector* vec, t_uint32* values, t_size count)
{
    if(NULL == vec || (NULL == values && count > 0)) return -1;
    if(0 == count) {
        nlt_uint_vector_clear(vec);
        return 0;
    }

    // 将uint32数组转为uint64数组
    t_uint64* values_u64 = (t_uint64*)malloc(sizeof(t_uint64)* count);
    if(NULL == values_u64) return -1;

    for(t_size i =0;i<count;i++){
        values_u64[i]=(t_uint64)values[i];
    }
    t_int32 ret = nlt_uint_vector_build_from_u64(vec, values_u64, count);
    free(values_u64);
    return ret;
};

t_uint64 nlt_uint_vector_get(t_nlt_uint_vector *vec, t_size idx)
{
    assert(vec);
    assert(idx < vec->size);
    if (vec->bits_per_elem == 0)
        return vec->min_val;
    t_uint64 wire_val = fast_get(vec->data, vec->bits_per_elem, vec->mask, idx);
    return wire_val + vec->min_val;
};

t_void nlt_uint_vector_get2(t_nlt_uint_vector* vec, t_size idx, t_uint64 out[2])
{
    assert(NULL != vec);
    assert(idx +1<vec->size);
    assert(NULL != out);
    if (vec->bits_per_elem == 0) {
        out[0] = vec->min_val;
        out[1] = vec->min_val;
        return;
    }
    t_uint64 wire_val1=fast_get(vec->data, vec->bits_per_elem, vec->mask, idx);
    t_uint64 wire_val2=fast_get(vec->data, vec->bits_per_elem, vec->mask,idx+1);
    out[0]=wire_val1+vec->min_val;
    out[1]=wire_val2+vec->min_val;
};

/**
 * @brief 序列化到文件
 * 格式:[8字节: size][8字节: bits_per_elem][8字节: min_val][8字节: data_size][data_size字节: data]
 */
t_ssize nlt_uint_vector_serialize(t_nlt_uint_vector* vec, t_file_handle fp)
{
    if (!vec || !fp) return -1;

    t_ssize total = 0;

    /* 写入元数据 */
    t_uint64 metadata[4];
    metadata[0] = vec->size;
    metadata[1] = vec->bits_per_elem;
    metadata[2] = vec->min_val;
    metadata[3] = vec->data_size;

    if (fwrite(metadata, sizeof(t_uint64), 4, fp) != 4) {
        return -1;
    }
    total += 4 * sizeof(t_uint64);

    /* 写入数据 */
    if (vec->data_size > 0 && vec->data) {
        if (fwrite(vec->data, 1, vec->data_size, fp) != vec->data_size) {
            return -1;
        }
        total += vec->data_size;
    }

    return total;
}

t_ssize nlt_uint_vector_deserialize(t_nlt_uint_vector* vec, t_file_handle fp)
{
    if (!vec || !fp) return -1;

    /* 清空现有数据 */
    nlt_uint_vector_clear(vec);

    t_ssize total = 0;

    /* 读取元数据 */
    t_uint64 metadata[4];
    if (fread(metadata, sizeof(t_uint64), 4, fp) != 4) {
        return -1;
    }
    total += 4 * sizeof(t_uint64);

    vec->size = metadata[0];
    vec->bits_per_elem = (t_uint8)metadata[1];
    if (vec->bits_per_elem > 64)
        return -1;
    vec->min_val = metadata[2];
    vec->data_size = metadata[3];
    vec->mask = (vec->bits_per_elem == 64) ? UINT64_MAX : ((1ULL << vec->bits_per_elem) - 1);

    /* 读取数据 */
    if (vec->data_size > 0) {
        vec->data = (t_uint8*)malloc(vec->data_size);
        if (!vec->data) {
            nullize(vec);
            return -1;
        }

        if (fread(vec->data, 1, vec->data_size, fp) != vec->data_size) {
            free(vec->data);
            nullize(vec);
            return -1;
        }
        total += vec->data_size;
    }

    return total;
}

/**
 * @brief 零拷贝加载
 */
t_int32 nlt_uint_vector_risk_set_data(
    t_nlt_uint_vector* vec,
    t_uint8* data,
    t_size size,
    t_uint8 bits_per_elem,
    t_uint64 min_val
) {
    if (!vec) return -1;
    if (bits_per_elem > 64) return -1;
    if (size > 0 && bits_per_elem > 0 && !data) return -1;
    if (size == 0 && data) return -1;

    /* 清空现有数据但不释放外部内存 */
    if (vec->data) {
        free(vec->data);
    }

    /* 计算数据大小 */
    t_size data_size = (size == 0) ? 0 : compute_mem_size(bits_per_elem, size);

    /* 验证16字节对齐 */
    assert(data_size % 16 == 0);

    /* 直接使用外部内存 */
    vec->data = data;
    vec->size = size;
    vec->bits_per_elem = bits_per_elem;
    vec->min_val = min_val;
    vec->mask = (bits_per_elem == 64) ? UINT64_MAX : ((1ULL << bits_per_elem) - 1);
    vec->data_size = data_size;

    return 0;
}

t_void nlt_uint_vector_print_stats(t_nlt_uint_vector *vec, FILE *fp)
{
    if (!vec || !fp)
        return;
    fprintf(fp, "UintVector Statistics:\n");
    fprintf(fp, "  Size        : %zu elements\n", vec->size);
    fprintf(fp, "  BitsPerElem : %u bits\n", vec->bits_per_elem);
    fprintf(fp, "  MinValue    : %llu\n", (unsigned long long)vec->min_val);
    fprintf(fp, "  MemSize     : %zu bytes\n", vec->data_size);

    if (vec->size > 0)
    {
        double bytes_per_elem = (double)vec->data_size /
                                vec->size;
        double compression_ratio = 8.0 / bytes_per_elem;
        fprintf(fp, "  BytesPerElem: %.2f bytes\n",
                bytes_per_elem);
        fprintf(fp, "  Compression : %.2fx (vs uint64_t)\n",
                compression_ratio);
    }
};

t_bool nlt_uint_vector_verify(t_nlt_uint_vector *vec)
{
    if (!vec)
    {
        return false;
    }

    /* 检查基本约束 */
    if (vec->bits_per_elem > 64)
        return false;
    if (vec->size > 0 && vec->bits_per_elem > 0 && !vec->data)
        return false;
    if (vec->size == 0 && vec->data)
        return false;

    /* 检查内存大小 */
    t_size expected_size = compute_mem_size(vec->bits_per_elem,
                                            vec->size);
    if (vec->data_size != expected_size)
        return false;

    /* 检查掩码 */
    t_uint64 expected_mask;
    if (vec->bits_per_elem == 64)
        expected_mask = UINT64_MAX;
    else if (vec->bits_per_elem == 0)
        expected_mask = 0;
    else
        expected_mask = (1ULL << vec->bits_per_elem) - 1;

    if (vec->mask != expected_mask)
        return false;
    return true;
};

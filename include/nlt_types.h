// 基础参数类型
#ifndef NLT_TYPES_H
#define NLT_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "utils.h"

typedef t_uint32 t_index;

// 错误码
typedef enum
{
    NLT_OK = 0,                   // 成功
    NLT_ERROR_NOMEM = -1,         // 内存不足
    NLT_ERROR_NOTFOUND = -2,      // 未找到
    NLT_ERROR_INVALID_PARAM = -3, // 无效参数
    NLT_ERROR_IO = -4,            // IO错误
} t_nlt_error;

// key-offset对
typedef struct nlt_kv_pair t_nlt_kv_pair;
struct nlt_kv_pair
{
    t_uint8* key;
    t_int32 key_len;
    t_uint64 offset;
};


#endif // NLT_TYPES_H
#include <nlt_config.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* ============================================================================
 * 辅助函数
 * ============================================================================ */
// 从环境变量获取布尔值，默认值为 default_val
static t_bool get_env_bool(char* name, t_bool default_val) {
    char* env = getenv(name);
    if (!env) return default_val;
    return atoi(env) ? 1 : 0;
}

/* 解析两位十六进制字符 */
static t_bool parse_hex2(const char* s, t_uint8* out) {
    if (!s || !out) return 0;
    if (!isxdigit((unsigned char)s[0]) || !isxdigit((unsigned char)s[1]))
        return 0;
    t_uint8 hi = (t_uint8)(isdigit((unsigned char)s[0]) ? s[0]-'0' : tolower((unsigned char)s[0])-'a'+10);
    t_uint8 lo = (t_uint8)(isdigit((unsigned char)s[1]) ? s[1]-'0' : tolower((unsigned char)s[1])-'a'+10);
    *out = (t_uint8)((hi << 4) | lo);
    return 1;
}

/* ============================================================================
 * API 实现
 * ============================================================================ */
t_nlt_config* nlt_config_create(void) {
    t_nlt_config* cfg = (t_nlt_config*)calloc(1, sizeof(t_nlt_config));
    if (!cfg) return NULL;

    /* 嵌套控制 */
    cfg->nestLevel   = 4;
    cfg->nestScale   = 8;

    /* 分片控制 */
    cfg->maxFragLen  = 512;
    cfg->minFragLen  = 8;

    /* 压缩控制 */
    cfg->minLinkStrLen        = 3;
    cfg->corestrCompressLevel = 1;

    /* 后缀数组（保留兼容性，默认0） */
    cfg->saFragMinFreq = 0;
    cfg->bzMinLen      = 0;

    /* 标志位：
     *   flags.set1(optSearchDelimForward)  // bit 1
     *   flags.set1(optCutFragOnPunct)      // bit 2
     *   flags.set1(optUseDawgStrPool)      // bit 3
     */
    cfg->flags = NLT_OPT_SEARCH_DELIM_FORWARD |
                 NLT_OPT_CUT_FRAG_ON_PUNCT    |
                 NLT_OPT_USE_DAWG_STR_POOL;

    /* bestDelimBits: 设置 '\0', '\r', '\n' 为最佳分隔符 */
    cfg->bestDelimBits['\0' / 8] |= (t_uint8)(1u << ('\0' % 8));
    cfg->bestDelimBits['\r' / 8] |= (t_uint8)(1u << ('\r' % 8));
    cfg->bestDelimBits['\n' / 8] |= (t_uint8)(1u << ('\n' % 8));

    /* 临时文件 */
    cfg->tmpLevel = 0;
    cfg->tmpDir[0] = '\0';

    /* 优化选项 */
    cfg->isInputSorted          = 0;
    cfg->useMixedCoreLink       = 1;
    cfg->enableQueueCompression = 1;
    cfg->speedupNestTrieBuild   = 0;
    cfg->fastLabel              = 0;

    /* 调试 */
    cfg->debugLevel = 0;

    /* 公共前缀 */
    cfg->commonPrefix[0]  = '\0';
    cfg->commonPrefixLen  = 0;

    /* 高频片段位图 */
    cfg->isHiFreqFrag     = NULL;
    cfg->isHiFreqFragSize = 0;
    cfg->isHiFreqFragCap  = 0;

    return cfg;
}

void nlt_config_destroy(t_nlt_config* cfg) {
    if (!cfg) return;
    if (cfg->isHiFreqFrag) {
        free(cfg->isHiFreqFrag);
        cfg->isHiFreqFrag = NULL;
    }
    free(cfg);
}

void nlt_config_init_from_env(t_nlt_config* cfg) {
    char* env;

    if ((env = getenv("NestLoudsTrie_debugLevel")))
        cfg->debugLevel = (t_uint8)atoi(env);

    if ((env = getenv("NestLoudsTrie_nestLevel")))
        cfg->nestLevel = (t_int32)strtol(env, NULL, 10);

    if ((env = getenv("NestLoudsTrie_nestScale")))
        cfg->nestScale = (t_int32)strtol(env, NULL, 10);

    if ((env = getenv("NestLoudsTrie_minFragLen")))
        cfg->minFragLen = (t_int32)strtol(env, NULL, 10);

    if ((env = getenv("NestLoudsTrie_maxFragLen")))
        cfg->maxFragLen = (t_int32)strtol(env, NULL, 10);

    if ((env = getenv("NestLoudsTrie_saFragMinFreq")))
        cfg->saFragMinFreq = (t_int32)strtol(env, NULL, 10);

    if ((env = getenv("NestLoudsTrie_bzMinLen")))
        cfg->bzMinLen = (t_int32)strtol(env, NULL, 10);

    /* 验证范围 */
    if (cfg->minFragLen > 256) {
        fprintf(stderr, "NestLoudsTrie_minFragLen=%d is too large, set to 256\n", cfg->minFragLen);
        cfg->minFragLen = 256;
    }
    if (cfg->maxFragLen >= 0 && cfg->maxFragLen < 16) {
        fprintf(stderr, "NestLoudsTrie_maxFragLen=%d is too small, set to 16\n", cfg->maxFragLen);
        cfg->maxFragLen = 16;
    }

    if ((env = getenv("NestLoudsTrie_bestDelim"))) {
        fprintf(stderr, "NestLoudsTrie_bestDelim=%s\n", env);
        nlt_config_set_best_delims(cfg, env);
    }

    if ((env = getenv("NestLoudsTrie_isInputSorted")))
        cfg->isInputSorted = atoi(env) ? 1 : 0;

    if ((env = getenv("NestLoudsTrie_isSearchDelimForward"))) {
        if (atoi(env))
            cfg->flags |= NLT_OPT_SEARCH_DELIM_FORWARD;
        else
            cfg->flags &= ~(t_uint32)NLT_OPT_SEARCH_DELIM_FORWARD;
    }

    if ((env = getenv("NestLoudsTrie_optCutFragOnPunct"))) {
        if (atoi(env))
            cfg->flags |= NLT_OPT_CUT_FRAG_ON_PUNCT;
        else
            cfg->flags &= ~(t_uint32)NLT_OPT_CUT_FRAG_ON_PUNCT;
    }

    if ((env = getenv("NestLoudsTrie_minLinkStrLen")))
        cfg->minLinkStrLen = (t_int32)strtol(env, NULL, 10);

    if ((env = getenv("NestLoudsTrie_corestrCompressLevel")))
        cfg->corestrCompressLevel = (t_int32)strtol(env, NULL, 10);

    if ((env = getenv("NestLoudsTrie_tmpDir"))) {
        strncpy(cfg->tmpDir, env, sizeof(cfg->tmpDir) - 1);
        cfg->tmpDir[sizeof(cfg->tmpDir) - 1] = '\0';
    }

    if ((env = getenv("NestLoudsTrie_tmpLevel")))
        cfg->tmpLevel = (t_int32)strtol(env, NULL, 10);

    cfg->enableQueueCompression = get_env_bool("NestLoudsTrie_enableQueueCompression", 1);
    cfg->useMixedCoreLink       = get_env_bool("NestLoudsTrie_useMixedCoreLink",       1);
    cfg->speedupNestTrieBuild   = get_env_bool("NestLoudsTrie_speedupNestTrieBuild",    0);

    if (cfg->debugLevel >= 1) {
        fprintf(stderr, "debugLevel            = %d\n", cfg->debugLevel);
        fprintf(stderr, "optSearchDelimForward = %d\n",
                (cfg->flags & NLT_OPT_SEARCH_DELIM_FORWARD) ? 1 : 0);
        fprintf(stderr, "optCutFragOnPunct     = %d\n",
                (cfg->flags & NLT_OPT_CUT_FRAG_ON_PUNCT) ? 1 : 0);
        fprintf(stderr, "nestLevel             = %d\n", cfg->nestLevel);
        fprintf(stderr, "nestScale             = %d\n", cfg->nestScale);
        fprintf(stderr, "minFragLen            = %d\n", cfg->minFragLen);
        fprintf(stderr, "maxFragLen            = %d\n", cfg->maxFragLen);
        fprintf(stderr, "minLinkStrLen         = %d\n", cfg->minLinkStrLen);
        fprintf(stderr, "saFragMinFreq         = %d\n", cfg->saFragMinFreq);
        fprintf(stderr, "corestrCompressLevel  = %d\n", cfg->corestrCompressLevel);
        fprintf(stderr, "isInputSorted         = %d\n", cfg->isInputSorted);
        fprintf(stderr, "enableQueueCompression= %d\n", cfg->enableQueueCompression);
        fprintf(stderr, "useMixedCoreLink      = %d\n", cfg->useMixedCoreLink);
        fprintf(stderr, "speedupNestTrieBuild  = %d\n", cfg->speedupNestTrieBuild);
    }
}

void nlt_config_set_best_delims(t_nlt_config* cfg, char* delims) {
    if (!cfg || !delims) return;

    size_t len = strlen(delims);
    for (size_t i = 0; i < len; ) {
        t_uint8 ch;
        if (delims[i] == '\\') {
            i++;
            if (i >= len) {
                ch = '\\';
                cfg->bestDelimBits[ch / 8] |= (t_uint8)(1u << (ch % 8));
                break;
            }
            switch (delims[i]) {
            case '0':  ch = '\0'; i++; break;
            case 'n':  ch = '\n'; i++; break;
            case 'r':  ch = '\r'; i++; break;
            case 't':  ch = '\t'; i++; break;
            case 'v':  ch = '\v'; i++; break;
            case '\\': ch = '\\'; i++; break;
            case 'x':
                if (i + 2 < len && parse_hex2(delims + i + 1, &ch)) {
                    i += 3;
                } else {
                    ch = 'x';
                    i++;
                }
                break;
            default:
                ch = (t_uint8)delims[i++];
                break;
            }
        } else {
            ch = (t_uint8)delims[i++];
        }
        cfg->bestDelimBits[ch / 8] |= (t_uint8)(1u << (ch % 8));
    }
}

t_int32 nlt_config_set_common_prefix(t_nlt_config* cfg, const t_void* prefix, t_size len) {
    if (!cfg || (len && !prefix)) return NLT_ERROR_INVALID_PARAM;
    if (len > sizeof(cfg->commonPrefix)) return NLT_ERROR_INVALID_PARAM;
    if (len) memcpy(cfg->commonPrefix, prefix, len);
    if (len < sizeof(cfg->commonPrefix))
        cfg->commonPrefix[len] = '\0';
    cfg->commonPrefixLen = len;
    return 0;
}

/**
 * 分配高频片段位图
 */
t_int32 nlt_config_alloc_hi_freq_frag(t_nlt_config* cfg, t_size size) {
    if (!cfg) return -1;
    if (cfg->isHiFreqFrag) {
        free(cfg->isHiFreqFrag);
        cfg->isHiFreqFrag = NULL;
    }
    cfg->isHiFreqFragSize = 0;
    cfg->isHiFreqFragCap  = 0;
    if (size == 0) return 0;
    t_size byte_count = (size + 7) / 8;
    cfg->isHiFreqFrag = (t_uint8*)calloc(byte_count, 1);
    if (!cfg->isHiFreqFrag) return -1;
    cfg->isHiFreqFragSize = size;
    cfg->isHiFreqFragCap  = byte_count;
    return 0;
}

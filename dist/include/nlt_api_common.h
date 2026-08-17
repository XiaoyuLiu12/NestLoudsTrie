#ifndef NLT_API_COMMON_H
#define NLT_API_COMMON_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NLT_API_NIL ((size_t)-1)

typedef enum nlt_status {
    NLT_STATUS_OK = 0,
    NLT_STATUS_ERROR = -1,
    NLT_STATUS_UNSUPPORTED = -2,
    NLT_STATUS_NOMEM = -3,
    NLT_STATUS_INVALID_ARGUMENT = -4,
    NLT_STATUS_NOT_FOUND = -5,
    NLT_STATUS_CORRUPTION = -6,
    NLT_STATUS_BUFFER_TOO_SMALL = -7
} nlt_status_t;

#ifdef __cplusplus
}
#endif

#endif /* NLT_API_COMMON_H */

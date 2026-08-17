/* Unity Test Framework v2.5.2
 * Copyright (c) 2007-14 Mike Karlesky, Mark VanderVoord, Greg Williams
 * SPDX-License-Identifier: MIT
 */

#ifndef UNITY_FRAMEWORK_H
#define UNITY_FRAMEWORK_H

#include <stdint.h>
#include <stddef.h>
#include <setjmp.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Unity Configuration */
#ifndef UNITY_OUTPUT_CHAR
#define UNITY_OUTPUT_CHAR(a) putchar(a)
#endif

#ifndef UNITY_OUTPUT_FLUSH
#define UNITY_OUTPUT_FLUSH() fflush(stdout)
#endif

#ifndef UNITY_OUTPUT_START
#define UNITY_OUTPUT_START()
#endif

#ifndef UNITY_OUTPUT_COMPLETE
#define UNITY_OUTPUT_COMPLETE()
#endif

/* Unity Internal Structures */
struct UNITY_STORAGE_T {
    const char* TestFile;
    const char* CurrentTestName;
    uint32_t CurrentTestLineNumber;
    uint32_t NumberOfTests;
    uint32_t TestFailures;
    uint32_t TestIgnores;
    uint8_t CurrentTestFailed;
    uint8_t CurrentTestIgnored;
    jmp_buf AbortFrame;
};

extern struct UNITY_STORAGE_T Unity;

/* Test Running Macros */
#define UNITY_BEGIN() UnityBegin(__FILE__)
#define UNITY_END() UnityEnd()

#define RUN_TEST(func) UnityDefaultTestRun(func, #func, __LINE__)

/* Assertion Macros */
#define TEST_ASSERT(condition) \
    do { if (!(condition)) { \
        UnityFail("Expression Evaluated To FALSE", __LINE__); \
    }} while(0)

#define TEST_ASSERT_TRUE(condition) TEST_ASSERT(condition)
#define TEST_ASSERT_FALSE(condition) TEST_ASSERT(!(condition))
#define TEST_ASSERT_NULL(pointer) TEST_ASSERT((pointer) == NULL)
#define TEST_ASSERT_NOT_NULL(pointer) TEST_ASSERT((pointer) != NULL)

#define TEST_ASSERT_EQUAL_INT(expected, actual) \
    UnityAssertEqualNumber((int32_t)(expected), (int32_t)(actual), NULL, __LINE__, UNITY_DISPLAY_STYLE_INT)

#define TEST_ASSERT_EQUAL_UINT8(expected, actual) \
    UnityAssertEqualNumber((int32_t)(uint8_t)(expected), (int32_t)(uint8_t)(actual), NULL, __LINE__, UNITY_DISPLAY_STYLE_UINT8)

#define TEST_ASSERT_EQUAL_UINT64(expected, actual) \
    UnityAssertEqualNumber64((int64_t)(expected), (int64_t)(actual), NULL, __LINE__, UNITY_DISPLAY_STYLE_UINT64)

#define TEST_ASSERT_EQUAL_size_t(expected, actual) \
    UnityAssertEqualNumber((int32_t)(expected), (int32_t)(actual), NULL, __LINE__, UNITY_DISPLAY_STYLE_UINT)

#define TEST_ASSERT_EQUAL_STRING(expected, actual) \
    UnityAssertEqualString((const char*)(expected), (const char*)(actual), NULL, __LINE__)

#define TEST_ASSERT_GREATER_THAN(threshold, actual) \
    UnityAssertGreaterOrLessOrEqualNumber((int32_t)(threshold), (int32_t)(actual), UNITY_GREATER_THAN, NULL, __LINE__, UNITY_DISPLAY_STYLE_INT)

#define TEST_ASSERT_EQUAL(expected, actual) \
    UnityAssertEqualNumber((int32_t)(expected), (int32_t)(actual), NULL, __LINE__, UNITY_DISPLAY_STYLE_INT)

#define TEST_ASSERT_NOT_EQUAL(expected, actual) \
    do { if ((int32_t)(expected) == (int32_t)(actual)) { \
        UnityFail("Expected NOT EQUAL but was equal", __LINE__); \
    }} while(0)

#define TEST_ASSERT_EQUAL_UINT32(expected, actual) \
    UnityAssertEqualNumber((int32_t)(uint32_t)(expected), (int32_t)(uint32_t)(actual), NULL, __LINE__, UNITY_DISPLAY_STYLE_UINT32)

#define TEST_FAIL_MESSAGE(message) UnityFail((message), __LINE__)
#define TEST_FAIL() UnityFail("Fail", __LINE__)
#define TEST_IGNORE_MESSAGE(message) UnityIgnore((message), __LINE__)
#define TEST_IGNORE() UnityIgnore(NULL, __LINE__)

/* Display Styles */
typedef enum {
    UNITY_DISPLAY_STYLE_INT,
    UNITY_DISPLAY_STYLE_UINT,
    UNITY_DISPLAY_STYLE_UINT8,
    UNITY_DISPLAY_STYLE_UINT16,
    UNITY_DISPLAY_STYLE_UINT32,
    UNITY_DISPLAY_STYLE_UINT64,
    UNITY_DISPLAY_STYLE_HEX8,
    UNITY_DISPLAY_STYLE_HEX16,
    UNITY_DISPLAY_STYLE_HEX32
} UNITY_DISPLAY_STYLE_T;

typedef enum {
    UNITY_EQUAL_TO,
    UNITY_GREATER_THAN,
    UNITY_GREATER_OR_EQUAL,
    UNITY_SMALLER_THAN,
    UNITY_SMALLER_OR_EQUAL
} UNITY_COMPARISON_T;

/* Unity Core Functions */
void UnityBegin(const char* filename);
int UnityEnd(void);
void UnityDefaultTestRun(void (*Func)(void), const char* FuncName, const int FuncLineNum);

/* setUp and tearDown - user must define these */
extern void setUp(void);
extern void tearDown(void);

void UnityFail(const char* message, const int line);
void UnityIgnore(const char* message, const int line);

void UnityAssertEqualNumber(const int32_t expected, const int32_t actual,
                            const char* msg, const uint32_t line,
                            const UNITY_DISPLAY_STYLE_T style);

void UnityAssertEqualNumber64(const int64_t expected, const int64_t actual,
                              const char* msg, const uint32_t line,
                              const UNITY_DISPLAY_STYLE_T style);

void UnityAssertGreaterOrLessOrEqualNumber(const int32_t threshold, const int32_t actual,
                                           const UNITY_COMPARISON_T compare,
                                           const char* msg, const uint32_t line,
                                           const UNITY_DISPLAY_STYLE_T style);

void UnityAssertEqualString(const char* expected, const char* actual,
                           const char* msg, const uint32_t line);

#ifdef __cplusplus
}
#endif

#endif /* UNITY_FRAMEWORK_H */

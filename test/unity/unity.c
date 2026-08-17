/* Unity Test Framework v2.5.2
 * Copyright (c) 2007-14 Mike Karlesky, Mark VanderVoord, Greg Williams
 * SPDX-License-Identifier: MIT
 */

#include "unity.h"
#include <stdio.h>
#include <string.h>

struct UNITY_STORAGE_T Unity;

/* Unity Begin/End */
void UnityBegin(const char* filename) {
    Unity.TestFile = filename;
    Unity.CurrentTestName = NULL;
    Unity.CurrentTestLineNumber = 0;
    Unity.NumberOfTests = 0;
    Unity.TestFailures = 0;
    Unity.TestIgnores = 0;
    Unity.CurrentTestFailed = 0;
    Unity.CurrentTestIgnored = 0;
}

int UnityEnd(void) {
    UNITY_OUTPUT_CHAR('\n');
    if (Unity.TestFailures == 0U) {
        printf("%d Tests %d Failures %d Ignored\n",
               Unity.NumberOfTests, Unity.TestFailures, Unity.TestIgnores);
        printf("OK\n");
    } else {
        printf("%d Tests %d Failures %d Ignored\n",
               Unity.NumberOfTests, Unity.TestFailures, Unity.TestIgnores);
        printf("FAIL\n");
    }
    UNITY_OUTPUT_FLUSH();
    return (int)(Unity.TestFailures);
}

/* Test Runner */
void UnityDefaultTestRun(void (*Func)(void), const char* FuncName, const int FuncLineNum) {
    Unity.CurrentTestName = FuncName;
    Unity.CurrentTestLineNumber = (uint32_t)FuncLineNum;
    Unity.NumberOfTests++;
    Unity.CurrentTestFailed = 0;
    Unity.CurrentTestIgnored = 0;

    if (setjmp(Unity.AbortFrame) == 0) {
        setUp();      /* Call setUp before test */
        Func();       /* Run the test */
        tearDown();   /* Call tearDown after test */
    }

    if (Unity.CurrentTestIgnored) {
        Unity.TestIgnores++;
        UNITY_OUTPUT_CHAR('I');
    } else if (Unity.CurrentTestFailed) {
        Unity.TestFailures++;
        UNITY_OUTPUT_CHAR('F');
    } else {
        UNITY_OUTPUT_CHAR('.');
    }
    UNITY_OUTPUT_FLUSH();
}

/* Failure Handling */
void UnityFail(const char* message, const int line) {
    Unity.CurrentTestFailed = 1;
    printf("\n%s:%d:%s:FAIL: %s\n",
           Unity.TestFile,
           line,
           Unity.CurrentTestName,
           message);
    longjmp(Unity.AbortFrame, 1);
}

void UnityIgnore(const char* message, const int line) {
    Unity.CurrentTestIgnored = 1;
    printf("\n%s:%d:%s:IGNORE: %s\n",
           Unity.TestFile,
           line,
           Unity.CurrentTestName,
           message ? message : "");
    longjmp(Unity.AbortFrame, 1);
}

/* Number Assertions */
void UnityAssertEqualNumber(const int32_t expected, const int32_t actual,
                            const char* msg, const uint32_t line,
                            const UNITY_DISPLAY_STYLE_T style) {
    (void)style;
    if (expected != actual) {
        char buffer[128];
        snprintf(buffer, sizeof(buffer),
                "Expected %d Was %d. %s",
                (int)expected, (int)actual, msg ? msg : "");
        UnityFail(buffer, line);
    }
}

void UnityAssertEqualNumber64(const int64_t expected, const int64_t actual,
                              const char* msg, const uint32_t line,
                              const UNITY_DISPLAY_STYLE_T style) {
    (void)style;
    if (expected != actual) {
        char buffer[128];
        snprintf(buffer, sizeof(buffer),
                "Expected %lld Was %lld. %s",
                (long long)expected, (long long)actual, msg ? msg : "");
        UnityFail(buffer, line);
    }
}

void UnityAssertGreaterOrLessOrEqualNumber(const int32_t threshold, const int32_t actual,
                                           const UNITY_COMPARISON_T compare,
                                           const char* msg, const uint32_t line,
                                           const UNITY_DISPLAY_STYLE_T style) {
    (void)style;
    int failed = 0;

    switch (compare) {
        case UNITY_GREATER_THAN:
            failed = (actual <= threshold);
            break;
        case UNITY_GREATER_OR_EQUAL:
            failed = (actual < threshold);
            break;
        case UNITY_SMALLER_THAN:
            failed = (actual >= threshold);
            break;
        case UNITY_SMALLER_OR_EQUAL:
            failed = (actual > threshold);
            break;
        case UNITY_EQUAL_TO:
            failed = (actual != threshold);
            break;
        default:
            failed = 1;
            break;
    }

    if (failed) {
        char buffer[128];
        const char* compare_str = "?";
        switch (compare) {
            case UNITY_GREATER_THAN: compare_str = ">"; break;
            case UNITY_GREATER_OR_EQUAL: compare_str = ">="; break;
            case UNITY_SMALLER_THAN: compare_str = "<"; break;
            case UNITY_SMALLER_OR_EQUAL: compare_str = "<="; break;
            case UNITY_EQUAL_TO: compare_str = "=="; break;
        }
        snprintf(buffer, sizeof(buffer),
                "Expected %d %s %d. %s",
                (int)actual, compare_str, (int)threshold, msg ? msg : "");
        UnityFail(buffer, line);
    }
}

/* String Assertions */
void UnityAssertEqualString(const char* expected, const char* actual,
                           const char* msg, const uint32_t line) {
    if (expected == NULL && actual == NULL) {
        return;
    }

    if (expected == NULL || actual == NULL) {
        char buffer[128];
        snprintf(buffer, sizeof(buffer),
                "Expected '%s' Was '%s'. %s",
                expected ? expected : "NULL",
                actual ? actual : "NULL",
                msg ? msg : "");
        UnityFail(buffer, line);
        return;
    }

    if (strcmp(expected, actual) != 0) {
        char buffer[256];
        snprintf(buffer, sizeof(buffer),
                "Expected '%s' Was '%s'. %s",
                expected, actual, msg ? msg : "");
        UnityFail(buffer, line);
    }
}

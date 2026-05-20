#ifndef TEST_UTILS_H
#define TEST_UTILS_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <time.h>

// ANSI color codes
#define COLOR_RESET   "\033[0m"
#define COLOR_RED     "\033[31m"
#define COLOR_GREEN   "\033[32m"
#define COLOR_YELLOW  "\033[33m"
#define COLOR_BLUE    "\033[34m"
#define COLOR_MAGENTA "\033[35m"
#define COLOR_CYAN    "\033[36m"

// Test result tracking
typedef enum {
    TEST_PASS = 0,
    TEST_FAIL = 1,
    TEST_SKIP = 2
} test_result_t;

typedef struct {
    const char *name;
    test_result_t result;
    const char *message;
} test_case_t;

// Test suite structure
typedef struct {
    const char *name;
    test_case_t *cases;
    size_t count;
    size_t capacity;
} test_suite_t;

// Global test state
extern size_t g_tests_run;
extern size_t g_tests_passed;
extern size_t g_tests_failed;

// Utility functions
void print_header(const char *title);
void print_section(const char *title);
void test_init(test_suite_t *suite, const char *name);
void test_add_case(test_suite_t *suite, const char *name, test_result_t result, const char *msg);
void test_print_results(test_suite_t *suite);
void test_summary(void);

// Hex dump utility
void hex_dump(const char *prefix, const uint8_t *data, size_t len);

// Timing utility
typedef struct {
    struct timespec start;
} test_timer_t;
void timer_start(test_timer_t *t);
double timer_elapsed_ms(test_timer_t *t);

// Assert macros
#define TEST_ASSERT(cond, suite, msg) do { \
    g_tests_run++; \
    if (cond) { \
        g_tests_passed++; \
        test_add_case(suite, msg, TEST_PASS, "OK"); \
        printf(COLOR_GREEN "[PASS]" COLOR_RESET " %s\n", msg); \
    } else { \
        g_tests_failed++; \
        test_add_case(suite, msg, TEST_FAIL, "Assertion failed: " #cond); \
        printf(COLOR_RED "[FAIL]" COLOR_RESET " %s\n", msg); \
    } \
} while(0)

#define TEST_ASSERT_TRUE(cond, suite, msg) TEST_ASSERT(cond, suite, msg)
#define TEST_ASSERT_FALSE(cond, suite, msg) TEST_ASSERT(!(cond), suite, msg)
#define TEST_ASSERT_EQ(a, b, suite, msg) TEST_ASSERT((a) == (b), suite, msg)
#define TEST_ASSERT_NE(a, b, suite, msg) TEST_ASSERT((a) != (b), suite, msg)
#define TEST_ASSERT_MEMEQ(a, b, len, suite, msg) TEST_ASSERT(memcmp(a, b, len) == 0, suite, msg)

#endif // TEST_UTILS_H
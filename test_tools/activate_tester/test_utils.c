#include "test_utils.h"
#include <sys/time.h>

size_t g_tests_run = 0;
size_t g_tests_passed = 0;
size_t g_tests_failed = 0;

void print_header(const char *title) {
    printf("\n");
    printf("============================================================\n");
    printf("  %s\n", title);
    printf("============================================================\n");
}

void print_section(const char *title) {
    printf("\n--- %s ---\n", title);
}

void test_init(test_suite_t *suite, const char *name) {
    suite->name = name;
    suite->cases = NULL;
    suite->count = 0;
    suite->capacity = 0;
}

void test_add_case(test_suite_t *suite, const char *name, test_result_t result, const char *msg) {
    if (suite->count >= suite->capacity) {
        suite->capacity = suite->capacity == 0 ? 8 : suite->capacity * 2;
        suite->cases = realloc(suite->cases, suite->capacity * sizeof(test_case_t));
    }
    suite->cases[suite->count].name = name;
    suite->cases[suite->count].result = result;
    suite->cases[suite->count].message = msg;
    suite->count++;
}

void test_print_results(test_suite_t *suite) {
    printf("\n============================================================\n");
    printf("  Test Suite: %s\n", suite->name);
    printf("============================================================\n");

    size_t passed = 0, failed = 0, skipped = 0;
    for (size_t i = 0; i < suite->count; i++) {
        const char *status;
        switch (suite->cases[i].result) {
            case TEST_PASS: status = COLOR_GREEN "[PASS]" COLOR_RESET; passed++; break;
            case TEST_FAIL: status = COLOR_RED "[FAIL]" COLOR_RESET; failed++; break;
            case TEST_SKIP: status = COLOR_YELLOW "[SKIP]" COLOR_RESET; skipped++; break;
        }
        printf("  %s %s\n", status, suite->cases[i].name);
        if (suite->cases[i].message && suite->cases[i].result == TEST_FAIL) {
            printf("       %s\n", suite->cases[i].message);
        }
    }

    printf("------------------------------------------------------------\n");
    printf("  Results: %zu passed, %zu failed, %zu skipped\n", passed, failed, skipped);
    printf("============================================================\n");
}

void test_summary(void) {
    printf("\n============================================================\n");
    printf("  OVERALL SUMMARY\n");
    printf("============================================================\n");
    printf("  Tests run:    %zu\n", g_tests_run);
    printf("  Tests passed:  " COLOR_GREEN "%zu" COLOR_RESET "\n", g_tests_passed);
    printf("  Tests failed:  " COLOR_RED "%zu" COLOR_RESET "\n", g_tests_failed);
    printf("============================================================\n");

    if (g_tests_failed == 0) {
        printf("\n" COLOR_GREEN "  ALL TESTS PASSED!" COLOR_RESET "\n");
    } else {
        printf("\n" COLOR_RED "  SOME TESTS FAILED!" COLOR_RESET "\n");
    }
}

void hex_dump(const char *prefix, const uint8_t *data, size_t len) {
    printf("%s (%zu bytes):\n", prefix, len);
    for (size_t i = 0; i < len; i++) {
        printf("%02X ", data[i]);
        if ((i + 1) % 16 == 0) printf("\n");
        else if ((i + 1) % 8 == 0) printf("  ");
    }
    if (len % 16 != 0) printf("\n");
}

void timer_start(test_timer_t *t) {
    clock_gettime(CLOCK_MONOTONIC, &t->start);
}

double timer_elapsed_ms(test_timer_t *t) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double ms = (now.tv_sec - t->start.tv_sec) * 1000.0;
    ms += (now.tv_nsec - t->start.tv_nsec) / 1000000.0;
    return ms;
}
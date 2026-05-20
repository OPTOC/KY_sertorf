/*
 * Test Runner - Runs all simulation tests for activate system
 * Use: make test (runs this)
 */

#include "test_utils.h"

extern void run_aes_tests(void);
extern void run_crc_tests(void);
extern void run_activate_proto_tests(void);
extern void run_uart_tests(const char *port, int baud);

extern size_t g_tests_run;
extern size_t g_tests_passed;
extern size_t g_tests_failed;

int main(int argc, char *argv[]) {
    printf("\n");
    printf("============================================================\n");
    printf("  Activate System - Simulation Tests\n");
    printf("============================================================\n");
    printf("  Testing: ESP32 Activation System\n");
    printf("  Features: AES-CTR, CRC-16, UART QC Protocol\n");
    printf("============================================================\n\n");

    // Run all tests
    run_aes_tests();
    run_crc_tests();
    run_activate_proto_tests();
    run_uart_tests(NULL, 115200);

    // Summary
    printf("\n============================================================\n");
    printf("  OVERALL SUMMARY\n");
    printf("============================================================\n");
    printf("  Tests run:    %zu\n", g_tests_run);
    printf("  Tests passed:  %zu\n", g_tests_passed);
    printf("  Tests failed:  %zu\n", g_tests_failed);
    printf("============================================================\n");

    if (g_tests_failed == 0) {
        printf("\n  ALL TESTS PASSED!\n\n");
        return 0;
    } else {
        printf("\n  SOME TESTS FAILED!\n\n");
        return 1;
    }
}
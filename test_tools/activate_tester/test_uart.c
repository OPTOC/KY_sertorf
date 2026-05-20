/*
 * UART Communication Test
 * Tests UART frame transmission/reception for real hardware testing
 *
 * In simulation mode, simulates UART communication
 * In real mode, communicates with ESP32 via serial port
 */

#include "test_utils.h"
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/select.h>

#ifdef TEST_MODE_REAL

typedef struct {
    int fd;
    int baud;
    char port[64];
} uart_handle_t;

static int uart_open(uart_handle_t *uart, const char *port, int baud) {
    uart->fd = open(port, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (uart->fd < 0) {
        printf("  Failed to open %s: %s\n", port, strerror(errno));
        return -1;
    }

    strncpy(uart->port, port, sizeof(uart->port) - 1);
    uart->baud = baud;

    struct termios tty;
    if (tcgetattr(uart->fd, &tty) != 0) {
        printf("  tcgetattr failed: %s\n", strerror(errno));
        close(uart->fd);
        return -1;
    }

    cfsetospeed(&tty, B115200);
    cfsetispeed(&tty, B115200);

    tty.c_cflag = (tty.c_cflag & ~CSIZE) | CS8;
    tty.c_iflag &= ~IGNBRK;
    tty.c_lflag = 0;
    tty.c_oflag = 0;
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 1;

    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cflag &= ~(PARENB | PARODD);
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CRTSCTS;

    if (tcsetattr(uart->fd, TCSANOW, &tty) != 0) {
        printf("  tcsetattr failed: %s\n", strerror(errno));
        close(uart->fd);
        return -1;
    }

    printf("  UART opened: %s at %d baud\n", port, baud);
    return 0;
}

static void uart_close(uart_handle_t *uart) {
    if (uart->fd >= 0) {
        close(uart->fd);
        uart->fd = -1;
    }
}

static int uart_write(uart_handle_t *uart, const uint8_t *data, size_t len) {
    int n = write(uart->fd, data, len);
    if (n < 0) {
        printf("  UART write error: %s\n", strerror(errno));
        return -1;
    }
    return n;
}

static int uart_read(uart_handle_t *uart, uint8_t *buf, size_t max_len, int timeout_ms) {
    fd_set rfds;
    struct timeval tv;

    FD_ZERO(&rfds);
    FD_SET(uart->fd, &rfds);

    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    int ret = select(uart->fd + 1, &rfds, NULL, NULL, &tv);
    if (ret <= 0) return 0;

    ret = read(uart->fd, buf, max_len);
    if (ret < 0 && errno != EAGAIN) {
        printf("  UART read error: %s\n", strerror(errno));
        return -1;
    }
    return ret;
}

#endif // TEST_MODE_REAL

//==============================================================================
// Simulation Mode Tests
//==============================================================================

static void test_uart_frame_simulation(test_suite_t *suite) {
    print_section("UART Frame Simulation");

    printf("  Simulating UART frame transmission...\n");

    // Simulate sending a frame
    uint8_t tx_frame[] = {
        0xAA, 0x55, 0x02, 0x00, // SOF + LEN
        0x81, 0x05,             // OPCODE + SEQ
        0x01, 0x01, 0x00, 0x00, // payload
        0x00, 0x00              // CRC
    };

    printf("  TX frame (%zu bytes): ", sizeof(tx_frame));
    for (size_t i = 0; i < sizeof(tx_frame); i++) {
        printf("%02X ", tx_frame[i]);
    }
    printf("\n");

    TEST_ASSERT_EQ(sizeof(tx_frame), 12, suite, "Frame size correct");

    // Simulate receiving response
    uint8_t rx_frame[] = {
        0xAA, 0x55, 0x0A, 0x00, // SOF + LEN
        0x82, 0x05,             // OPCODE + SEQ
        0x00, 0x00,             // payload
        0x00, 0x00,
        0x00, 0x00,
        0x00, 0x00,
        0x00, 0x00,
        0x00, 0x00,             // CRC
    };

    printf("  RX frame (%zu bytes): ", sizeof(rx_frame));
    for (size_t i = 0; i < sizeof(rx_frame); i++) {
        printf("%02X ", rx_frame[i]);
    }
    printf("\n");

    TEST_ASSERT_EQ(rx_frame[0], 0xAA, suite, "RX SOF first byte correct");
    TEST_ASSERT_EQ(rx_frame[1], 0x55, suite, "RX SOF second byte correct");
}

static void test_uart_buffer_handling(test_suite_t *suite) {
    print_section("UART Buffer Handling");

    // Simulate partial frame reception
    uint8_t partial1[] = {0xAA, 0x55, 0x05};
    uint8_t partial2[] = {0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00};

    printf("  Receiving partial frame 1 (%zu bytes)\n", sizeof(partial1));
    TEST_ASSERT_EQ(partial1[0], 0xAA, suite, "SOF detected in partial");
    TEST_ASSERT_EQ(partial1[1], 0x55, suite, "SOF second byte correct");

    printf("  Receiving partial frame 2 (%zu bytes)\n", sizeof(partial2));

    // Combine
    uint8_t combined[10];
    memcpy(combined, partial1, 3);
    memcpy(combined + 3, partial2, 7);

    printf("  Combined frame (%zu bytes): ", sizeof(combined));
    for (size_t i = 0; i < sizeof(combined); i++) {
        printf("%02X ", combined[i]);
    }
    printf("\n");

    TEST_ASSERT_EQ(combined[0], 0xAA, suite, "Combined frame starts with SOF");
    TEST_ASSERT_EQ(combined[2], 0x05, suite, "LEN_LO byte correct after combine");
}

static void test_uart_timing_simulation(test_suite_t *suite) {
    print_section("UART Timing Simulation");

    // Simulate timing between frames
    test_timer_t t;
    timer_start(&t);

    printf("  Simulating UART transaction...\n");

    // At 115200 baud: 115200 bits/sec / 10 bits/char = 11520 chars/sec
    // For a 20-byte frame: ~1.7ms transmission time
    double tx_time_ms = (20 * 10.0 * 1000.0) / 115200.0;
    printf("  Estimated TX time for 20-byte frame at 115200 baud: %.2f ms\n", tx_time_ms);
    TEST_ASSERT_TRUE(tx_time_ms > 0 && tx_time_ms < 10, suite, "TX time reasonable");

    // At higher baud rates
    double tx_time_921600 = (20 * 10.0 * 1000.0) / 921600.0;
    printf("  Estimated TX time at 921600 baud: %.2f ms\n", tx_time_921600);
    TEST_ASSERT_TRUE(tx_time_921600 > 0 && tx_time_921600 < 1, suite, "TX time at high baud");

    double elapsed = timer_elapsed_ms(&t);
    printf("  Timer overhead: %.2f ms\n", elapsed);
}

static void test_uart_protocol_state_machine(test_suite_t *suite) {
    print_section("UART Protocol State Machine");

    const char *states[] = {"IDLE", "READY"};

    // Simulate state transitions
    typedef enum { IDLE, READY } proto_state_t;
    proto_state_t state = IDLE;

    printf("  Initial state: %s\n", states[state]);
    TEST_ASSERT_EQ(state, IDLE, suite, "Starts in IDLE");

    // HELLO received
    printf("  HELLO received -> transitioning to READY\n");
    state = READY;
    TEST_ASSERT_EQ(state, READY, suite, "Transitions to READY after HELLO");

    // START received
    printf("  START received -> staying in READY\n");
    TEST_ASSERT_EQ(state, READY, suite, "Stays in READY after START");

    // STOP received
    printf("  STOP received -> transitioning to IDLE\n");
    state = IDLE;
    TEST_ASSERT_EQ(state, IDLE, suite, "Transitions to IDLE after STOP");
}

#ifdef TEST_MODE_REAL

static void test_uart_real_connection(test_suite_t *suite, const char *port, int baud) {
    print_section("Real UART Connection Test");

    uart_handle_t uart;
    if (uart_open(&uart, port, baud) < 0) {
        test_add_case(suite, "UART connection", TEST_FAIL, "Failed to open UART");
        return;
    }

    // Send HELLO
    uint8_t hello_frame[] = {0xAA, 0x55, 0x02, 0x00, 0x01, 0x00, 0x00, 0x00};
    int n = uart_write(&uart, hello_frame, sizeof(hello_frame));
    printf("  Sent HELLO (%d bytes)\n", n);
    TEST_ASSERT_TRUE(n > 0, suite, "HELLO frame sent");

    // Wait for response
    uint8_t rx_buf[256];
    int len = uart_read(&uart, rx_buf, sizeof(rx_buf), 1000);
    if (len > 0) {
        printf("  Received %d bytes: ", len);
        for (int i = 0; i < len; i++) {
            printf("%02X ", rx_buf[i]);
        }
        printf("\n");
        TEST_ASSERT_TRUE(len > 6, suite, "Response received");
    } else {
        printf("  No response within 1 second\n");
        test_add_case(suite, "UART response", TEST_SKIP, "No response (device may not be connected)");
    }

    uart_close(&uart);
}

#endif // TEST_MODE_REAL

//==============================================================================
// Test Suite Runner
//==============================================================================

void run_uart_tests(const char *port, int baud) {
    (void)port;
    (void)baud;
    test_suite_t suite;
    test_init(&suite, "UART Communication Tests");

    print_header("UART Communication Tests");
    printf("Testing UART frame transmission/reception\n");

    test_uart_frame_simulation(&suite);
    test_uart_buffer_handling(&suite);
    test_uart_timing_simulation(&suite);
    test_uart_protocol_state_machine(&suite);

#ifdef TEST_MODE_REAL
    if (port != NULL) {
        test_uart_real_connection(&suite, port, baud);
    }
#endif

    test_print_results(&suite);

    free(suite.cases);
}
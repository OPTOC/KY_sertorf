# Activate Tester - Interactive Host PC Simulator
# Acts as APP to test ESP32 activation system via UART

CC = gcc
CFLAGS = -Wall -Wextra -O2 -I. -std=c11 -D_GNU_SOURCE
LDFLAGS = -lpthread -lm -lssl -lcrypto

SERIAL_PORT ?= /dev/ttyUSB0
BAUD_RATE ?= 115200

SRC = test_utils.c test_uart.c activate_proto_tester.c aes_test.c crc_test.c test_runner.c

.PHONY: all clean test help

all: activate_tester

activate_tester: main.c test_utils.c
	$(CC) -o $@ main.c test_utils.c $(CFLAGS) $(LDFLAGS)

test_runner: $(SRC)
	$(CC) -o $@ $(SRC) $(CFLAGS) $(LDFLAGS)

test: test_runner
	./test_runner --test-all

clean:
	rm -f activate_tester *.o

help:
	@echo "Usage: make run PORT=/dev/ttyUSB0 BAUD=115200"


# ./activate_tester --port=/dev/ttyUSB1 --baud=115200
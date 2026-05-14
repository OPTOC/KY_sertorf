idf_component_register(
    SRCS
        ch9434.c
        ch9434_spi.c
        ch9434_uart.c
        ch9434_test.c
    INCLUDE_DIRS .
    REQUIRES
        driver
        sal
        system
        esp_rom
)
list(APPEND incs ".")
list(APPEND incs "../components/lib")
list(APPEND incs "../components/system/include")
list(APPEND incs "../components/system/source")
list(APPEND incs "../components/system/source/k_kit")
list(APPEND incs "../components/system/source/shell")
# list(APPEND incs "drivers/data_port/usb-host")
list(APPEND incs "drivers/data_port/ble_spp")
list(APPEND incs "drivers/data_port/socket_inet")
list(APPEND incs "drivers/data_port/espnow")
list(APPEND incs "drivers/activate")
list(APPEND incs "drivers/key_sys")

list(APPEND incs "drivers/sertrf")
list(APPEND incs "drivers/sertrf/protocol")
list(APPEND incs "drivers/sertrf/protocol/mavlinkv2")

if(CONFIG_IDF_TARGET_ESP32S3)
# USB Host
list(APPEND incs "drivers/data_port/usb_host")
    # CDC ACM
list(APPEND incs "drivers/data_port/usb_host/cdc_acm_host/managed_components/espressif__usb_host_cdc_acm/include")
list(APPEND incs "drivers/data_port/usb_host/cdc_acm_host/managed_components/espressif__usb_host_cdc_acm/include/esp_private")
list(APPEND incs "drivers/data_port/usb_host/cdc_acm_host/managed_components/espressif__usb_host_cdc_acm/private_include")
list(APPEND incs "drivers/data_port/usb_host/cdc_acm_host/managed_components/espressif__usb_host_cdc_acm/interface")
    # MSC
list(APPEND incs "drivers/data_port/usb_host/usb_host_msc/include")
list(APPEND incs "drivers/data_port/usb_host/usb_host_msc/include/esp_private")
list(APPEND incs "drivers/data_port/usb_host/usb_host_msc/private_include")

# 外部设备
list(APPEND incs "drivers/extern_device")

endif()

list(APPEND srcs "app_main.c")
list(APPEND srcs "app_info.c")
list(APPEND srcs "ota.c")
list(APPEND srcs "console.c")
list(APPEND srcs "drivers/data_port/sb_data_port.c")
list(APPEND srcs "drivers/data_port/uart/uart_port.c")
list(APPEND srcs "drivers/ws2812_spi/ws2812_spi.c")
list(APPEND srcs "drivers/ws2812_spi/ws2812_spi_shell.c")
list(APPEND srcs "button/button.c")
list(APPEND srcs "button/multi_button.c")
list(APPEND srcs "config/board_config.c")
list(APPEND srcs "config/app_config.c")
list(APPEND srcs "config/app_log.c")
list(APPEND srcs "utils/crc.c")
list(APPEND srcs "utils/sb_aes.c")
list(APPEND srcs "utils/ky_aes.c")
list(APPEND srcs "utils/ky_mac.c")
# 滤波器模块
list(APPEND incs "utils/filter")
list(APPEND srcs "utils/filter/lpf_1st.c")
list(APPEND srcs "utils/filter/lpf_2nd.c")
list(APPEND srcs "utils/filter/filter_shell.c")

list(APPEND srcs "drivers/sertrf/sertrf.c")
list(APPEND srcs "drivers/sertrf/device.c")
list(APPEND srcs "drivers/sertrf/key.c")
list(APPEND srcs "drivers/sertrf/ota_u.c")
list(APPEND srcs "drivers/sertrf/tool.c")
list(APPEND srcs "drivers/sertrf/ring_buffer.c")
list(APPEND srcs "drivers/sertrf/protocol/MSP.c")
list(APPEND srcs "drivers/sertrf/protocol/p_protocol.c")
list(APPEND srcs "drivers/sertrf/protocol/mavlink_control.c")
list(APPEND srcs "drivers/sertrf/protocol/resend_protl.c")
list(APPEND srcs "drivers/sertrf/protocol/stmisp.c")

list(APPEND srcs "drivers/led_strip/led_strip.c")
list(APPEND srcs "drivers/led_strip/led_strip_encoder.c")

list(APPEND srcs "drivers/pin_io/pin_io.c")

list(APPEND srcs "drivers/key_sys/key_sys.c")
list(APPEND srcs "drivers/key_sys/key_sys_shell.c")

list(APPEND srcs "drivers/activate/activate.c")
list(APPEND srcs "drivers/activate/activate_shell.c")
list(APPEND srcs "drivers/activate/activate_key.c")

if(CONFIG_BUILD_BLE)
list(APPEND srcs "drivers/data_port/ble_spp/ble_spp_server.c")
list(APPEND srcs "drivers/data_port/ble_spp/ble_spp_server_shell.c")
endif()

if(CONFIG_BUILD_WIFI)
list(APPEND srcs "drivers/data_port/socket_inet/wifi.c")
list(APPEND srcs "drivers/data_port/socket_inet/wifi_shell.c")
list(APPEND srcs "drivers/data_port/socket_inet/socket_inet.c")
list(APPEND srcs "drivers/data_port/socket_inet/socket_inet_server.c")
list(APPEND srcs "drivers/data_port/socket_inet/socket_inet_server_shell.c")
endif()

if(CONFIG_BUILD_WIFI)
list(APPEND srcs "drivers/data_port/espnow/espnow_onetomany_master.c")
list(APPEND srcs "drivers/data_port/espnow/espnow_onetomany_slave.c")
list(APPEND srcs "drivers/data_port/espnow/espnow_onetomany.c")
list(APPEND srcs "drivers/data_port/espnow/espnow_shell.c")
endif()

if(CONFIG_IDF_TARGET_ESP32S3)
# list(APPEND srcs "drivers/data_port/usb-host/usbport.c")
# list(APPEND srcs "drivers/data_port/usb-host/msc/diskio_usb.c")
# list(APPEND srcs "drivers/data_port/usb-host/msc/msc_host_vfs.c")
# list(APPEND srcs "drivers/data_port/usb-host/msc/msc_host.c")
# list(APPEND srcs "drivers/data_port/usb-host/msc/msc_scsi_bot.c")
# USB Host
list(APPEND srcs "drivers/data_port/usb_host/usb_host.c")
# CDC ACM
list(APPEND srcs "drivers/data_port/usb_host/cdc_acm_host/managed_components/espressif__usb_host_cdc_acm/cdc_acm_host.c")
list(APPEND srcs "drivers/data_port/usb_host/cdc_acm_host/managed_components/espressif__usb_host_cdc_acm/cdc_host_acm_compliant.c")
list(APPEND srcs "drivers/data_port/usb_host/cdc_acm_host/managed_components/espressif__usb_host_cdc_acm/cdc_host_descriptor_parsing.c")
list(APPEND srcs "drivers/data_port/usb_host/cdc_acm_host/managed_components/espressif__usb_host_cdc_acm/cdc_host_ops.c")
# MSC
list(APPEND srcs "drivers/data_port/usb_host/usb_host_msc/src/diskio_usb.c")
list(APPEND srcs "drivers/data_port/usb_host/usb_host_msc/src/msc_host_vfs.c")
list(APPEND srcs "drivers/data_port/usb_host/usb_host_msc/src/msc_host.c")
list(APPEND srcs "drivers/data_port/usb_host/usb_host_msc/src/msc_scsi_bot.c")

# 外部设备
list(APPEND srcs "drivers/extern_device/fz235/fz235.c")
list(APPEND srcs "drivers/extern_device/fz235/fz235_shell.c")

list(APPEND srcs "drivers/extern_device/ads/ads1115.c")
list(APPEND srcs "drivers/extern_device/ads/ads1115_shell.c")

# CH9434 SPI转4路UART
list(APPEND srcs "drivers/extern_device/ch9434/ch9434.c")
list(APPEND srcs "drivers/extern_device/ch9434/ch9434_spi.c")
list(APPEND srcs "drivers/extern_device/ch9434/ch9434_uart.c")
list(APPEND srcs "drivers/extern_device/ch9434/ch9434_test.c")
list(APPEND srcs "drivers/extern_device/ch9434/ch9434_shell.c")

# CH9434 data port
list(APPEND incs "drivers/data_port/ch9434")
list(APPEND srcs "drivers/data_port/ch9434/ch9434_port.c")

# WOTEST 工厂测试模块
list(APPEND incs "drivers/wotest")
list(APPEND incs "drivers/wotest/uart_screen")
list(APPEND srcs "drivers/wotest/wotest.c")
list(APPEND srcs "drivers/wotest/wotest_key.c")
list(APPEND srcs "drivers/wotest/wotest_factory.c")
list(APPEND srcs "drivers/wotest/wotest_shell.c")
list(APPEND srcs "drivers/wotest/volt_curr_converter.c")
list(APPEND srcs "drivers/wotest/uart_screen/uart_screen.c")

endif()

idf_component_register(
    INCLUDE_DIRS ${incs}
    SRCS ${srcs}
    REQUIRES
        driver
        spi_flash
        nvs_flash
        app_update
        esp_wifi
        mbedtls
        bt
        usb
        fatfs
        vfs
        console
        sal
        lib
    )

#if (CONFIG_PRODUCT_ID_EXTESE)

#define _DEFAULT_DEVICE_NAME_BLE "CoreWing WING MINI-BLE"
#define _DEFAULT_DEVICE_NAME_WIFI "CoreWing WING MINI-WiFi"
#define _DEFAULT_DRONE_DATA "MODE1_1.0"

static cfg_app_t const s_cfg_app_default = {

    .version = APP_CONFIG_DATA_VER, // 配置版本，修改源码中此版本的值后， nvs 已同步的数据被恢复到默认值

#if (CONFIG_BUILD_BLE)
    .rf_mode = DATA_BRIDGE_RF_MODE_BLE_WIFI_AP, // 默认蓝牙以及WIFIAP模式
#elif (CONFIG_BUILD_WIFI)
    .rf_mode = DATA_BRIDGE_RF_MODE_WIFI_AP, // 设置数据桥接模式：仅使用 UART <==> WIFI(AP)
#else
    .rf_mode = DATA_BRIDGE_RF_MODE_OFF, // 设置数据桥接模式：关闭所有数据接口
#endif

    .psPassword = "", // 透传密码

    .device_name_ble = _DEFAULT_DEVICE_NAME_BLE, // BLE 设备名

    .drone_data = _DEFAULT_DRONE_DATA, // 由 APP 通过命令设置，表示记录配置

    .wifi_ap_ipv4 = {192, 168, 1, 1},                                   // WIFI AP 模式下的 IP 地址
    .app_config_wifi_para.wifi_ap_ssid = _DEFAULT_DEVICE_NAME_WIFI,             // WIFI AP 模式下的 SSID
    .app_config_wifi_para.wifi_ap_password = "88888888",                        // WIFI AP 模式下的 密码
    .app_config_wifi_para.wifi_sta_ssid = _DEFAULT_DEVICE_NAME_WIFI,            // WIFI STA 模式下的 SSID
    .app_config_wifi_para.wifi_sta_password = "88888888",                       // WIFI STA 模式下的 密码

    .udp_port_passthrough_broadcast = 14550, // udp 透传端口（广播端口） TODO
    .tcp_port_command = 4278,                // tcp 命令端口（本地端口）

    .usb_switch_mode = USB_SWITCH_MODE_BLE_CONNECTED, // USB切换模式
    .armed2close_rf_sw = 0,   // 解锁后自动关闭射频功能的开关，0:关, 1:开
    .product_id = PRODUCT_ID, // 产品 ID
};

#endif

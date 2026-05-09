#include "device.h"
#include "config/board_config.h"
#include "config/app_config.h"
#ifdef CONFIG_SYS_LOG_LEVEL
#undef CONFIG_SYS_LOG_LEVEL
#endif
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_DBG
/**
 * @brief PC OR 手机数据内部接口 
 *
 * @param port 由对应的驱动提供的绑定接口获得的句柄
 * @param type 对应的数据接口类型
 * @retval 0 成功
 */
static uint8_t pc_device_choice_inside(device_t *port, uint8_t type, uint8_t connect);

// 内部全局变量
static uint8_t* rf_flag_off_overall = NULL;  
static device_t *device_inside;

uint8_t device_init(device_t *port)
{
    uint8_t res = DEVICE_OK;
    // 赋值设备
    device_inside = port;
#if UART_ENABLE
    res = uart_init(&port->init_device);
    if(res)
    {
        return DEVICE_UART_ERROR;
    }
#endif
#if BLE_ENABLE
    res = ble_init(&port->init_device);
    if(res)
    {
        return DEVICE_BLE_ERROR;
    }
#endif
#if WIFI_ENABLE
    res = wifi_init(&port->init_device);
    if(res)
    {
        return DEVICE_WIFI_ERROR;
    }
#endif
#if USB_ENABLE
    res = usb_init(&port->init_device);
    if(res)
    {
        return DEVICE_USB_ERROR;
    }
#endif 
    //默认选择串口
    // res = embedded_device_choice(port, DATA_PORT_TYPE_UART);
    res = embedded_device_choice(port, DATA_PORT_TYPE_UART);
    if(res == DEVICE_EMBEDDED_ERROR)
    {
        SYS_LOG_ERR("embedded device choice error");
    }
    //默认BLE模式
    res = pc_device_choice_inside(port, DATA_PORT_TYPE_BLE_VAL, DISCONNECT);
    if(res == DEVICE_PC_ERROR)
    {
        SYS_LOG_ERR("pc device choice error");
    }

    res = app_device_choice(port, DATA_PORT_TYPE_BLE_CMD);
    if(res == DEVICE_EMBEDDED_ERROR)
    {
        SYS_LOG_ERR("app device choice error");
    }
    SYS_LOG_DBG("device init success");
    // 赋值全局变量 RF开关
    rf_flag_off_overall = &port->rf_flag_off;

    if(device_port_start(port))
    {
        SYS_LOG_WRN("device port start error");
        return 1;
    }

    return DEVICE_OK;
}
int device_port_start(device_t *port)
{
#if UART_ENABLE
    if(port->init_device.uart_port == NULL)
    {
        SYS_LOG_WRN("uart init error");
        return 1;
    }
    if(sb_data_port_start(port->init_device.uart_port))
    {
        SYS_LOG_WRN("uart start error");
        return 1;
    }
    os_thread_sleep(500);
#endif
#if BLE_ENABLE
    if(port->init_device.ble_spp_server_cmd == NULL || port->init_device.ble_spp_server_val == NULL)
    {
        SYS_LOG_WRN("ble init error");
        return 1;
    }
    if(sb_data_port_start(port->init_device.ble_spp_server_cmd))
    {
        SYS_LOG_WRN("ble cmd start error");
        return 1;
    }
    if(sb_data_port_start(port->init_device.ble_spp_server_val))
    {
        SYS_LOG_WRN("ble val start error");
        return 1;
    }
    os_thread_sleep(500);
#endif
#if WIFI_ENABLE
    if (port->init_device.wifi_tcp)
    {
        sb_data_port_start(port->init_device.wifi_tcp);
    }
    if (port->init_device.wifi_udp)
    {
        sb_data_port_start(port->init_device.wifi_udp);
    }
    
    wifi_mode_switch(&port->init_device);
    os_thread_sleep(500);
#endif
#if USB_ENABLE
    if (port->init_device.usb_port)
    {
        sb_data_port_start(port->init_device.usb_port);
    }
    os_thread_sleep(500);
#endif
    return DEVICE_OK;
}
void device_set_vendor_data(device_t *port,uint8_t* mac_address)
{
    uint16_t checkDigit = 0;
    fmav_crc_init(&checkDigit);
    if(g_cfg_board->hardware_version || g_cfg_board->software_version || g_cfg_board->product_identification || g_cfg_board->equipment_manufacturer){
        port->vendor_data.broadcast_header = BROADCAST_HEADER;
        port->vendor_data.hardware_version = g_cfg_board->hardware_version;
        port->vendor_data.software_version = g_cfg_board->software_version;
        port->vendor_data.product_identification = g_cfg_board->product_identification;
        port->vendor_data.equipment_manufacturer = g_cfg_board->equipment_manufacturer;
        
    } else {
        port->vendor_data.broadcast_header = BROADCAST_HEADER;
        port->vendor_data.hardware_version = HARDWARE_VERSION;
        port->vendor_data.software_version = SOFTWARE_VERSION;
        port->vendor_data.product_identification = PRODUCT_IDENTIFICATION;
        port->vendor_data.equipment_manufacturer = EQUIPMENT_MANUFACTURER;
    }
    

    port->vendor_data.mac_address0= mac_address[0];
    port->vendor_data.mac_address1= mac_address[1];
    port->vendor_data.mac_address2= mac_address[2];
    port->vendor_data.mac_address3= mac_address[3];
    port->vendor_data.mac_address4= mac_address[4];
    port->vendor_data.mac_address5= mac_address[5];
    checkDigit = fmav_crc_calculate((uint8_t *)&port->vendor_data, sizeof(vendorDataStructure) - sizeof(uint16_t));
    
    port->vendor_data.fullManufacturerDataVerification_0 = (uint8_t)(checkDigit & 0xFF);
    port->vendor_data.fullManufacturerDataVerification_1 = (uint8_t)((checkDigit >> 8) & 0xFF);
}
uint8_t uart_init(init_device_t *port)
{
    // port->uart_port = sb_uart_port_bind(g_cfg_board->uart_fc.id, g_cfg_board->uart_fc.br, g_cfg_board->uart_fc.pin_txd.pin, g_cfg_board->uart_fc.pin_rxd.pin, g_cfg_board->uart_fc.irq_prior, 1024, 0, NULL);
    port->uart_port = sb_uart_port_bind(g_cfg_board->uart_fc.id, g_cfg_board->uart_fc.br, g_cfg_board->uart_fc.pin_txd.pin, g_cfg_board->uart_fc.pin_rxd.pin, g_cfg_board->uart_fc.irq_prior, 2048, 0, NULL);

    // if(port->uart_port == NULL)
    // {
    //     SYS_LOG_WRN("uart init error");
    //     return 1;
    // }
    // if(sb_data_port_start(port->uart_port))
    // {
    //     SYS_LOG_WRN("uart start error");
    //     return 1;
    // }
    return DEVICE_OK;
}
/******************************BLE相关开始***************************************/
#if BLE_ENABLE
static void ble_server_connect_handler(ble_server_status_t status)
{
    if(rf_flag_off_overall != NULL && *rf_flag_off_overall == 0){
        // 处理连接状态，例如：
        if (status == BLE_SERVER_STATUS_CONNECTED) {
            uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_BLE_VAL, CONNECT_BLE);
            if(res == DEVICE_PC_ERROR){
            }
            device_wifi_stop();
            device_inside->ble_one_connect_flag = 1;
            SYS_LOG_DBG("ble Connected");
        } else if(status == BLE_SERVER_STATUS_DISCONNECTED && (device_inside->wifi_flag_off || !WIFI_ENABLE)) {
            uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_BLE_VAL, DISCONNECT);
            if(res == DEVICE_PC_ERROR){
            }
            device_wifi_start();
            SYS_LOG_DBG("ble dis Connected");
            device_inside->ble_recv_connect_flag = 0;
            // disconnected / other
        } else {
            uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_BLE_VAL, DISCONNECT);
            if(res == DEVICE_PC_ERROR){
            }
            device_inside->ble_recv_connect_flag = 0;
            SYS_LOG_DBG("ble stop");
        }
    }
    
}
static void _sb_manufacturer_encode(uint8_t manufacturer_data[20])
{
    memset(manufacturer_data, 0, 20);
    memcpy(manufacturer_data, &device_inside->vendor_data, sizeof(vendorDataStructure));
}
uint8_t ble_init(init_device_t *port)
{
    static char ble_name_with_count[48] = {0};
#if BLE_NAME_DEBUG_COUNT
    snprintf(ble_name_with_count, sizeof(ble_name_with_count), "%s%u",
             g_cfg_app->device_name_ble, app_cfg_get_boot_count());
#else
    memcpy(ble_name_with_count, g_cfg_app->device_name_ble, sizeof(g_cfg_app->device_name_ble));
#endif
    ble_server_init_t ble_init_param = {
        .device_name = ble_name_with_count,                      // 设备名（追加启动次数）
        .manufacturer_data = _sb_manufacturer_encode, // 回调函数，生成 manufacturer[20] 设置厂商数据
        .connect_cb = ble_server_connect_handler,                           // 回调函数， NULL 值可用
    };
    //初始化参数
    sb_ble_server_port_init(&ble_init_param);

    port->ble_spp_server_cmd = ble_server_port_bind_cmd(0x2000, NULL);
    port->ble_spp_server_val = ble_server_port_bind_val(0x400, NULL);

    // if(port->ble_spp_server_cmd == NULL || port->ble_spp_server_val == NULL)
    // {
    //     SYS_LOG_WRN("ble init error");
    //     return 1;
    // }
    // if(sb_data_port_start(port->ble_spp_server_cmd))
    // {
    //     SYS_LOG_WRN("ble cmd start error");
    //     return 1;
    // }
    // if(sb_data_port_start(port->ble_spp_server_val))
    // {
    //     SYS_LOG_WRN("ble val start error");
    //     return 1;
    // }

    return DEVICE_OK;
}
void device_ble_start(void)
{
    if(device_inside->ble_flag_off == 0)
        return;
    device_inside->ble_flag_off = 0;
    sb_data_port_start(device_inside->init_device.ble_spp_server_cmd);
    sb_data_port_start(device_inside->init_device.ble_spp_server_val);
}
void device_ble_stop(void)
{
    if(device_inside->ble_flag_off == 1)
        return;
    device_inside->ble_flag_off = 1;
    sb_data_port_stop(device_inside->init_device.ble_spp_server_cmd);
    sb_data_port_stop(device_inside->init_device.ble_spp_server_val);
}
#endif
/******************************BLE相关结束***************************************/
/******************************WIFI相关开始***************************************/
#if WIFI_ENABLE
static void wifi_event_handler(bool is_connect, sb_data_port_t *port)
{
    //实现自动切换发送对象
    if(is_connect){
        uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_WIFI_TCP, CONNECT_WIFI_TCP);
        if(res == DEVICE_PC_ERROR)
        {
            SYS_LOG_ERR("wifi pc device choice error");
        }
        SYS_LOG_DBG("wifi tcp connect");
    }else if(device_inside->ble_flag_off || !BLE_ENABLE){
        uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_WIFI_UDP, CONNECT_WIFI_UDP);
        if(res == DEVICE_PC_ERROR)
        {
            SYS_LOG_ERR("wifi pc device choice error");
        }
        SYS_LOG_DBG("wifi tcp disconnect");
    }
}
static void wifi_ap_connect_handler(wifi_ap_connect_status_t status, uint8_t connect_cnt)
{
    if(rf_flag_off_overall != NULL && *rf_flag_off_overall == 0)
    {
        SYS_LOG_DBG("wifi ap connect status %d %d", (int)status, (int)connect_cnt);
        //实现自动切换发送对象
        if((connect_cnt == 1 && status == WIFI_AP_CONNECT_GOT_STA)){
            uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_WIFI_UDP, CONNECT_WIFI_UDP);
            if(res == DEVICE_PC_ERROR)
            {
                SYS_LOG_ERR("wifi pc device choice error");
            }
            device_ble_stop();
            SYS_LOG_DBG("wifi connect");
        }else if(device_inside->ble_flag_off || !BLE_ENABLE){
            uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_WIFI_UDP, DISCONNECT);
            if(res == DEVICE_PC_ERROR)
            {
                SYS_LOG_ERR("wifi pc device choice error");
            }
            device_ble_start();
            SYS_LOG_DBG("wifi disconnect");
        }
    }
}
static void wifi_sta_connect_handler(wifi_sta_connect_status_t status, uint8_t ip_v4[4])
{
    if(rf_flag_off_overall != NULL && *rf_flag_off_overall == 0)
    {
        SYS_LOG_WRN("wifi sta connect status %d", (int)status);
        //实现自动切换发送对象
        if(status == WIFI_STA_CONNECT_GOT_IP){
            uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_WIFI_UDP, CONNECT_WIFI_UDP);
            if(res == DEVICE_PC_ERROR)
            {
                SYS_LOG_ERR("wifi pc device choice error");
            }
            device_ble_stop();
            SYS_LOG_DBG("wifi connect");
        }else if(device_inside->ble_flag_off || !BLE_ENABLE){
            uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_WIFI_UDP, DISCONNECT);
            if(res == DEVICE_PC_ERROR)
            {
                SYS_LOG_ERR("wifi pc device choice error");
            }
            device_ble_start();
            SYS_LOG_DBG("wifi disconnect");
        }
    }
}
uint8_t wifi_init(init_device_t *port)
{
        /* 初始化 WIFI */
    wifi_init_t init_struct = {
        .ap = {
            .ssid = {0},   
            .password = {0}, /**< Password of soft-AP. */
            .ip_v4 = {0},
            .gw_v4 = {0},
            .mask_v4 = {255, 255, 255, 0},
            .max_connection = 1, // 最大允许连接个数为 
            .connect_cb = wifi_ap_connect_handler,
        },
        .sta = {
            .ssid = {0},
            .password = {0},
            .connect_cb = wifi_sta_connect_handler,
        },
    };
    //设置wifi参数
    memcpy(&init_struct.ap.ssid, g_cfg_app->app_config_wifi_para.wifi_ap_ssid, 32);
    memcpy(&init_struct.ap.password, g_cfg_app->app_config_wifi_para.wifi_ap_password, 64);
    memcpy(&init_struct.ap.ip_v4, g_cfg_app->wifi_ap_ipv4, 4);
    memcpy(&init_struct.ap.gw_v4, g_cfg_app->wifi_ap_ipv4, 4);

    memcpy(&init_struct.sta.ssid, g_cfg_app->app_config_wifi_para.wifi_sta_ssid, 32);
    memcpy(&init_struct.sta.password, g_cfg_app->app_config_wifi_para.wifi_sta_password, 64);
    

    wifi_netif_init(&init_struct);

    wifi_set_mode(WIFI_NETIF_MODE_AP);
    // wifi_set_mode(WIFI_NETIF_MODE_STA);

    // 初始化socket
    socket_inet_init();

    port->tcp_listen = socket_inet_server_listen_tcp(g_cfg_app->tcp_port_command, 2, wifi_event_handler);

    socket_server_bind_t bind_param = {
        .rx_buf_size = 0x1000,
        .rx_event = NULL,
        .rx_resume_work = NULL,
    };

    port->wifi_tcp = socket_inet_server_bind_tcp(port->tcp_listen, &bind_param);

    port->wifi_udp = socket_inet_server_bind_udp(g_cfg_app->udp_port_passthrough_broadcast, &bind_param);


    // wifi_start();
    return DEVICE_OK;
}
void wifi_mode_switch(init_device_t *port)
{
    static init_device_t* port_lat = NULL;
    // static uint8_t wifi_mode_flag = 0; 
    if(port_lat == NULL && port != NULL)
    {
        port_lat = port;
        // port_lat->wifi_mode = WIFI_NETIF_MODE_AP;
        // return;
    }

    switch(g_cfg_app->rf_mode)
    {
        case DATA_BRIDGE_RF_MODE_BLE_WIFI_STA:
            wifi_set_mode(WIFI_NETIF_MODE_STA);
            port_lat->wifi_mode = WIFI_NETIF_MODE_STA;
            SYS_LOG_DBG("wifi mode switch to sta");
            break;
        case DATA_BRIDGE_RF_MODE_OFF:
            SYS_LOG_DBG("wifi mode switch to off");
            port_lat->wifi_mode = RC_OFF_NONE;
            rf_stop(device_inside);
            break;
        case DATA_BRIDGE_RF_MODE_BLE_WIFI_AP:
            rf_start(device_inside);
            wifi_set_mode(WIFI_NETIF_MODE_AP);
            port_lat->wifi_mode = WIFI_NETIF_MODE_AP;
            SYS_LOG_DBG("wifi mode switch to ap");
            break;
        default:
            break;
    }
    wifi_start();
}
void device_wifi_start(void)
{
    if(device_inside->wifi_flag_off == 0)
        return;
    device_inside->wifi_flag_off = 0;
    sb_data_port_start(device_inside->init_device.wifi_tcp);
    sb_data_port_start(device_inside->init_device.wifi_udp);
}
void device_wifi_stop(void)
{
    if(device_inside->wifi_flag_off == 1)
        return;
    device_inside->wifi_flag_off = 1;
    sb_data_port_stop(device_inside->init_device.wifi_tcp);
    sb_data_port_stop(device_inside->init_device.wifi_udp);
}
#endif
/******************************WIFI相关结束**************************************/
/******************************USB相关开始***************************************/
uint8_t usb_init(init_device_t *port)
{
#if USB_ENABLE
    usb_host_init(&port->usb_dev);
    port->usb_port = usbport_bind(NULL);

    // if (port->usb_port)
    // {
    //     sb_data_port_start(port->usb_port);
    // }
#endif
    return DEVICE_OK;
}
/******************************USB相关结束***************************************/
/******************************功能性函数开始***************************************/
void rf_start(device_t *port)
{
    if(port->rf_flag_off == 0)
        return;
    port->rf_flag_off = 0;
    sb_data_port_start(port->init_device.wifi_tcp);
    sb_data_port_start(port->init_device.wifi_udp);
    sb_data_port_start(port->init_device.ble_spp_server_cmd);
    sb_data_port_start(port->init_device.ble_spp_server_val);
    uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_BLE_VAL, DISCONNECT);
    if(res == DEVICE_PC_ERROR){
    }
}

void rf_stop(device_t *port)
{
    if(port->rf_flag_off == 1)
        return;
    port->rf_flag_off = 1;
    uint8_t res = pc_device_choice_inside(NULL, DATA_PORT_TYPE_RF_OFF, CONNECT_RF_OFF);
    if(res == DEVICE_PC_ERROR){
    }
    sb_data_port_stop(port->init_device.wifi_tcp);
    sb_data_port_stop(port->init_device.wifi_udp);
    sb_data_port_stop(port->init_device.ble_spp_server_cmd);
    sb_data_port_stop(port->init_device.ble_spp_server_val);
}

uint8_t embedded_device_choice(device_t *port, uint8_t type)
{
    // 端口初始化过，直接跳过
    if(port->embedded_device_type == type)
        return DEVICE_OK;
    //端口与PC一致
    if((port->pc_device_type == type || port->app_device_type == type) && type != DATA_PORT_TYPE_NONE)
    {
        SYS_LOG_WRN("pc Port consistency");
        return DEVICE_WRN_EMBEDDED_TYPE;
    }
    
    port->embedded_device_type = type;
    switch (port->embedded_device_type)
    {
        case DATA_PORT_TYPE_NONE:
            port->embedded_device = NULL;
            break;
        case DATA_PORT_TYPE_UART:
            port->embedded_device = port->init_device.uart_port;
            break;
        case DATA_PORT_TYPE_WIFI_TCP:
            port->embedded_device = port->init_device.wifi_tcp;
            break;
        case DATA_PORT_TYPE_WIFI_UDP:
            port->embedded_device = port->init_device.wifi_udp;
            break;
        case DATA_PORT_TYPE_BLE_CMD:
            port->embedded_device = port->init_device.ble_spp_server_cmd;
            break;
        case DATA_PORT_TYPE_BLE_VAL:
            port->embedded_device = port->init_device.ble_spp_server_val;
            break;
        case DATA_PORT_TYPE_USB:
            port->embedded_device = port->init_device.usb_port;
            break;
        default:
            break;
    }

    if(port->embedded_device == NULL && type != DATA_PORT_TYPE_NONE)
    {
        SYS_LOG_WRN("embedded device choice error");
        return DEVICE_EMBEDDED_ERROR;
    }

    return DEVICE_OK;
}

int embedded_device_read(device_t *port, void *buffer, uint32_t length, uint32_t timeout)
{
    if(port->embedded_device == NULL)
        return -1;

    return sb_data_port_read(port->embedded_device, buffer, length, timeout);
}

int embedded_device_write(device_t *port, void *buffer, uint32_t length)
{
    if(port->embedded_device == NULL)
        return -1;
        
    return sb_data_port_write(port->embedded_device, buffer, length, 0);
}
uint32_t embedded_device_get_rx_length(device_t *port)
{
    if(port->embedded_device == NULL)
        return 0;

    return sb_data_port_get_rx_length(port->embedded_device);
}

static uint8_t pc_device_choice_inside(device_t *port, uint8_t type, uint8_t connect)
{
    static device_t* port_device_inside = NULL;
    if(port != NULL && port_device_inside == NULL){
        SYS_LOG_DBG("pc_device_choice_inside");
        pc_device_choice(port, type);
        port_device_inside = port;
        port_device_inside->connect_pc = connect;
    }else  if(port == NULL && port_device_inside != NULL && (port_device_inside->pc_device_type == type || connect != DISCONNECT || port_device_inside->pc_device_type == DATA_PORT_TYPE_RF_OFF)){
        pc_device_choice(port_device_inside, type);
        port_device_inside->connect_pc = connect;
    }
    return DEVICE_OK;
}
uint8_t pc_device_choice(device_t *port, uint8_t type)
{
    // 端口初始化过，直接跳过
    if(port->pc_device_type == type)
        return DEVICE_OK;
    //端口与embedded一致
    if((port->embedded_device_type == type || port->app_device_type == type) && type != DATA_PORT_TYPE_NONE)
    {
        SYS_LOG_WRN("embedded Port consistency");
        return DEVICE_WRN_PC_TYPE;
    }
    
    port->pc_device_type = type;
    switch (port->pc_device_type)
    {
        case DATA_PORT_TYPE_NONE:
            port->pc_device = NULL;
            break;
        case DATA_PORT_TYPE_UART:
            port->pc_device = port->init_device.uart_port;
            break;
        case DATA_PORT_TYPE_WIFI_TCP:
            port->pc_device = port->init_device.wifi_tcp;
            break;
        case DATA_PORT_TYPE_WIFI_UDP:
            port->pc_device = port->init_device.wifi_udp;
            break;
        case DATA_PORT_TYPE_BLE_CMD:
            port->pc_device = port->init_device.ble_spp_server_cmd;
            break;
        case DATA_PORT_TYPE_BLE_VAL:
            port->pc_device = port->init_device.ble_spp_server_val;
            break;
        case DATA_PORT_TYPE_USB:
            port->pc_device = port->init_device.usb_port;
            break;
        default:
            break;
    }

    if(port->pc_device == NULL && type != DATA_PORT_TYPE_NONE)
    {
        SYS_LOG_WRN("pc device choice error");
        return DEVICE_PC_ERROR;
    }

    return DEVICE_OK;
}
int pc_device_read(device_t *port, void *buffer, uint32_t length)
{
    if (port->pc_device == NULL)
        return -1;
    //判断是否开启射频
    if(port->rf_flag_off && port->pc_device_type > 1)
        return -2;

    return sb_data_port_read(port->pc_device, buffer, length, 0);
}

int pc_device_write(device_t *port, void *buffer, uint32_t length)
{
    if(port->pc_device == NULL)
        return -1;
    //判断是否开启射频   //为华为设备做的特殊处理
    if((port->rf_flag_off && port->pc_device_type > 1) || (port->ble_recv_connect_flag == 0 && port->pc_device_type == DATA_PORT_TYPE_BLE_VAL))
        return -2;
    
    if(port->connect_pc)
        return sb_data_port_write(port->pc_device, buffer, length, 0);
    
    return 0;
}
uint32_t pc_device_get_rx_length(device_t *port)
{
    if(port->pc_device == NULL)
        return 0;
    //判断是否开启射频
    if(port->rf_flag_off && port->pc_device_type > 1)
        return 0;
    return sb_data_port_get_rx_length(port->pc_device);
}

uint8_t app_device_choice(device_t *port, uint8_t type)
{
    // 端口初始化过，直接跳过
    if(port->app_device_type == type)
        return DEVICE_OK;
    //端口与PC一致
    if((port->pc_device_type == type || port->embedded_device_type == type) && type != DATA_PORT_TYPE_NONE)
    {
        SYS_LOG_WRN("pc Port consistency");
        return DEVICE_WRN_EMBEDDED_TYPE;
    }
    
    port->app_device_type = type;
    switch (port->app_device_type)
    {
        case DATA_PORT_TYPE_NONE:
            port->app_device = NULL;
            break;
        case DATA_PORT_TYPE_UART:
            port->app_device = port->init_device.uart_port;
            break;
        case DATA_PORT_TYPE_WIFI_TCP:
            port->app_device = port->init_device.wifi_tcp;
            break;
        case DATA_PORT_TYPE_WIFI_UDP:
            port->app_device = port->init_device.wifi_udp;
            break;
        case DATA_PORT_TYPE_BLE_CMD:
            port->app_device = port->init_device.ble_spp_server_cmd;
            break;
        case DATA_PORT_TYPE_BLE_VAL:
            port->app_device = port->init_device.ble_spp_server_val;
            break;
        case DATA_PORT_TYPE_USB:
            port->app_device = port->init_device.usb_port;
            break;
        default:
            break;
    }

    if(port->app_device == NULL && type != DATA_PORT_TYPE_NONE)
    {
        SYS_LOG_WRN("embedded device choice error");
        return DEVICE_EMBEDDED_ERROR;
    }

    return DEVICE_OK;
}
int app_device_read(device_t *port, void *buffer, uint32_t length, uint32_t timeout)
{
    if(port->app_device == NULL)
        return -1;
    
    //判断是否开启射频
    if((port->rf_flag_off || port->ble_flag_off) && port->app_device_type > 1)
        return -2;

    return sb_data_port_read(port->app_device, buffer, length, timeout);
}

int app_device_write(device_t *port, void *buffer, uint32_t length)
{
    if(port->app_device == NULL)
        return -1;

    //判断是否开启射频
    if((port->rf_flag_off || port->ble_flag_off) && port->app_device_type > 1)
        return -2;

    return sb_data_port_write(port->app_device, buffer, length, 0);
}
uint32_t app_device_get_rx_length(device_t *port)
{
    if(port->app_device == NULL)
        return 0;

    //判断是否开启射频
    if((port->rf_flag_off || port->ble_flag_off) && port->app_device_type > 1)
        return -2;

    return sb_data_port_get_rx_length(port->app_device);
}
/******************************功能性函数结束***************************************/

#if !UART_ENABLE
#endif

#if !BLE_ENABLE
static void ble_server_connect_handler(ble_server_status_t status){}
static void _sb_manufacturer_encode(uint8_t manufacturer_data[20]){}
uint8_t ble_init(init_device_t *port){return DEVICE_OK;}
void device_ble_start(void){}
void device_ble_stop(void){}
#endif

#if !WIFI_ENABLE
static void wifi_event_handler(bool is_connect, sb_data_port_t *port){}
static void wifi_ap_connect_handler(wifi_ap_connect_status_t status, uint8_t connect_cnt){}
static void wifi_sta_connect_handler(wifi_sta_connect_status_t status, uint8_t ip_v4[4]){}
uint8_t wifi_init(init_device_t *port){return DEVICE_OK;}
void wifi_mode_switch(init_device_t *port){}
void device_wifi_start(void){}
void device_wifi_stop(void){}
#endif

#if !USB_ENABLE

#endif
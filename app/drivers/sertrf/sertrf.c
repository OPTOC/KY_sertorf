#include "sertrf.h"
#include "driver/uart.h"
#include "hal/uart_ll.h"

//设置日志打印类型
#ifdef CONFIG_SYS_LOG_LEVEL
#undef CONFIG_SYS_LOG_LEVEL
#endif
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF

#ifdef SYS_LOG_DOMAIN
#undef SYS_LOG_DOMAIN
#endif
#define SYS_LOG_DOMAIN "Seryrf"

sertrf_t sertrf = {0};

static void upgrade_timeout_recover(uint8_t is_ota);
int app_send_device_status(uint8_t status);
#if (CONFIG_IDF_TARGET_ESP32S3)
// S3 板：根据 sertrf.fc_protocol_status 设置 4 颗电源灯颜色和闪烁
// 被 task_thread 2 秒一次循环调用，也被 OTA/DFU 进入路径立即调用（不等 2 秒）
static void sertrf_apply_protocol_color_s3(void);
#endif

void sertrf_init(void)
{
    uint8_t res = 0;
    // 获取加密后的efuse MAC 地址
    app_cfg_inc_boot_count(); // 启动次数+1
    if(!esp_efuse_mac_get_default_id(sertrf.efuse_mac))
    {
        ky_aes_ctr_encrypt(sertrf.efuse_mac, 6, sertrf.efuse_mac_encrypt, NULL);
    }
    // 将mac绑定到产商数据中
    device_set_vendor_data(&sertrf.device, sertrf.efuse_mac);
    res = device_init(&sertrf.device);
    if(res)
    {
        SYS_LOG_WRN("device init error");
    }
    // 打开SYS_LOG打印
    app_cfg_set_sys_log(true);
    // 协议初始化
    Protocol_init(PORT_LINUX_SBDATA, &sertrf.device.embedded_device);
    //RGB灯
    rgb_led_word_start();
    //按键初始化
    // button_work_init();
    sertrf_key_init();
    // 协议初始化
    sertrf.resend_read_mutex = xSemaphoreCreateMutex();
    resend_init(&sertrf.resend_device, resend_send, resend_recv, resend_get_length,resend_user_parse);
    // stmisp协议初始化
    stmisp_init(&sertrf.stmisp_device,stmisp_send,stmisp_recv,stmisp_get_length);
    
    //OAT信息获取
    get_partition_status(&sertrf.otau);

    //获取飞控代码地址
    sertrf.fc_address = parse_hex_or_dec(FC_ADDRESS);

    //初始化环形buff
    rb_init(&sertrf.data_handle_buffer, DATA_HANDLE_BUFFER_SIZE, sizeof(uint8_t));

    // 判断飞控是否进入 飞控固件强刷模式
    sertrf.force_update = key_get_status();

    //线程启动
    sertrf_start();
    
    SYS_LOG_INF("sertrf init ok");
}
void sertrf_start(void)
{
    os_thread_create(&sertrf.embedded_thread,
                     "embedded_thread",
                     embedded_thread,
                     NULL,
                     4096 * 2,
                     3);
    os_thread_create(&sertrf.pc_thread,
                     "pc_thread",
                     pc_thread,
                     NULL,
                     4096 * 2,
                     3);
    os_thread_create(&sertrf.app_thread,
                     "app_thread",
                     app_thread,
                     NULL,
                     4096 * 2,
                     3);
    os_thread_create(&sertrf.task_thread,
                     "task_thread",
                     task_thread,
                     NULL,
                     4096 * 2,
                     3);
    os_thread_create(&sertrf.data_handle_thread,
                     "data_handle_thread",
                     data_handle_thread,
                     NULL,
                     4096 * 2,
                     4);
}
void sertrf_rf_switch(uint8_t on)
{
    switch(on)
    {
        case 1:
            rf_start(&sertrf.device);
            break;
        case 0:
            rf_stop(&sertrf.device);
            break;
    }
}
//因为 串口
void embedded_thread(void* arg)
{
    while(true)
    {
        // 升级/强刷期间 embedded 端口可能正在被切换或已被 stop(pipe 句柄随时失效),
        // 这里不再访问 embedded 端口,避免与 app_thread 切换 USB 的动作产生跨线程竞态
        // (表现为 k_pipe_get_valid_size pipe_handle invalid 警告)。
        // 数据通路由 OTA/DFU/ISP 路径自行接管。
        if(sertrf.firmware_update_flag || sertrf.force_update || sertrf.otau.flag)
        {
            os_thread_sleep(1);
            continue;
        }

        uint32_t embedded_size = embedded_device_get_rx_length(&sertrf.device);
        if(embedded_size > 0)
        {
            uint8_t *data = malloc(embedded_size);
            if (!data) {
                embedded_device_read(&sertrf.device, NULL, embedded_size, 0);
            } else {
                embedded_device_read(&sertrf.device, data, embedded_size, 0);
                Protocol_buf_decode(data, embedded_size);
                extern protocol_t protocol;
                if(1 || !protocol.module_msp_response_flag) {
                    pc_device_write(&sertrf.device, data, embedded_size);
                }
                protocol.module_msp_response_flag = 0;
                free(data);
            }
        }
#if USB_ENABLE
        usb_switch_mode_e mode = app_cfg_get_usb_switch_mode();
        if (mode == USB_SWITCH_MODE_APP_CTRL) {
            // 模式1：默认保持串口，仅在收到 RESEND_CMD_FC_USB_ON 时才切 USB(BLE断开时回 UART)
            if (sertrf.device.connect_pc != CONNECT_BLE && sertrf.device.embedded_device_type != DATA_PORT_TYPE_UART) {
                sb_data_port_start(sertrf.device.init_device.uart_port);
                embedded_device_choice(&sertrf.device, DATA_PORT_TYPE_UART);
                set_protocol_type(PROTOCOL_IDLE);
                usb_switch_off();
            }
        } else if (mode == USB_SWITCH_MODE_5S_NO_DATA) {
            // 模式2：BLE 连接后,若飞控协议未识别则切 USB 让 APP 接管
            extern protocol_t protocol;
            if (sertrf.device.connect_pc == CONNECT_BLE) {
                if (sertrf.device.embedded_device_type == DATA_PORT_TYPE_UART
                    && protocol.pro_type == PROTOCOL_IDLE) {
                    // 协议未识别,切 USB 让 APP 通过 USB 直连飞控
                    usb_switch_on();
                    sb_data_port_stop(sertrf.device.init_device.uart_port);
                    embedded_device_choice(&sertrf.device, DATA_PORT_TYPE_USB);
                    set_protocol_type(PROTOCOL_IDLE);
                }
            } else if (sertrf.device.embedded_device_type != DATA_PORT_TYPE_UART) {
                // BLE 断开,回 UART
                sb_data_port_start(sertrf.device.init_device.uart_port);
                embedded_device_choice(&sertrf.device, DATA_PORT_TYPE_UART);
                set_protocol_type(PROTOCOL_IDLE);
                usb_switch_off();
            }
        } else {
            // 模式3(默认):BLE 一连上就切 USB,断开回 UART
            if(sertrf.device.connect_pc == CONNECT_BLE && sertrf.device.embedded_device_type != DATA_PORT_TYPE_USB){
                // 开启USB连接
                usb_switch_on();
                // 需要先关闭到UART的连接,否则缓存放会溢出
                sb_data_port_stop(sertrf.device.init_device.uart_port);
                // 切换到USB连接
                uint8_t res = embedded_device_choice(&sertrf.device, DATA_PORT_TYPE_USB);
                // 重新识别协议
                set_protocol_type(PROTOCOL_IDLE);
                if(res != DEVICE_OK){
                    SYS_LOG_WRN("embedded device choice error");
                }
            }else if(sertrf.device.connect_pc != CONNECT_BLE && sertrf.device.embedded_device_type != DATA_PORT_TYPE_UART){
                // 开启串口连接
                sb_data_port_start(sertrf.device.init_device.uart_port);
                // 切换到UART连接
                uint8_t res = embedded_device_choice(&sertrf.device, DATA_PORT_TYPE_UART);
                // 重新识别协议
                set_protocol_type(PROTOCOL_IDLE);
                if(res != DEVICE_OK){
                    SYS_LOG_WRN("embedded device choice error");
                }
                // 断开USB连接
                usb_switch_off();
            }
        }
#endif
        // printf_chill_time(10,1000);
        //需要添加一些延时，否则会卡死，导致看门狗复位
        // vTaskDelay(( TickType_t ) 1000 / configTICK_RATE_HZ);
        os_thread_sleep(1);
    }
}
void pc_thread(void* arg)
{
    static uint32_t last_time = 0;
    while(true)
    {
        uint32_t pc_size = pc_device_get_rx_length(&sertrf.device);

        if(pc_size > 0)
        {
            uint8_t *data = malloc(pc_size);
            if (!data) {
                pc_device_read(&sertrf.device, NULL, pc_size);
            } else {
                pc_device_read(&sertrf.device, data, pc_size);
                if(sertrf.device.ble_one_connect_flag)
                {
                    sertrf.device.ble_recv_connect_flag = 1;
                    for (size_t i = 0; i < pc_size; i++)
                    {
                       SYS_LOG_DBG("%02X", data[i]);
                    }
                    SYS_LOG_DBG("\n");
                    sertrf.device.ble_one_connect_flag = 0;
                }
                else if(!sertrf.firmware_update_flag && !sertrf.force_update && !sertrf.otau.flag)
                {
                    embedded_device_write(&sertrf.device, data, pc_size);
                }
                    
                free(data);
            }
        }

        if(sertrf.device.ble_one_connect_flag)
            last_time = os_get_sys_time();

        if(!sertrf.force_update && !sertrf.firmware_update_flag && !sertrf.otau.flag && ((sertrf.device.connect_pc != CONNECT_BLE && sertrf.device.connect_pc != CONNECT_WIFI_TCP && sertrf.device.connect_pc != CONNECT_WIFI_UDP) || (sertrf.device.ble_one_connect_flag || (os_get_sys_time() - last_time > 2000 && !sertrf.device.ble_one_connect_flag))))
            get_fc_status();
            
        // printf_chill_time(10,1000);
        
        //需要添加一些延时，否则会卡死，导致看门狗复位
        // vTaskDelay(( TickType_t ) 1000 / configTICK_RATE_HZ);
        os_thread_sleep(1);
    }
}
void app_thread(void* arg)
{
    while (true)
    {
        uint32_t app_size = app_device_get_rx_length(&sertrf.device);
        if(app_size > 0)
            resend_recv_data(&sertrf.resend_device, 0);

        // 从待处理 FIFO 取出一条命令(解决粘包多命令只处理最后一条的问题)
        if(sertrf.resend_device.handle_flag == 0)
            sertrf.resend_device.handle_flag = resend_handle_pop(&sertrf.resend_device);

        switch(sertrf.resend_device.handle_flag)
        {
            case RESEND_CMD_GET_PARAM:
                sertrf_stauct_t sertrf_stauct;

                strcpy(sertrf_stauct.ble_name, g_cfg_app->device_name_ble);
                strcpy(sertrf_stauct.wifi_ap_ssid, g_cfg_app->app_config_wifi_para.wifi_ap_ssid);
                strcpy(sertrf_stauct.wifi_ap_password, g_cfg_app->app_config_wifi_para.wifi_ap_password);
                strcpy(sertrf_stauct.wifi_sta_ssid, g_cfg_app->app_config_wifi_para.wifi_sta_ssid);
                strcpy(sertrf_stauct.wifi_sta_password, g_cfg_app->app_config_wifi_para.wifi_sta_password);
                memcpy(sertrf_stauct.efuse_mac_encrypt, sertrf.efuse_mac_encrypt, 6);
                resend_send_data(&sertrf.resend_device, RESEND_CMD_GET_PARAM, &sertrf_stauct, sizeof(sertrf_stauct_t), 0);
                SYS_LOG_DBG("RESEND_CMD_GET_PARAM\r\n");
                sertrf.resend_device.handle_flag = 0;//标志位清零
                break;
            case RESEND_CMD_GET_MAC:    // 发送MAC地址 用于判断模块是否为合法模块
                resend_send_data(&sertrf.resend_device, RESEND_CMD_GET_MAC, sertrf.efuse_mac, 6, 1000);
                sertrf.resend_device.handle_flag = 0;//标志位清零
            break;
            case RESEND_CMD_OTA_GET_PARAM:
                SYS_LOG_DBG("RESEND_CMD_OTA_GET_PARAM\r\n");
                ota_parm_t ota_parm;
                resend_send_data(&sertrf.resend_device, RESEND_CMD_OTA_GET_PARAM, &ota_parm, sizeof(ota_parm_t), 1000);
                sertrf.resend_device.handle_flag = 0;//标志位清零
                break;
            case RESEND_CMD_FC_ISP_GET_PARAM:
                SYS_LOG_DBG("RESEND_CMD_FC_ISP_GET_PARAM\r\n");
                fc_firmware_upgrade_param_t firmware_upgrade_param;
                resend_send_data(&sertrf.resend_device, RESEND_CMD_FC_ISP_GET_PARAM, &firmware_upgrade_param, sizeof(fc_firmware_upgrade_param_t), 1000);
                sertrf.resend_device.handle_flag = 0;//标志位清零
                break;
            case RESEND_CMD_GET_CONN_CFG:
            {
                conn_cfg_pkt_t pkt = {0};
                pkt.mode = app_cfg_get_usb_switch_mode();
                pkt.rf_armed2close_rf_sw = app_cfg_get_armed2close_rf_sw();
                resend_send_data(&sertrf.resend_device, RESEND_CMD_GET_CONN_CFG, &pkt, sizeof(conn_cfg_pkt_t), 0);
                sertrf.resend_device.handle_flag = 0;
                SYS_LOG_DBG("RESEND_CMD_GET_CONN_CFG mode=%d rf_armed2close_rf_sw=%d\n", pkt.mode, pkt.rf_armed2close_rf_sw);
                break;
            }
            default:
                break;
        }

        os_thread_sleep(1);
    }
    
}
void task_thread(void* arg)
{
    while(true)
    {
        size_t start_time = os_get_sys_time();
        pc_link_rgb_color(&sertrf.device);
        // 问题显示RGB灯
        if(1 || sertrf.device.connect_pc > DISCONNECT)
        {
            static size_t end_time = 0;
            if(start_time - end_time > 2000)
            {
                // 升级超时检测
                uint32_t now = os_get_sys_time();
                if (sertrf.otau.flag) {
                    if (now - sertrf.last_app_upgrade_msg_time > OTA_UPGRADE_TIMEOUT_MS) {
                        upgrade_timeout_recover(1);
                    }
                } else if (sertrf.firmware_update_flag) {
                    // 飞控升级时，APP需要持续发送升级数据，如果长时间没有收到APP的升级数据，则认为升级异常，进行超时恢复
                    if ((now - sertrf.last_app_upgrade_msg_time > FC_ISP_UPGRADE_TIMEOUT_MS &&  sertrf.mode_status.task_state == DATA_HANDLE_ISP_DATA )
                        || (now - sertrf.last_app_upgrade_msg_time > FC_ISP_UPGRADE_TIMEOUT_MS * 6) ){
                        upgrade_timeout_recover(0);
                    }
                }

                sertrf.fc_protocol_status = get_protocol_status();

                if(sertrf.force_update) // 强烧模式，不管APP连接状态如何，都显示为正在升级
                    sertrf.fc_protocol_status = PROTOCOL_STATUS_IN_OTA;
#if (CONFIG_IDF_TARGET_ESP32S3)
                sertrf_apply_protocol_color_s3();
#endif
#if (CONFIG_IDF_TARGET_ESP32C3)
                switch(sertrf.fc_protocol_status)
                {
                    case PROTOCOL_STATUS_OK:
                        // rgb_color_change(1, sertrf.device.last_color);
                        rf_rgb_color_change(1, RGB_COLOR_ORANGE);
                        break;
                    case PROTOCOL_STATUS_NO_DATA:
                        rf_rgb_color_change(1, RGB_COLOR_RAD);
                        break;
                    case PROTOCOL_STATUS_TYPE_IDLE:
                        rf_rgb_color_change(1, RGB_COLOR_RAD);
                        break;
                    case PROTOCOL_STATUS_ANALYSIS_ERROR:
                        rf_rgb_color_change(1, RGB_COLOR_RAD);
                        break;
                    case PROTOCOL_STATUS_IN_OTA:
                        rf_rgb_color_change(1, RGB_COLOR_BLUE);
                    default:
                        break;
                }
            // 当连接蓝牙，并且飞控通讯正常 ，改为橙灯常亮
            if(sertrf.fc_protocol_status == PROTOCOL_STATUS_OK){
                rf_rgb_update_cyle(1,888);
            } else if(sertrf.fc_protocol_status == PROTOCOL_STATUS_IN_OTA){
                rf_rgb_update_cyle(1,100);
            } else {
                rf_rgb_update_cyle(1,500);
            }
#endif
                end_time = os_get_sys_time();
                // show_tasks();
            }
        }
        else
        {
#if (CONFIG_IDF_TARGET_ESP32S3)
            {
                // 提示用灯：4 颗全亮橙色（不闪烁）
                power_rgb_set_force_full(true);
                uint8_t led_count = g_cfg_board->led_total.rgb_one_led[1].led_count;
                for(uint8_t i = 0; i < led_count; i++){
                    power_rgb_color_change(i, RGB_COLOR_ORANGE);
                    power_update_cyle(i, 888);  // 不闪烁
                }
            }
#endif
#if (CONFIG_IDF_TARGET_ESP32C3)
            rf_rgb_color_change(1, RGB_COLOR_ORANGE);
#endif
        }
        // 飞控解锁并且模块未被连接的情况下，会断开射频
        uint8_t rf_armed2close_rf_sw = app_cfg_get_armed2close_rf_sw();
        if(rf_armed2close_rf_sw && protocol.parse_data.arm == 1 && sertrf.device.connect_pc == DISCONNECT ){
            rf_stop(&sertrf.device);
        } else if(protocol.parse_data.arm == 0){
            rf_start(&sertrf.device);
        }
        // fine_usb_device_host();
        os_thread_sleep(100); 
    }
}

void data_handle_thread(void* arg)
{
    while(true)
    {
        switch(sertrf.mode_status.task_state)
        {   
            case DATA_HANDLE_OTA_DATA:
            {
                static size_t data_size_lat = 0;
                size_t data_size = rb_size(&sertrf.data_handle_buffer);
                if(data_size > 1024)
                {
                    uint8_t *data = malloc(data_size);
                    if (!data) {
                        SYS_LOG_WRN("OTA data malloc failed, size=%zu", data_size);
                        app_send_error_code(SERTRF_ERROR_OTA_DATA);
                        sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                    } else {
                        rb_get_bulk(&sertrf.data_handle_buffer, data, data_size);

                        if (otau_write(&sertrf.otau, data, data_size))
                        {
                            sertrf.otau.flag = 0;
                            app_send_error_code(SERTRF_ERROR_OTA_DATA);
                            sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                            SYS_LOG_DBG("OTA write error");
                        }
                        else
                        {
                            data_size_lat = 0;
                            resend_send_cmd(&sertrf.resend_device, RESEND_CMD_ACK, 0);
                            SYS_LOG_DBG("OTA write ok");
                        }
                        free(data);
                    }
                } else {
                    if(data_size != data_size_lat){
                        data_size_lat = data_size;
                        resend_send_cmd(&sertrf.resend_device, RESEND_CMD_ACK, 0);
                    }
                }

            }
                break;
            case DATA_HANDLE_OTA_DATA_END:
            {
                size_t data_size = rb_size(&sertrf.data_handle_buffer);
                if(data_size > 0)
                {
                    uint8_t *data = malloc(data_size);
                    if (!data) {
                        SYS_LOG_WRN("OTA end malloc failed, size=%zu", data_size);
                    } else {
                        rb_get_bulk(&sertrf.data_handle_buffer, data, data_size);
                        if (otau_write(&sertrf.otau, data, data_size))
                        {
                            sertrf.otau.flag = 0;
                            SYS_LOG_DBG("OTA write error");
                        }
                        else
                        {
                            SYS_LOG_DBG("OTA write ok");
                            sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                        }
                        free(data);
                    }
                }
                else
                {
                    sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                }
            }
                break;
            case DATA_HANDLE_ISP_DATA:
            {
#if STMISP_ENABLE
                if(!ispFirmwareDataTransfer())
                {

                }
#endif
#if DFU_ENABLE
                if(!DFU_firmware_upgrade_write())
                {

                }
#endif
            }
                break;
            case DATA_HANDLE_ISP_DATA_END:
            {
#if STMISP_ENABLE
                if(!ispFirmwareDataTransferEnd())
                {

                }
#endif
#if DFU_ENABLE
                if(!DFU_firmware_upgrade_write_end())
                {

                }
#endif
            }
                break;
            default:
                break;
        }
        os_thread_sleep(1);
    }
}
void pc_link_rgb_color(device_t* device)
{
    static uint8_t last_connect = 255, last_wifi_mode = 0;
    uint8_t new_color = 0;
    // 原先需要连接状态或者wifi模式改变才更新RGB灯颜色，现在改为每次都更新，解决有时候状态改变了但是RGB灯颜色没有更新的问题
    if(1 || device->connect_pc != last_connect || last_wifi_mode != device->init_device.wifi_mode)
    {
        switch (device->connect_pc)
        {
            case DISCONNECT:
            {
                if(device->init_device.wifi_mode == WIFI_NETIF_MODE_AP)
                    new_color = NO_CONNECT_COLOR_BLE_AP;
                else if(device->init_device.wifi_mode == WIFI_NETIF_MODE_STA)
                    new_color = NO_CONNECT_COLOR_BLE_STA;
                else if(device->init_device.wifi_mode == RC_OFF_NONE)
                    new_color = RF_OFF_COLOR;
                break;
            }    
            case CONNECT_WIFI_TCP:
            {
                if(device->init_device.wifi_mode == WIFI_NETIF_MODE_AP)
                    new_color = WIFI_AP_COLOR;
                else if(device->init_device.wifi_mode == WIFI_NETIF_MODE_STA)
                    new_color = WIFI_STA_COLOR;
                else if(device->init_device.wifi_mode == RC_OFF_NONE)
                    new_color = RF_OFF_COLOR;
                break;
            }
            case CONNECT_WIFI_UDP:
            {
                if(device->init_device.wifi_mode == WIFI_NETIF_MODE_AP)
                    new_color = WIFI_AP_COLOR;
                else
                    new_color = WIFI_STA_COLOR;
                
                break;
            }
            case CONNECT_BLE:
            {
                new_color = BLE_COLOR;
            }
                break;
            case CONNECT_RF_OFF:
            {
                new_color = RF_OFF_COLOR;
            }
                break;
        }

        // if(device->last_color != new_color)
        rf_rgb_color_change(0,new_color);

        device->last_color = new_color;

        last_connect = device->connect_pc;
        last_wifi_mode = device->init_device.wifi_mode;

        if(device->connect_pc == DISCONNECT)
        {
            rf_rgb_update_cyle(0,50);
        }
        else if(device->connect_pc){
            rf_rgb_update_cyle(0,888);
        }
    }
}

int resend_send(void* data, uint16_t len, int timeout)
{
    return app_device_write(&sertrf.device, data, len);
}
int resend_recv(void* data, uint16_t len, int timeout)
{
    int ret = 0;
    
    if (xSemaphoreTake(sertrf.resend_read_mutex, portMAX_DELAY) == pdTRUE)
    {
        ret = app_device_read(&sertrf.device, data, len,timeout);
        xSemaphoreGive(sertrf.resend_read_mutex);
    }
    return ret;
}
int resend_get_length(void)
{
    return app_device_get_rx_length(&sertrf.device);
}
void resend_user_parse(void *resend_device)
{
    resend_device_t* resend_parse = (resend_device_t*)resend_device;
    // 升级期间收到任意 APP 命令即刷新超时时间戳
    if (sertrf.otau.flag || sertrf.firmware_update_flag) {
        sertrf.last_app_upgrade_msg_time = os_get_sys_time();
    }
    switch(resend_parse->rx_frame.cmd)
    {
        case RESEND_CMD_SET_PARAM:
            // 减6的目的是因为华哥没对MAC进行处理，所以也不返回
            if(sizeof(sertrf_stauct_t) - 6 != resend_parse->rx_frame.len)
            {
                SYS_LOG_DBG("RESEND_CMD_SET_PARAM len error\r\n");
            }
            sertrf_stauct_t* sertrf_stauct = (sertrf_stauct_t*)resend_parse->rx_frame.payload;
            
            app_cfg_set_device_name_ble(sertrf_stauct->ble_name, strlen(sertrf_stauct->ble_name));
            app_cfg_set_wifi_ap_ssid(sertrf_stauct->wifi_ap_ssid);
            app_cfg_set_wifi_ap_password(sertrf_stauct->wifi_ap_password);
            app_cfg_set_wifi_sta_ssid(sertrf_stauct->wifi_sta_ssid);
            app_cfg_set_wifi_sta_password(sertrf_stauct->wifi_sta_password);
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            os_thread_sleep(1000);
            esp_restart();
            break;
        case RESEND_CMD_GET_MAC:

            break;
        
        case RESEND_CMD_FC_USB_ON:
#if USB_ENABLE
            // 仅在当前 embedded 是串口时执行切换，避免与自动切换逻辑冲突
            if (sertrf.device.embedded_device_type == DATA_PORT_TYPE_UART)
            {
                usb_switch_on();
                sb_data_port_stop(sertrf.device.init_device.uart_port);
                embedded_device_choice(&sertrf.device, DATA_PORT_TYPE_USB);
                set_protocol_type(PROTOCOL_IDLE);
            }
#endif
            break;
        case RESEND_CMD_OTA_GET_PARAM:
        {
            if(sizeof(ota_parm_t) != resend_parse->rx_frame.len)
            {
                SYS_LOG_WRN("RESEND_CMD_OTA_GET_PARAM len error\r\n");
            }
            ota_parm_t* ota_parm = (ota_parm_t*)resend_parse->rx_frame.payload;
            SYS_LOG_DBG("RESEND_CMD_OTA_GET_PARAM %d\n", ota_parm->ota_file_size);
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
        }
            break;
        case RESEND_CMD_OTA_START:
        {
            sertrf.otau.flag = 1;
            sertrf.last_app_upgrade_msg_time = os_get_sys_time(); // 启动升级超时计时
            //设置协议状态，为了后续灯颜色变化
            protocol_set_message_status(MESSAGE_OTA);
            sertrf.fc_protocol_status = get_protocol_status();
#if (CONFIG_IDF_TARGET_ESP32S3)
            // 立即应用协议色（不等 task_thread 2 秒刷新）
            sertrf_apply_protocol_color_s3();
#endif
            // if(!sertrf.resend_device.status.resend_flag)
            //初始化ota会占用大量系统资源，需要先把飞控获取数据关闭，不然会导致栈溢出
            sb_data_port_stop(sertrf.device.embedded_device);
            if(otau_init(&sertrf.otau)){
                sertrf.otau.flag = 0;
                app_send_error_code(SERTRF_ERROR_OTA_INIT);
            }

            sertrf.mode_status.task_state = DATA_HANDLE_OTA_DATA;
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
        }
            break;
        case RESEND_CMD_OTA_DATA:
        {
            protocol_set_message_status(MESSAGE_OTA);
            // 使用环形buff
            if(rb_size(&sertrf.data_handle_buffer) + sertrf.resend_device.rx_frame.len <= DATA_HANDLE_BUFFER_SIZE)
            {
                rb_put_bulk(&sertrf.data_handle_buffer, sertrf.resend_device.rx_frame.payload, sertrf.resend_device.rx_frame.len);
            }
            else 
            {
                SYS_LOG_DBG("RESEND_CMD_OTA_DATA buffer full");
            }
        }
            break;
        case RESEND_CMD_OTA_END:
        {
            SYS_LOG_DBG("RESEND_CMD_OTA_END\r\n");
            sertrf.mode_status.task_state = DATA_HANDLE_OTA_DATA_END;
            while (sertrf.mode_status.task_state != DATA_HANDLE_IDLE){
                os_thread_sleep(10);} 
            if(otau_end(&sertrf.otau)){
                sertrf.otau.flag = 0;
                app_send_error_code(SERTRF_ERROR_OTA_END);
            }
            protocol_set_message_status(MESSAGE_IDLE);
            sertrf.otau.flag = 0;
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            os_thread_sleep(1000);
            esp_restart();
        }
        break;

        case RESEND_CMD_FC_ISP_GET_PARAM:
            if(sizeof(fc_firmware_upgrade_param_t) != resend_parse->rx_frame.len)
            {
                SYS_LOG_DBG("RESEND_CMD_FC_ISP_GET_PARAM len error\r\n");
            }
            memcpy(&sertrf.firmware_upgrade_param, resend_parse->rx_frame.payload, sizeof(fc_firmware_upgrade_param_t));
            SYS_LOG_INF("RESEND_CMD_FC_ISP_GET_PARAM %d\n", sertrf.firmware_upgrade_param.firmware_size);
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            break;
        case RESEND_CMD_FC_ISP_START:
#if USB_ENABLE
            // DFU 烧录必须走 USB,若 embedded 当前仍在 UART,需先关 UART 切 USB
            // (S3 上 USB_ENABLE=1 且 DFU_ENABLE=1,STMISP 路径不会编进来)
            if (sertrf.device.embedded_device_type != DATA_PORT_TYPE_USB)
            {
                SYS_LOG_INF("FC ISP_START: switch UART -> USB before DFU");
                // 0. 先让 embedded_thread 退出当前 get_rx_length 调用栈
                //    (firmware_update_flag 已置 1,embedded_thread 下一轮即跳过端口访问)
                //    embedded_thread 主循环 sleep 1ms,这里 sleep 10ms 留足余量
                os_thread_sleep(10);
                // 1. 开 USB 电源开关(参考 RESEND_CMD_FC_USB_ON 动作序列)
                usb_switch_on();
                // 2. 关闭 UART,避免与 USB 同时持有飞控串口造成缓存溢出
                sb_data_port_stop(sertrf.device.init_device.uart_port);
                // 3. embedded 通道切到 USB
                    if (embedded_device_choice(&sertrf.device, DATA_PORT_TYPE_USB) != DEVICE_OK) {
                    SYS_LOG_WRN("FC ISP_START: switch to USB fail");
                }
                // 4. 协议重识别(USB 上飞控以 CDC-ACM 出现)
                set_protocol_type(PROTOCOL_IDLE);
                os_thread_sleep(3000);  // 等待3s，识别系统协议
                // 5. 轮询等待飞控 CDC-ACM 句柄就绪,最长 3s
                //    DFU_firmware_upgrade_start 进入即取 usb_dev,NULL 会直接失败
                for (uint32_t wait_cnt = 0; wait_cnt < 30; wait_cnt++) {
                    if (sertrf.device.init_device.usb_dev != NULL
                        && *(sertrf.device.init_device.usb_dev) != NULL) {
                        break;
                    }
                    os_thread_sleep(100);
                }
            }
#endif
            sertrf.last_app_upgrade_msg_time = os_get_sys_time(); // 启动升级超时计时
            sertrf.firmware_update_flag = 1; // 提前置位,失败路径统一清回
            protocol_set_message_status(MESSAGE_FC_ISP);
            sertrf.fc_protocol_status = get_protocol_status();
#if (CONFIG_IDF_TARGET_ESP32S3)
            // 立即应用协议色（不等 task_thread 2 秒刷新）
            sertrf_apply_protocol_color_s3();
#endif

            // 通知 APP:即将进入 FC 固件升级(DFU/STMISP)
            app_send_device_status(DEVICE_STATUS_DFU_STARTED);
#if STMISP_ENABLE
            if(!ispbaudRatePairingErasesMemory()){

            }else {
                sertrf.firmware_update_flag = 0;
                break;
            }
#endif
#if DFU_ENABLE
            if(!DFU_firmware_upgrade_start()){

            } else {
                sertrf.firmware_update_flag = 0;
                break;
            }
#endif

            sertrf.mode_status.task_state = DATA_HANDLE_ISP_DATA;
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            break;
        case RESEND_CMD_FC_ISP_DATA:
            sertrf.firmware_update_data_count_ble++;
            // 使用环形buff
            if(rb_size(&sertrf.data_handle_buffer) + sertrf.resend_device.rx_frame.len <= DATA_HANDLE_BUFFER_SIZE)
            {
                rb_put_bulk(&sertrf.data_handle_buffer, sertrf.resend_device.rx_frame.payload, sertrf.resend_device.rx_frame.len);
            }
            else 
            {
                SYS_LOG_DBG("RESEND_CMD_FC_ISP_DATA buffer full");
            }
            // resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            break;
        case RESEND_CMD_FC_ISP_END:
            // 判断是否存在DATA_HANDLE_ISP_DATA是否有写入完成
#if USB_ENABLE
            cdc_acm_dev_hdl_t usb_dev = *(sertrf.device.init_device.usb_dev);
            while(rb_size(&sertrf.data_handle_buffer) >= usb_dev->data.dfu_msg.fun_des.wTransferSize){
                os_thread_sleep(10);
            }
#else 
            while(rb_size(&sertrf.data_handle_buffer) >= 256){
                os_thread_sleep(10);
            }
#endif  
            // 告诉数据处理线程，ISP烧录数据传输完成
            sertrf.mode_status.task_state = DATA_HANDLE_ISP_DATA_END;
            // 等待数据处理线程写入完成
            SYS_LOG_DBG("RESEND_CMD_FC_ISP_END1");
            while(sertrf.mode_status.task_state != DATA_HANDLE_IDLE){
                os_thread_sleep(10);}
#if STMISP_ENABLE
            if(!ispFirmwareWriteEnd())
            {

            }
#endif
#if DFU_ENABLE
            if(!DFU_firmware_upgrade_end())
            {

            }
#endif
            SYS_LOG_DBG("RESEND_CMD_FC_ISP_END2");
            protocol_set_message_status(MESSAGE_IDLE);
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            os_thread_sleep(1000);
            esp_restart();
            break;

        case RESEND_CMD_SET_CONN_CFG:
            if(sizeof(conn_cfg_pkt_t) != resend_parse->rx_frame.len)
            {
                SYS_LOG_DBG("RESEND_CMD_SET_CONN_CFG len error\r\n");
            }
            else
            {
                conn_cfg_pkt_t* pkt = (conn_cfg_pkt_t*)resend_parse->rx_frame.payload;
                app_cfg_set_usb_switch_mode((usb_switch_mode_e)pkt->mode);
                app_cfg_set_armed2close_rf_sw(pkt->rf_armed2close_rf_sw);
                SYS_LOG_DBG("RESEND_CMD_SET_CONN_CFG: mode=%d armed2close=%d\n", pkt->mode, pkt->rf_armed2close_rf_sw);
            }
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            break;

        default:
            break;
    }
}

/*************************ISP固件烧录函数开始*******************************/
int ispbaudRatePairingErasesMemory(void)
{
    /*关闭其他线程中相同串口的使用，并复位飞控，使其进入isp烧录模式，串口切换为偶校验模式
    使用sync与isp确定通讯波特率，并建立联系 解除其写保护 并重新sync建立连接后擦除全部区域内存*/

    if(!HARD_RESET_FLAG && sertrf.fc_protocol_status == PROTOCOL_STATUS_TYPE_IDLE && !sertrf.force_update){
        app_send_error_code(SERTRF_ERROR_FC_ISP_UART_TYPE);
        SYS_LOG_WRN("UART ERROR\n");
        return 1;
    } 

    // else if(sertrf.fc_protocol_status == PROTOCOL_STATUS_NO_DATA){
    //     app_send_error_code(SERTRF_ERROR_FC_ISP_UART_DATA);
    // }
    //关闭其他线程中相同串口的使用
    sertrf.firmware_update_flag = 1;
    // 修改灯珠颜色
    protocol_set_message_status(MESSAGE_FC_ISP);
    if(HARD_RESET_FLAG){ // 硬复位
        uint8_t stmisp_count = 0;
        while (stmisp_count++ < 5)
        {
            // 重启飞控，并使其进入isp烧录模式 需要在能够识别飞控的情况下才需要重启
            hard_reset_set(0);
            boot_set(0);
            os_thread_sleep(50);
            hard_reset_set(1);
            boot_set(1);
            key_start();    // 重启按键
            uart_set_parity_switch(sertrf.device.embedded_device, 0x02);

            os_thread_sleep(100);
            // 连接USB到电脑会导致ISP被DFU抢占，所以要复位后尽快进行ISP连接
            if(!send_sync(&sertrf.stmisp_device, 1))
            {
                SYS_LOG_WRN("stmisp: sync error\n");
            }
            else
            {
                SYS_LOG_DBG("stmisp: sync ok\n");
                break;
            }
        }
        if(stmisp_count >= 5){
            app_send_error_code(SERTRF_ERROR_FC_ISP_SYNC);
            uart_set_parity_switch(sertrf.device.embedded_device, 0x00);
            protocol_set_message_status(MESSAGE_IDLE);
            sertrf.firmware_update_flag = 0;
            return 1;
        }
    } else { // 软复位
        // 当使用强制软件烧录的时候关闭复位功能
        if(!sertrf.force_update)
            fc_reboot();
        boot_set(0);

        os_thread_sleep(100);
        //串口切换为偶校验模式，并清除缓存
        uart_set_parity_switch(sertrf.device.embedded_device, 0x02);

        // 与isp确定通讯波特率，并建立联系
        if(!send_sync(&sertrf.stmisp_device, 5))
        {
            SYS_LOG_WRN("stmisp: sync error\n");
            app_send_error_code(SERTRF_ERROR_FC_ISP_SYNC);
            uart_set_parity_switch(sertrf.device.embedded_device, 0x00);
            protocol_set_message_status(MESSAGE_IDLE);
            sertrf.firmware_update_flag = 0;
            boot_set(1);
            key_start();
            return 1;
        }
        else
            SYS_LOG_DBG("stmisp: sync ok\n");
        
        boot_set(1);
        key_start();
    }
    
    // 清除ISP偏移缓存
    sertrf.stmisp_device.adder_offset = 0;

    os_thread_sleep(100);

    // 全盘擦除
    if(!cmd_extended_erase_mass(&sertrf.stmisp_device))
        SYS_LOG_WRN("stmisp: erase mass error\n");
    else 
        SYS_LOG_DBG("stmisp: erase mass ok\n");

    os_thread_sleep(10);

    SYS_LOG_DBG("stmisp: isp start\n");
    return 0;
}
int ispFirmwareDataTransfer(void)
{
    // 缓存收到过的字节数
    static size_t data_size_lat = 0;

    size_t data_size = rb_size(&sertrf.data_handle_buffer);
    if(data_size >= 256)
    {
        // 因为H7要求数据必须为4的倍数
        uint8_t data_multiple = data_size / 256;
        data_size_lat = data_size - (256 * data_multiple);
        data_size = 256 * data_multiple;

        uint8_t *data = malloc(data_size);
        if (!data) {
            SYS_LOG_WRN("ISP data malloc failed, size=%zu", data_size);
        } else {
            rb_get_bulk(&sertrf.data_handle_buffer, data, data_size);

            uint32_t addr = sertrf.fc_address + sertrf.stmisp_device.adder_offset;

            if(cmd_write_memory(&sertrf.stmisp_device, addr, data, data_size, false))
            {
                resend_send_cmd(&sertrf.resend_device, RESEND_CMD_ACK, 0);
                sertrf.stmisp_device.adder_offset += data_size;
                SYS_LOG_DBG("stmisp write ok %d %d\n",data_size, sertrf.stmisp_device.adder_offset);
            }
            else
            {
                app_send_error_code(SERTRF_ERROR_FC_ISP_DATA);
                sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                SYS_LOG_WRN("stmisp write error %d %d",data_size, sertrf.stmisp_device.adder_offset);
                uart_set_parity_switch(sertrf.device.embedded_device, 0x00);
                protocol_set_message_status(MESSAGE_IDLE);
                sertrf.firmware_update_flag = 0;
            }
            free(data);
        }
    } else  {
        // 防止重复进入触发发送数据
        if(data_size_lat != data_size){
            data_size_lat = data_size;
            resend_send_cmd(&sertrf.resend_device, RESEND_CMD_ACK, 0);
        }
    }
    return 0;
}
int ispFirmwareDataTransferEnd(void)
{
    size_t data_size = rb_size(&sertrf.data_handle_buffer);
    if(data_size > 0)
    {
        uint8_t *data = malloc(data_size);
        if (!data) {
            SYS_LOG_WRN("ISP end malloc failed, size=%zu", data_size);
        } else {
            rb_get_bulk(&sertrf.data_handle_buffer, data, data_size);

            uint32_t addr = sertrf.fc_address + sertrf.stmisp_device.adder_offset;

            if(cmd_write_memory(&sertrf.stmisp_device, addr, data, data_size, false))
            {
                sertrf.stmisp_device.adder_offset += data_size;
                sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                SYS_LOG_DBG("stmisp write end ok %d %d\n",data_size, sertrf.stmisp_device.adder_offset);
            }
            else
            {
                app_send_error_code(SERTRF_ERROR_FC_ISP_DATA);
                sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                SYS_LOG_WRN("stmisp write end error");
                uart_set_parity_switch(sertrf.device.embedded_device, 0x00);
                protocol_set_message_status(MESSAGE_IDLE);
                sertrf.firmware_update_flag = 0;
            }
            free(data);
        }
    } else {
        sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
    }
    return 0;
}
int ispFirmwareWriteEnd(void)
{
    if(sertrf.stmisp_device.adder_offset != sertrf.firmware_upgrade_param.firmware_size){
        SYS_LOG_WRN("stmisp: firmware size error %d %d\n", sertrf.firmware_upgrade_param.firmware_size, sertrf.stmisp_device.adder_offset);
        app_send_error_code(SERTRF_ERROR_FC_ISP_LEN_FAIL);
        goto isp_error;
    } else {
        SYS_LOG_DBG("stmisp: firmware size ok %d %d\n", sertrf.firmware_upgrade_param.firmware_size, sertrf.stmisp_device.adder_offset);
    }
    os_thread_sleep(1000);
    // ISP下跳转到应用层运行地址
    if(cmd_go(&sertrf.stmisp_device, sertrf.fc_address))
    {
        SYS_LOG_INF("stmisp: go ok\n");
    }
    else
    {
        app_send_error_code(SERTRF_ERROR_FC_ISP_GO);
        SYS_LOG_WRN("stmisp: go error\n");
    }
isp_error:
    //开启其他线程中相同串口的使用
    sertrf.firmware_update_flag = 0;
    // 将串口切换为无校验模式
    uart_set_parity_switch(sertrf.device.embedded_device, 0x00);
    return 0;
}
void Examples_run(void)
{

}
int stmisp_send(void* data, uint16_t len, int timeout)
{
    return embedded_device_write(&sertrf.device, data, len);
}
int stmisp_recv(void* data, uint16_t len, int timeout)
{
    uint32_t time_start = os_get_sys_time();
    int size = 0;
    while(os_get_sys_time() - time_start < timeout)
    {
        size = embedded_device_read(&sertrf.device, data, len, 0);
        if(size > 0)
            return size;
        os_thread_sleep(1);
    }
    return size;
}
int stmisp_get_length(void)
{
    return embedded_device_get_rx_length(&sertrf.device);
}
/*************************ISP固件烧录函数结束*******************************/

int app_send_error_code(uint8_t error_code)
{
    sertrf.mode_status.sertrf_error_code = error_code;

    return resend_send_data(&sertrf.resend_device, RESEND_CMD_ERROR_CODE, &sertrf.mode_status.sertrf_error_code, sizeof(sertrf_mode_status_t), 1000);
}

int app_send_device_status(uint8_t status)
{
    device_status_t device_status = {
        .status = status,
        .reserved = {0, 0, 0},
    };
    return resend_send_data(&sertrf.resend_device, RESEND_CMD_STATUS,
                            &device_status, sizeof(device_status_t), 1000);
}
/*************************DFU固件烧录函数开始*******************************/
int DFU_firmware_upgrade_start(void)
{
#if USB_ENABLE
    // 获取重启前的USB句柄
    cdc_acm_dev_hdl_t usb_dev = *(sertrf.device.init_device.usb_dev);

    if(usb_dev == NULL){
        app_send_error_code(SERTRF_ERROR_FC_DFU_UART_TYPE);
        SYS_LOG_WRN("No USB device connected");
        return -1;
    }

    // firmware_update_flag 已在 RESEND_CMD_FC_ISP_START 中提前置位,此处无需重复

    if(HARD_RESET_FLAG){ // 硬复位
        hard_reset_set(0);
        boot_set(0);
        os_thread_sleep(100);
        hard_reset_set(1);
    } else { // 软复位
        // 当使用强制软件烧录的时候关闭复位功能
        boot_set(0);
        if(!sertrf.force_update){
            // H743(0x1209:0x5740) 软复位+BOOT0 进 STM32 ROM DFU 不可靠,
            // 改用 ArduPilot DFU 魔法命令让固件软件跳转;F405 等其他机型仍走普通重启+BOOT0
            if(usb_host_get_connected_vid() == 0x1209 && usb_host_get_connected_pid() == 0x5740)
                fc_reboot_to_dfu();
            else
                fc_reboot();
        }
        
    }

    os_thread_sleep(3000);
    // 等待重启后的DFU设备连接
    usb_dev = *(sertrf.device.init_device.usb_dev);
    uint32_t while_time_cont = 0;
    while(true)
    {
        if(while_time_cont  < 50){
            if(usb_dev != NULL){
                if(is_dfu_device(usb_dev) == ESP_OK){
                    SYS_LOG_WRN("Find DFU device connected");
                    break;
                }
                
            }
            while_time_cont++;
            os_thread_sleep(100);
        } else {
            app_send_error_code(SERTRF_ERROR_FC_DFU_SYNC);
            sertrf.firmware_update_flag = 0;
            SYS_LOG_WRN("FIND DFU TIME_OUT\n");
            return -1;
        }
    }
    // 重新开启BOOT引脚
    boot_set(1);
    key_start();
    // 重置状态
    dfu_status_reset(usb_dev);
    // GET 命令列表缓冲，STM32 DFU 按 AN3156 4.2 返回 4 字节命令码
    uint8_t cmd_buf[8] = {0};

    // 4.2 GET 命令：DFU_UPLOAD block 0，读取设备支持的命令集（预期 0x00 0x21 0x41 0x92）
    esp_err_t ret = dfu_host_send_custom_request(
        usb_dev,
        USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_UPLOAD, 0, EXAMPLE_DFU_INTERFACE, 4, cmd_buf);
    if (ret == ESP_OK) {
        SYS_LOG_INF("DFU_GET commands: %02X %02X %02X %02X %d",
                    cmd_buf[0], cmd_buf[1], cmd_buf[2], cmd_buf[3],usb_dev->data.dfu_msg.fun_des.wTransferSize);
    } else {
        SYS_LOG_WRN("DFU_GET commands failed: %s", esp_err_to_name(ret));
    }

    //  清除内存
    ret = dfu_total_erasure(*(sertrf.device.init_device.usb_dev));
    if (ret == ESP_OK){
        SYS_LOG_INF("DFU total erase successful");
    } else {
        app_send_error_code(SERTRF_ERROR_FC_DFU_DATA);
        sertrf.firmware_update_flag = 0;
        SYS_LOG_WRN("DFU total erase failed: %s", esp_err_to_name(ret));
        return -1;
    }

    // 设置地址
    ret = dfu_set_address_pointer(*(sertrf.device.init_device.usb_dev),0x08000000);
    if (ret == ESP_OK){
        SYS_LOG_INF("DFU set pointer successful");
    } else {
        app_send_error_code(SERTRF_ERROR_FC_DFU_DATA);
        sertrf.firmware_update_flag = 0;
        SYS_LOG_WRN("DFU set pointer failed: %s", esp_err_to_name(ret));
        return -1;
    }

    // 清除DFU偏移缓存
    usb_dev->data.dfu_msg.adder_offset = 0;
#endif
    return 0;
}

int DFU_firmware_upgrade_write()
{
#if USB_ENABLE
    // 缓存收到过的字节数
    static size_t data_size_lat = 0;
    cdc_acm_dev_hdl_t usb_dev = *(sertrf.device.init_device.usb_dev);
    
    size_t data_size = rb_size(&sertrf.data_handle_buffer);
    if(data_size >= usb_dev->data.dfu_msg.fun_des.wTransferSize)
    {
        data_size_lat = data_size - usb_dev->data.dfu_msg.fun_des.wTransferSize;
        
        data_size = usb_dev->data.dfu_msg.fun_des.wTransferSize;

        uint8_t *data = malloc(data_size);
        if (!data) {
            SYS_LOG_WRN("DFU write malloc failed, size=%zu", data_size);
        } else {
            rb_get_bulk(&sertrf.data_handle_buffer, data, data_size);

            if(dfu_wirte_buf(usb_dev, data, usb_dev->data.dfu_msg.fun_des.wTransferSize, usb_dev->data.dfu_msg.adder_offset) == ESP_OK){
                resend_send_cmd(&sertrf.resend_device, RESEND_CMD_ACK, 0);
                usb_dev->data.dfu_msg.adder_offset += data_size;
                SYS_LOG_DBG("DFU write ok %d %d\n",data_size, usb_dev->data.dfu_msg.adder_offset);
            } else {
                app_send_error_code(SERTRF_ERROR_FC_DFU_DATA);
                SYS_LOG_WRN("DFU write error %d %d",data_size, usb_dev->data.dfu_msg.adder_offset);
                usb_dev->data.dfu_msg.adder_offset = 0;
                sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
            }

            free(data);
        }

        sertrf.firmware_update_data_count_write++;

    } else {
        // 防止重复进入，导致APP快速发送数据，模块处理不过来
        if(data_size != data_size_lat){
            data_size_lat = data_size;
            sertrf.firmware_update_data_count_write++;
            resend_send_cmd(&sertrf.resend_device, RESEND_CMD_ACK, 0);
        } 
    }
#endif
    return 0;
}
// 存在问题，在end的时候data_size可能会大于2048，这时候会导致系统重启
int DFU_firmware_upgrade_write_end(void)
{
#if USB_ENABLE
    cdc_acm_dev_hdl_t usb_dev = *(sertrf.device.init_device.usb_dev);
    size_t data_size = rb_size(&sertrf.data_handle_buffer);
    SYS_LOG_WRN("DFU_firmware_upgrade_write_end1 %d %d %d\n",data_size , usb_dev->data.dfu_msg.adder_offset,data_size + usb_dev->data.dfu_msg.adder_offset);
    if(data_size > 0)
    {
        sertrf.firmware_update_data_count_write++;
        uint16_t wTransferSize = usb_dev->data.dfu_msg.fun_des.wTransferSize;
        if(wTransferSize > 4096)
        {
            app_send_error_code(SERTRF_ERROR_FC_DFU_DATA);
            sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
            SYS_LOG_WRN("DFU write end SIZE MAX 4096 < %d", wTransferSize);
        }
        else
        {
            uint8_t *data = malloc(wTransferSize);
            if (!data) {
                app_send_error_code(SERTRF_ERROR_FC_DFU_DATA);
                sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                SYS_LOG_WRN("DFU end malloc failed, size=%d", wTransferSize);
            } else {
                memset(data, 0, wTransferSize);
                rb_get_bulk(&sertrf.data_handle_buffer, data, data_size);
                if(dfu_wirte_buf(usb_dev, data, wTransferSize, usb_dev->data.dfu_msg.adder_offset) == ESP_OK){
                    resend_send_cmd(&sertrf.resend_device, RESEND_CMD_ACK, 0);
                    usb_dev->data.dfu_msg.adder_offset += data_size;
                    SYS_LOG_DBG("DFU write end ok %d %d\n", data_size, usb_dev->data.dfu_msg.adder_offset);
                    sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                }
                else
                {
                    app_send_error_code(SERTRF_ERROR_FC_DFU_DATA);
                    sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
                    SYS_LOG_WRN("DFU write end error %d %d", data_size, usb_dev->data.dfu_msg.adder_offset);
                }
                free(data);
            }
        }
    } else  {
        sertrf.mode_status.task_state = DATA_HANDLE_IDLE;
    }
    SYS_LOG_WRN(" DFU_firmware_upgrade_write_end2 %d %d\n",sertrf.firmware_update_data_count_ble , sertrf.firmware_update_data_count_write);
#endif
    return 0;
}

int DFU_firmware_upgrade_end(void)
{
#if USB_ENABLE
    cdc_acm_dev_hdl_t usb_dev = *(sertrf.device.init_device.usb_dev);
    if(usb_dev->data.dfu_msg.adder_offset != sertrf.firmware_upgrade_param.firmware_size){
        SYS_LOG_WRN("DFU: firmware size error %d %d\n", sertrf.firmware_upgrade_param.firmware_size, usb_dev->data.dfu_msg.adder_offset);
        app_send_error_code(SERTRF_ERROR_FC_DFU_LEN_FAIL);
        goto dfu_error;
    } else {
        SYS_LOG_INF("DFU: firmware size ok %d %d\n", sertrf.firmware_upgrade_param.firmware_size, usb_dev->data.dfu_msg.adder_offset);
    }
    os_thread_sleep(1000);
    // DFU下跳转到应用层运行地址
    if(!dfu_goto_app(usb_dev))
    {
        SYS_LOG_INF("DFU: go ok\n");
    }
    else
    {
        app_send_error_code(SERTRF_ERROR_FC_DFU_GO);
        SYS_LOG_WRN("DFU: go error\n");
    }
dfu_error:
    //开启其他线程中相同串口的使用
    sertrf.firmware_update_flag = 0;
    // 关闭USB
    usb_switch_off();
#endif
    return 0;
}
void firmware_parameter_reser()
{
    sertrf.firmware_update_flag = 0;
}
/*************************DFU固件烧录函数结束*******************************/
static void upgrade_timeout_recover(uint8_t is_ota)
{
    SYS_LOG_WRN("upgrade timeout (is_ota=%d), recover state", is_ota);

    if (is_ota) {
        sertrf.otau.flag = 0;
        app_send_error_code(SERTRF_ERROR_OTA_TIMEOUT);
    } else {
        sertrf.firmware_update_flag = 0;
#if DFU_ENABLE
        app_send_error_code(SERTRF_ERROR_FC_DFU_TIMEOUT);
#else
        app_send_error_code(SERTRF_ERROR_FC_ISP_TIMEOUT);
#endif
    }
    sertrf.force_update = 0; // 强刷模式一并退出

    // 重置数据处理状态机
    sertrf.mode_status.task_state = DATA_HANDLE_IDLE;

    // 恢复 LED 状态(task_thread 后续循环会按连接状态重画)
    protocol_set_message_status(MESSAGE_IDLE);
#if (CONFIG_IDF_TARGET_ESP32S3)
    power_rgb_set_force_full(false); // 退出 force_full,恢复电源灯电压渐变
#endif

    // 清空缓冲区残留
    rb_reset(&sertrf.data_handle_buffer);

    // OTA 启动时关闭了飞控数据通路,需要重新打开
    // FC ISP 路径下 embedded_device 可能被切到 USB/ISP,不能贸然 start
    if (is_ota) {
        sb_data_port_start(sertrf.device.embedded_device);
    }
}
void print_run_stats(void) {
    static char buf[1024];
    vTaskGetRunTimeStats(buf);
    printf("Run stats:\n%s\n", buf);
}
void show_tasks() {
    char buf[1024] = {0};
    vTaskList(buf);
    printf("Task list:\n%s\n", buf);

    #if ( configGENERATE_RUN_TIME_STATS == 1 )
    char rtbuf[1024] = {0};
    vTaskGetRunTimeStats(rtbuf);
    printf("Run-time stats:\n%s\n", rtbuf);
    #endif
}

#if (CONFIG_IDF_TARGET_ESP32S3)
// S3 板：根据 sertrf.fc_protocol_status 设置 4 颗电源灯颜色和闪烁
// 协议状态 → 灯色映射：
//   OK         → 橙色  888 (按电压渐变，由 power_rgb_voltage_display 接管)
//   NO_DATA/IDLE/ERROR → 红色  500ms 闪烁（报错指示）
//   IN_OTA（OTA/DFU/force_update）→ 蓝色 100ms 闪烁（升级指示）
// 调用方：
//   1. task_thread 2 秒一次循环（保持刷新）
//   2. resend_user_parse 的 RESEND_CMD_OTA_START / RESEND_CMD_FC_ISP_START
//      进入 OTA/DFU 时立即调用（不等 2 秒）
void sertrf_apply_protocol_color_s3(void)
{
    uint8_t protocol_color = RGB_COLOR_NONE;
    uint16_t protocol_cycle = 888;  // 888=不闪烁
    switch(sertrf.fc_protocol_status)
    {
        case PROTOCOL_STATUS_OK:
            protocol_color = RGB_COLOR_ORANGE;
            break;
        case PROTOCOL_STATUS_NO_DATA:
        case PROTOCOL_STATUS_TYPE_IDLE:
        case PROTOCOL_STATUS_ANALYSIS_ERROR:
            protocol_color = RGB_COLOR_RAD;
            protocol_cycle = 500;  // 500ms 闪烁
            break;
        case PROTOCOL_STATUS_IN_OTA:
            protocol_color = RGB_COLOR_BLUE;
            protocol_cycle = 100;  // 100ms 闪烁
            break;
        default:
            break;
    }
    power_rgb_set_force_full(sertrf.fc_protocol_status != PROTOCOL_STATUS_OK);
    uint8_t led_count = g_cfg_board->led_total.rgb_one_led[1].led_count;
    for(uint8_t i = 0; i < led_count; i++){
        power_rgb_color_change(i, protocol_color);
        power_update_cyle(i, protocol_cycle);
    }
}
#endif
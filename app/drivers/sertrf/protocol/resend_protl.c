#include "resend_protl.h"

void resend_init(resend_device_t *resend_device, int (*send)(void* data, uint16_t len, int timeout), int (*recv)(void* data, uint16_t len, int timeout), int (*get_length )(void), void (*resend_user_parse)(void *resend_device))
{
    resend_device->send = send;
    resend_device->recv = recv;
    resend_device->get_length = get_length;
    resend_device->resend_user_parse = resend_user_parse;

    resend_device->status.c_state = RESEND_IDLE;

    resend_device->tx_frame.header_0 = RESEND_HEADER_0;
    resend_device->tx_frame.header_1 = RESEND_HEADER_1;
    resend_device->tx_frame.seq = 0;
    resend_device->tx_frame.cmd = 0;
    resend_device->tx_frame.retry_cnt = 0;
    resend_device->tx_frame.len = 0;
    resend_device->tx_frame.crc = 0;
}
void resend_set(resend_device_t *resend_device)
{
    resend_device->tx_frame.seq = resend_device->rx_frame.seq;
}
int resend_encode(resend_device_t *resend_device, void *out, uint8_t cmd, void* data, uint16_t len)
{
    if(!out ) return -1;
    uint8_t* c  = (uint8_t*)out;
    // header
    c[0] = resend_device->tx_frame.header_0;
    c[1] = resend_device->tx_frame.header_1;
    // seq
    if(cmd != RESEND_CMD_DATA && cmd != RESEND_CMD_ACK && resend_device->tx_frame.retry_cnt == 0)
        resend_device->tx_frame.seq++;

    c[2] = resend_device->tx_frame.seq;
    // cmd
    c[3] = resend_device->tx_frame.cmd = cmd;
    // retry_cnt
    c[4] = resend_device->tx_frame.retry_cnt;
    // len big endian
    c[5] = (uint8_t)((len) & 0xFF);
    c[6] = (uint8_t)((len >> 8) & 0xFF);
    // payload
    if (len > 0 && data) memcpy(&c[7], data, len);
    // compute crc over seq..payload (i.e. bytes p+1 .. p+5+len)
    uint16_t crc = fmav_crc_calculate(&c[2], 5 + len);
    c[7 + len] = (uint8_t)(crc & 0xFF);
    c[7 + len + 1] = (uint8_t)((crc >> 8) & 0xFF);

    return (int)(len + RESEND_MAX_PAYLOAD);
}

int resend_decode(resend_device_t *resend_device, uint8_t c)
{
    static uint16_t frame_crc = 0;
    switch(resend_device->status.c_state)
    {
        case RESEND_IDLE:
            if (c == RESEND_HEADER_0) {
                resend_device->status.c_state = RESEND_HDR;
            } 
            else{
                resend_device->status.c_state = RESEND_IDLE;
            }
            break;
        case RESEND_HDR:
            if (c == RESEND_HEADER_1) {
                resend_device->status.c_state = RESEND_SEQ;
                fmav_crc_init(&frame_crc);
            }else{
                resend_device->status.c_state = RESEND_IDLE;
            }
            break;
        case RESEND_SEQ:
            resend_device->rx_frame.seq = c;
            fmav_crc_accumulate(&frame_crc, c);
            resend_device->status.c_state = RESEND_CMD;
            break;
        case RESEND_CMD:
            resend_device->rx_frame.cmd = c;
            fmav_crc_accumulate(&frame_crc, c);
            resend_device->status.c_state = RESEND_RETRY_CNT;
            break;
        case RESEND_RETRY_CNT:
            resend_device->rx_frame.retry_cnt = c;
            //超过最大允许重传次数
            if(resend_device->rx_frame.retry_cnt > RESEND_MAX_RETRY_CNT)
                resend_device->status.c_state = RESEND_IDLE;
            fmav_crc_accumulate(&frame_crc, c);
            resend_device->status.c_state = RESEND_LEN_1;
            break;
        case RESEND_LEN_1:
            resend_device->rx_frame.len = 0;
            resend_device->rx_frame.len |= c; 
            fmav_crc_accumulate(&frame_crc, c);
            resend_device->status.c_state = RESEND_LEN_2;
            break;
        case RESEND_LEN_2:
            resend_device->rx_frame.len |= (uint16_t)(c << 8);;
            fmav_crc_accumulate(&frame_crc, c);
            if(resend_device->rx_frame.len > 0)
            {
                resend_device->status.data_offset = 0;
                resend_device->status.c_state = RESEND_DATA;
                //超过允许的字节数
                if(resend_device->rx_frame.len > RESEND_DATA_SIZE)
                    resend_device->status.c_state = RESEND_IDLE;
            }else{
                resend_device->status.c_state = RESEND_CRC_1;
            }
                
            break;
        case RESEND_DATA:
            resend_device->rx_frame.payload[resend_device->status.data_offset ++] = c;
            fmav_crc_accumulate(&frame_crc, c);
            if(resend_device->rx_frame.len == resend_device->status.data_offset){
                resend_device->status.data_offset = 0;
                resend_device->status.c_state = RESEND_CRC_1;
            } 
            break;
        case RESEND_CRC_1:
            if((uint8_t)(frame_crc) == c){
                resend_device->status.c_state = RESEND_CRC_2;
            }else{
                printf("crc1 error %02x %02x\r\n", (uint8_t)(frame_crc), c);
                resend_device->status.c_state = RESEND_IDLE;
            }
            break;
        case RESEND_CRC_2:
            if((uint8_t)(frame_crc >> 8 & 0xFF) == c){
                resend_device->status.c_state = RESEND_IDLE;
                resend_device->rx_frame.crc = frame_crc;
                if(resend_device->rx_frame.cmd != RESEND_CMD_DATA && resend_device->rx_frame.cmd != RESEND_CMD_ACK && resend_device->rx_frame.retry_cnt == 0)
                    resend_device->tx_frame.seq++;
                return 0;
            }else{
                printf("crc2 error %02x %02x\r\n", (uint8_t)(frame_crc >> 8 & 0xFF), c);
                resend_device->status.c_state = RESEND_IDLE;
            }
            break;
        default:    
            break;
    }
    return 1;
}
// 目前该处理仍旧存在缺陷，后续可以修改为，每识别出一个命令帧，将完成帧单独存到一个列表缓存中，不然可能存在发送过快，导致协议无法识别的情况
int resend_recv_data(resend_device_t *resend_device, int timeout)
{
    uint8_t data[RESEND_FRAME_SIZE];
    int ret = resend_device->recv(data, RESEND_FRAME_SIZE, timeout);
    if(ret <= 0)
        return -1;
    int ret_later = ret;
    static uint8_t seq_lat = 0;
    while(ret_later --)
    {
        if(!resend_decode(resend_device, data[ret - ret_later - 1]))
        {
            // printf("tx_req %d rx_req %d retry_cnt %d cmd %d\r\n", resend_device->tx_frame.seq, resend_device->rx_frame.seq, resend_device->rx_frame.retry_cnt, resend_device->rx_frame.cmd);

            if(seq_lat == resend_device->rx_frame.seq){
                resend_device->status.resend_flag = 1;
            } else {
                resend_device->status.resend_flag = 0;
            }
            
            resend_device->resend_user_parse(resend_device);
            resend_parse_data(resend_device);

            seq_lat = resend_device->rx_frame.seq;
        }
    }
    return ret;
}

int resend_send_cmd(resend_device_t *resend_device, uint8_t cmd, int timeout)
{
    uint8_t out[RESEND_MAX_PAYLOAD];
    int ret = resend_encode(resend_device, out, cmd, NULL, 0);
    if (ret <= 0) 
        return -1;
    return resend_device->send(out, ret, timeout);
}
int resend_send_data(resend_device_t *resend_device, uint8_t cmd, void* data, uint16_t len, int timeout)
{
    uint8_t *out = malloc(RESEND_MAX_PAYLOAD + len);
    if (!out)
        return -1;

    memcpy(resend_device->tx_frame.payload, data, len);
    
    resend_device->tx_frame.retry_cnt = 0;

    int ret = resend_encode(resend_device, out, cmd, data, len);
    if (ret <= 0) {
        free(out);
        return -1;
    }
    // 初始化ack应答标志位，需等待应答
    resend_device->status.ack_flag = 1;

    while(resend_device->status.ack_flag)
    {
        if(resend_device->tx_frame.retry_cnt)
        {
            //进行重发 ， 重新编码
            ret = resend_encode(resend_device, out, cmd, data, len);
            if (ret <= 0) {
                free(out);
                return -1;
            }
            printf("data retry cnt %d\n", resend_device->tx_frame.retry_cnt);
        }

        ret = resend_device->send(out, ret, 0);
        if(ret < RESEND_MAX_PAYLOAD) {
            free(out);
            return ret;
        }
        
        // 特殊命令以及应答信号不需要等待
        if(cmd == RESEND_CMD_DATA || cmd == RESEND_CMD_ACK)
            resend_device->status.ack_flag = 0;

        resend_device->tx_frame.retry_cnt ++;

        // 接收数据
        uint16_t timeout_lat = timeout + 1;
        while(timeout_lat --)
        {
            if(resend_recv_data(resend_device, 0) > 0)
                break;
            os_thread_sleep(1);
        }
        // 超过允许的等待次数
        if(resend_device->tx_frame.retry_cnt > RESEND_MAX_RETRY_CNT && resend_device->status.ack_flag)
        {
            printf("timeout cnt max\n");
            resend_device->tx_frame.retry_cnt = 0;
            resend_device->status.ack_flag = 0;
            free(out);
            return -1;
        } else if(!resend_device->status.ack_flag){
            free(out);
            return ret;
        }
    }

    free(out);
    return ret;
    // return resend_device->send(out, resend_frame_encode(resend_device, out, data, len), timeout);
} 

void resend_handle_push(resend_device_t *resend_device, uint8_t cmd)
{
    uint8_t next = (resend_device->handle_q_tail + 1) % RESEND_HANDLE_QUEUE_SIZE;
    if(next == resend_device->handle_q_head)    // 队列满,丢弃本条(深度足够,正常不会触发)
        return;
    resend_device->handle_queue[resend_device->handle_q_tail] = cmd;
    resend_device->handle_q_tail = next;
}

uint8_t resend_handle_pop(resend_device_t *resend_device)
{
    if(resend_device->handle_q_head == resend_device->handle_q_tail)
        return 0;
    uint8_t cmd = resend_device->handle_queue[resend_device->handle_q_head];
    resend_device->handle_q_head = (resend_device->handle_q_head + 1) % RESEND_HANDLE_QUEUE_SIZE;
    return cmd;
}

int resend_parse_data(resend_device_t *resend_device)
{
    switch(resend_device->rx_frame.cmd){
        case RESEND_CMD_DATA:
            break;
        case RESEND_CMD_ACK:
            printf("ACK\n");
            resend_device->status.ack_flag = 0;
            break;
        case RESEND_CMD_PARAM:
            resend_set(resend_device);
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            break;
        case RESEND_CMD_GET_PARAM:
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            resend_handle_push(resend_device, RESEND_CMD_GET_PARAM);
            resend_device->status.ack_flag = 0;// 无需应答
            break;
        case RESEND_CMD_SET_PARAM:
            break;
        case RESEND_CMD_DATA_ACK:
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            break;
        case RESEND_CMD_GET_MAC:
            resend_handle_push(resend_device, RESEND_CMD_GET_MAC);
            break;
        case RESEND_CMD_OTA_GET_PARAM:
            //针对OTA的应答
            resend_device->status.ack_flag = 0;
            break;
        case RESEND_CMD_OTA_START:
            resend_handle_push(resend_device, RESEND_CMD_OTA_GET_PARAM);  //发送OTA开始标志位后，会自动请求ISP参数
            break;
        case RESEND_CMD_OTA_DATA:
            break;
        case RESEND_CMD_OTA_END:
            break;
        case RESEND_CMD_FC_ISP_GET_PARAM:
            //针对ISP的应答
            resend_device->status.ack_flag = 0;
            break;
        case RESEND_CMD_FC_ISP_START:
            resend_handle_push(resend_device, RESEND_CMD_FC_ISP_GET_PARAM);  //发送ISP开始标志位后，会自动请求ISP参数
            break;
        case RESEND_CMD_FC_ISP_DATA:
            break;
        case RESEND_CMD_FC_ISP_END:
            break;
        case RESEND_CMD_FC_USB_ON:
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            break;
        case RESEND_CMD_GET_CONN_CFG:
            resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
            resend_handle_push(resend_device, RESEND_CMD_GET_CONN_CFG);
            resend_device->status.ack_flag = 0;// 无需应答
            break;
        case RESEND_CMD_SET_CONN_CFG:
            break;
        default:
            break;
    }
    return 0;
}


/**********************初始化示例****************************/
// int resend_send(void* data, uint16_t len, int timeout)
// {
//     return app_device_write(&sertrf.device, data, len);
// }
// int resend_recv(void* data, uint16_t len, int timeout)
// {
//     return ret;
// }
// int resend_get_length(void)
// {
//     return app_device_get_rx_length(&sertrf.device);
// }
// // 识别协议后的回调函数
// void resend_user_parse(void *resend_device) 
// {
//     resend_device_t* resend_parse = (resend_device_t*)resend_device;
//     switch(resend_parse->rx_frame.cmd)
//     {
//         // 目前我要这个数据没有作用，只是预留接口
//         case RESEND_CMD_OTA_GET_PARAM:
//             // 因为我们RESEND_CMD_OTA_START的时候发送了请求，但是APP发送RESEND_CMD_OTA_GET_PARAM该命令回来就相当于应答了，所以要清除应答标志位
//             resend_device->status.ack_flag = 0;
//              if(sizeof(ota_parm_t) != resend_parse->rx_frame.len)
//             {
//                 SYS_LOG_DBG("RESEND_CMD_OTA_GET_PARAM len error\r\n");
//             }
//             // 收到数据数据存储打印
//             ota_parm_t* ota_parm = (ota_parm_t*)resend_parse->rx_frame.payload;
//             SYS_LOG_DBG("RESEND_CMD_OTA_GET_PARAM %d\n", ota_parm->ota_file_size);
//             // 应答信号发送
//             resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
//             break;
//         case RESEND_CMD_OTA_START: // APP只发送了该命令，没有带任何数据，只需要初始化完后回应ACK
//             // OTA初始化
//             if (esp_ota_begin(otau->update, OTA_SIZE_UNKNOWN, &otau->ota_handle) != ESP_OK) {
//                 SYS_LOG_ERR("esp_ota_begin failed!");
//                 return 1;
//             }
//             resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
//             // 发送OTA参数请求命令
//             typedef struct 
//             {
//                 uint32_t ota_file_size;
//             }ota_parm_t;
//             ota_parm_t ota_parm;
//                 resend_send_data(&resend_device, RESEND_CMD_OTA_GET_PARAM, &ota_parm, sizeof(ota_parm_t), 1000);
//             break;
//         case RESEND_CMD_OTA_DATA:
//             //收到数据sertrf.resend_device.rx_frame.payload 和数据大小sertrf.resend_device.rx_frame.len
//             // 如果使用的是ESP的库那么将该数据直接调用库写入
//             esp_err_t err = esp_ota_write(otau->ota_handle, sertrf.resend_device.rx_frame.payload, sertrf.resend_device.rx_frame.len);
//             if (err != ESP_OK) {
//                 break;
//             }
//             // 应答信号发送
//             resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
//             break;
//         case RESEND_CMD_OTA_END:
//             // OTA结束
//             if (esp_ota_end(otau->ota_handle) != ESP_OK) {
//                 SYS_LOG_ERR("esp_ota_end failed!");
//                 return 1;
//             }
//             // 设置下次启动跳转分区
//             if (esp_ota_set_boot_partition(otau->update) != ESP_OK) {
//                 SYS_LOG_ERR("esp_ota_set_boot_partition failed!");
//                 return 1;
//             }
//             // 应答信号发送
//             resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
//             esp_restart();
//             break;
//         default:
//             break;
//     }
// }
// resend_device_t resend_device;
// int main()
// {
//     resend_init(&resend_device, resend_send, resend_recv, resend_get_length,resend_user_parse);
// }
///*********************主要使用函数****************************/
// 需要应答的命令收到后发送
// resend_send_cmd(resend_device, RESEND_CMD_ACK, 0);
// 放置在接收循环中自动读取数据并解析
// resend_recv_data(&resend_device, 0);
// 发送需要应答的数据
// resend_send_data(&resend_device, RESEND_CMD_GET_PARAM, &sertrf_stauct, sizeof(sertrf_stauct_t), 1000);
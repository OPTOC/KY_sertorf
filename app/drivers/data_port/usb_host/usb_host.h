#ifndef __USB_HOST_H__
#define __USB_HOST_H__



int usb_host_init(void* arg);

sb_data_port_t *usbport_bind(os_work_t *rx_resume_work);

int DFU_firmware_upgrade_start(void);
void fine_usb_device_host(void);

// 获取当前已连接兼容设备的 VID/PID(未连接返回 0),用于区分机型
uint16_t usb_host_get_connected_vid(void);
uint16_t usb_host_get_connected_pid(void);
#endif
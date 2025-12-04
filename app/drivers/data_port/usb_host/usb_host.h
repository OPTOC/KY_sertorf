#ifndef __USB_HOST_H__
#define __USB_HOST_H__



int usb_host_init(void* arg);

sb_data_port_t *usbport_bind(os_work_t *rx_resume_work);

int DFU_firmware_upgrade_start(void);
void fine_usb_device_host(void);
#endif
#ifndef __USB_HOST_H__
#define __USB_HOST_H__




int usb_host_init(void);

sb_data_port_t *usb_cdc_bind(os_work_t *rx_resume_work);
#endif
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
typedef struct { uint32_t tx_buffer_size,rx_buffer_size; } usb_serial_jtag_driver_config_t;
#define USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT() ((usb_serial_jtag_driver_config_t){256,256})
esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t *);
bool usb_serial_jtag_is_driver_installed(void);
int usb_serial_jtag_read_bytes(void *,unsigned,unsigned);
int usb_serial_jtag_write_bytes(const void *,size_t,unsigned);

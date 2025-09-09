#pragma once

#include "driver/usb_serial_jtag.h" 
//#include "hal/usb_serial_jtag_ll.h" additional control

constexpr int _jtag_buffer_size_rx = 1*1024;
constexpr int _jtag_buffer_size_tx = 32*1024;

void setup_cdc() {
    usb_serial_jtag_driver_config_t usb_serial_jtag_config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    usb_serial_jtag_config.rx_buffer_size = _jtag_buffer_size_rx;
    usb_serial_jtag_config.tx_buffer_size = _jtag_buffer_size_tx;
    ESP_ERROR_CHECK( usb_serial_jtag_driver_install(&usb_serial_jtag_config) );
}

int send_cdc(void* data, size_t bytes) {
    return usb_serial_jtag_write_bytes(data, bytes, 0);
}
#pragma once

#include "driver/uart.h"

constexpr uart_port_t _uart_num = UART_NUM_0;
//constexpr int _baudrate = UART_BITRATE_MAX;
constexpr int _uart_buffer_size_rx = 1*1024;
constexpr int _uart_buffer_size_tx = 8*1024;
constexpr int _queue_size = 5;
static QueueHandle_t uart0_queue;


void setup_uart() {
    uart_config_t uart_config = {
        .baud_rate = _BAUDRATE,
        .data_bits           = UART_DATA_8_BITS,
        .parity              = UART_PARITY_DISABLE,
        .stop_bits           = UART_STOP_BITS_1,
        .flow_ctrl           = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk          = ESPIQ_UART_SOURCE_CLK,
        .flags = {
            .allow_pd            = 0,      // same as “false”
            .backup_before_sleep = 0,      // explicit—even if deprecated
        }
    };

    uart_param_config(_uart_num, &uart_config);
    ESP_ERROR_CHECK( uart_set_pin(UART_NUM_0, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) );
    ESP_ERROR_CHECK( uart_driver_install(_uart_num, _uart_buffer_size_rx, _uart_buffer_size_tx, _queue_size, &uart0_queue, 0) );
    //uart_set_baudrate(_uart_num, _baudrate); //can be changed at runtime
}


int send_uart(void* data, size_t size) {
    return uart_write_bytes(_uart_num, data, size);
}

int recv_uart(void* buf, uint32_t size) {
    return uart_read_bytes(_uart_num, buf, size, pdMS_TO_TICKS(20));
}
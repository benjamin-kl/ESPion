#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
//#include "esp_spi_flash.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "nvs_flash.h"

#define _BAUDRATE 115200 //for UART
#include "../../_components/comms_cdc_component.h"
#include "../../_components/comms_uart_component.h"
#include "../../_components/input_component.h"


//choose one or both //////////
//#define USE_UART
#define USE_CDC
///////////////////////////////

void st_serial_send(void* v) {
    int bytes = 4*1024;
    char zeros[bytes];
    memset(zeros, '0', bytes);
    while(true) {
#ifdef USE_UART
        send_uart(zeros, bytes);
#endif
#ifdef USE_CDC
        send_cdc(zeros,bytes);
#endif
        vTaskDelay(1 / portTICK_PERIOD_MS);
    }
}

extern "C" void app_main(void) {
#ifdef USE_UART
    setup_uart();
#endif
#ifdef USE_CDC
    setup_cdc();
#endif
    xTaskCreate(&st_serial_send, "serialSend", 4*4096, NULL, tskIDLE_PRIORITY, NULL);
    //input_loop();
    while(true) {
        vTaskDelay(100 / portTICK_PERIOD_MS);
    }
}

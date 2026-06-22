// CONFIG START -->          /////////////////////////////

// COMMUNICATION WITH DEVICE /////////////////////////////
// choose uart, cdc or both                             //
//#define USE_UART //data over usb port marked "uart"   //
#define USE_CDC  //data over usb port marked "usb"      //
//////////////////////////////////////////////////////////

// UART parameters           /////////////////////////////
// only relevant if the UART port is actually used.     //
// common bridges:                                      //
// CP2102 (AzDelivery ESP32-WROOM32 board)              //
// CP2102N (Espressif ESP32-(C6/S3) DevKitC)            //
//#define _BAUDRATE 115200 // safe for most boards      //
#define _BAUDRATE 921600 // max for CP2102 bridge       //
//#define _BAUDRATE 3000000 // max for CP2102N bridge   //
//////////////////////////////////////////////////////////

// <-- CONFIG END            /////////////////////////////


#include <sdkconfig.h>
#ifdef CONFIG_IDF_TARGET_ESP32
#undef USE_UART
#undef USE_CDC
#define USE_UART
#endif

//#ifndef CONFIG_ESP_WIFI_CSI_ENABLED
//#error "CONFIG_ESP_WIFI_CSI_ENABLED must be enabled in sdkconfig"
//#endif

#include <cstring>
#include <stdio.h>
#include <algorithm>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "csilogger_types.h"

#include "../../_components/nvs_component.h"
#include "../../_components/time_component.h"
#include "../../_components/input_component.h"
#include "../../_components/csi_component.h"

#ifdef USE_CDC
#include "../../_components/comms_cdc_component.h"
#endif
#ifdef USE_UART
#include "../../_components/comms_uart_component.h"
#endif


constexpr int MAX_SERIAL_BUFFER_SIZE = 4000; // this is a soft limit

MacWhitelist csi_mac_pair_whitelist;
std::vector<int8_t> serial_csi_buffer;
TaskHandle_t wifi_tx_task_handle     = NULL;
TaskHandle_t serial_send_task_handle = NULL;



void config_print(const CsiLoggerConfig& cfg) {
    printf("ESP32 CSI Tool\n");
    printf("-----------------------\n");
    printf("IDF_VER: %s\n", IDF_VER);
    printf("mode: %d\n", cfg.mode);
    printf("wifi_bandwidth: %d\n", cfg.wifi_bandwidth);
    printf("wifi_channel: %d\n", cfg.wifi_channel);
    printf("wifi_channel_secondary: %d\n", cfg.wifi_channel_secondary);
    printf("\n");
}


void wifi_send_task(void* discard) {
    // transmits a wifi frame (so other devices can log csi)
    while(true) {
        //documentation https://github.com/espressif/esp-idf/blob/master/docs/en/api-guides/wifi.rst#wi-fi-80211-packet-send
        //last argument true for system sequence number
        esp_wifi_80211_tx(WIFI_IF_STA, dummy_packet, sizeof(dummy_packet), true);
        vTaskDelay(pdMS_TO_TICKS(10)); // Adjust rate; prevents CPU starve & watchdog.
    }
}


void serial_send_task(void* discard) {
    //transmits logged csi data over serial.
    //csi data is constantly being added to the rtos queue by the wifi csi callback
    //we receive this data, filter it and pass it on to the serial bus
    while(true) {
        if (csi_queue == NULL || csi_queue_packet_size <= 0) {
            // Queue or packet invalid. Delaying and moving on.
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        // buffer to hold one element (= csi header + csi data)
        std::vector<int8_t> csi_packet_from_queue(csi_queue_packet_size);

        // receive from queue until empty or local buffer is full
        while (serial_csi_buffer.size() < MAX_SERIAL_BUFFER_SIZE && xQueueReceive(csi_queue, csi_packet_from_queue.data(), 0) == pdTRUE) {
            
            // deserialize our own header for filtering (header is at the beginning of queue packet)
            CsiDataHeader header(csi_packet_from_queue.data());

            // filter by source and dst mac
            if (csi_mac_pair_whitelist.size() > 0) {
                if (!mac_pair_check_whitelist(header.smac, header.dmac, csi_mac_pair_whitelist)) {
                    // no match, skip this csi packet
                    continue;
                }
            }

            // set total packet size
            header.packet_len = header.len + CSI_HEADER_SIZE;

            // serialize the header for transmission
            const int8_t* header_bytes = reinterpret_cast<const int8_t*>(&header);
            serial_csi_buffer.insert(serial_csi_buffer.end(), header_bytes, header_bytes + CSI_HEADER_SIZE);

            // insert csi data into tx buffer (we need to skip the header)
            auto start_it = csi_packet_from_queue.begin();
            std::advance(start_it, CSI_HEADER_SIZE);
            serial_csi_buffer.insert(serial_csi_buffer.end(), start_it, csi_packet_from_queue.end());
        }

        // either the queue was empty or our write buffer is full
        int bytes_to_send = serial_csi_buffer.size();
        if (bytes_to_send > 0) {
            //write buffer is full, so we transmit

#ifdef USE_UART
            send_uart(serial_csi_buffer.data(), bytes_to_send);
#endif
#ifdef USE_CDC
            send_cdc(serial_csi_buffer.data(), bytes_to_send);
#endif

            // all data was posted to the write functions. If the USB is bottlenecked, some data will be dropped.
            // we accept this, because we want fresh csi and accept the loss of stale csi data
            serial_csi_buffer.clear();
        }
        vTaskDelay(5 / portTICK_PERIOD_MS);
    }
}



void apply_config(const CsiLoggerConfig& cfg, bool hot_start) {
    //applies config to device (hot start: device is already initialized with an old config)

    if (hot_start) {
        pause_acquisition = true;

        if (serial_send_task_handle != NULL && eTaskGetState(serial_send_task_handle) != eSuspended) {
            vTaskSuspend(serial_send_task_handle);
        }

        if (wifi_tx_task_handle != NULL) {
            vTaskDelete(wifi_tx_task_handle);
            wifi_tx_task_handle = NULL;
        }
        ESP_ERROR_CHECK(esp_wifi_stop());

        deinit_csi();
    }

    wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM)); 
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    wifi_interface_t wifi_if = WIFI_IF_STA;
    if (cfg.mode == cfg.ActiveAP) {
        wifi_if = WIFI_IF_AP;
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    } else {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    }
    //ESP_ERROR_CHECK(esp_wifi_set_protocol(wifi_if,WIFI_PROTOCOL_LR));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_bandwidth(wifi_if, cfg.wifi_bandwidth));

    //filter everything but data packets, because only these
    //contain training fields (bklein: to my understanding)


    // enable sniffer only if not in full speed transmit mode to avoid impact
    if (cfg.mode != cfg.ActiveFREE) {
        ESP_ERROR_CHECK(esp_wifi_set_promiscuous(true));
        const wifi_promiscuous_filter_t filt = {
            .filter_mask = WIFI_PROMIS_FILTER_MASK_DATA
        };
        ESP_ERROR_CHECK(esp_wifi_set_promiscuous_filter(&filt));
    } else {
        //deinit csi, might have been active in previous config
        ESP_ERROR_CHECK(esp_wifi_set_csi(false));
        ESP_ERROR_CHECK(esp_wifi_set_promiscuous(false));
    }
    

    if (cfg.wifi_bandwidth == WIFI_BW_HT40) {
        ESP_ERROR_CHECK(esp_wifi_set_channel(cfg.wifi_channel, cfg.wifi_channel_secondary));
    } else {
        ESP_ERROR_CHECK(esp_wifi_set_channel(cfg.wifi_channel, WIFI_SECOND_CHAN_NONE));
    }

    //for some reason, WIFI_PHY_RATE_MAX doesn't work. MCS7_SGI should be the highest rate
    ESP_ERROR_CHECK(esp_wifi_config_80211_tx_rate(wifi_if, WIFI_PHY_RATE_MCS7_SGI));

    if (cfg.mode == cfg.ActiveSTA) {
        //todo STA init
    }
    
    if (cfg.mode == cfg.ActiveAP) {
        //todo AP init
    }

    if (cfg.mode == cfg.ActiveFREE) {
        xTaskCreate(&wifi_send_task, "wifiSend", 4096, NULL, tskIDLE_PRIORITY, &wifi_tx_task_handle);
        vTaskSuspend(wifi_tx_task_handle);
    }
    
    if (cfg.mode != cfg.ActiveFREE) {
        init_csi(cfg);


        if (serial_send_task_handle == NULL) {
            if(xTaskCreate(&serial_send_task, "serialSend", 10*4096, NULL, tskIDLE_PRIORITY, &serial_send_task_handle) != pdPASS) {
                 serial_send_task_handle = NULL; // Ensure handle is NULL on failure
            }
        } else if (eTaskGetState(serial_send_task_handle) == eSuspended) {
            vTaskResume(serial_send_task_handle);
        }
    } else { // ActiveFREE mode (Transmit)
        // Ensure serial_send_task is suspended if it exists and we are now in ActiveFREE
        if (serial_send_task_handle != NULL && eTaskGetState(serial_send_task_handle) != eSuspended) {
            vTaskSuspend(serial_send_task_handle);
        }
    }


}

void wifi_transmit_frame_n_times_task(void* pvParameters) {

    n_transmit_task_config* cfg = static_cast<n_transmit_task_config*>(pvParameters);
    uint8_t packet[sizeof(dummy_packet)];
    std::memcpy(packet, dummy_packet, sizeof(dummy_packet));
    std::memcpy(packet + 4,  &cfg->mac_dst, 6);
    std::memcpy(packet + 10, &cfg->mac_src, 6);
    std::memcpy(packet + 16, &cfg->mac_src, 6); // BSSID typically SA in ad-hoc/monitor or a specific AP

    if (cfg->start_at_us != 0) {
        uint64_t now = get_time();
        if (cfg->start_at_us > now + 60ULL * 1000000ULL) {
            ESP_LOGE("TX", "start_at_us is more than 60s in the future — clock sync likely invalid, aborting transmission");
            vTaskDelete(NULL);
            return;
        }
        while (get_time() < cfg->start_at_us) {
            taskYIELD();
        }
    }

    for (int i = 0; i < cfg->n_reps; ++i) {
        // Check if the global mode is still ActiveFREE before each transmission
        if (cfg.mode != CsiLoggerConfig::OperatingMode::ActiveFREE) break;

        esp_err_t tx_err = esp_wifi_80211_tx(WIFI_IF_STA, packet, sizeof(packet), false); // false: no WiFi layer ACK needed for these packets
        if (tx_err != ESP_OK) {
            // Depending on error, might break or continue
            if (tx_err == ESP_ERR_WIFI_NOT_STARTED || tx_err == ESP_ERR_WIFI_IF) {
                break;
            }
        }

        if (cfg->pause_ms > 0) {
            vTaskDelay(pdMS_TO_TICKS(cfg->pause_ms));
        } else {
            taskYIELD(); // If no pause, yield to allow other tasks (like command processing)
        }
    }

    vTaskDelete(NULL);
}


extern "C" void app_main(void) {
    // setup storage (maybe persistent config in the future)
    nvs_init();

    // Create event loop
    esp_err_t event_loop_ret = esp_event_loop_create_default();
    if (event_loop_ret != ESP_OK && event_loop_ret != ESP_ERR_INVALID_STATE) { // ESP_ERR_INVALID_STATE means already created
        // Consider a more graceful shutdown or restart if possible, but for now, just return.
        return; 
    }

    // setup comms with pc
#ifdef USE_CDC
    setup_cdc();
#endif
#ifdef USE_UART
    setup_uart();
#endif

    // apply device config
    CsiLoggerConfig cfg;
    apply_config(cfg, false);

    // time sync rtt stamp (set to 0x111...1 if invalid)
    uint64_t init_time = ~uint64_t(0);

    // listen for commands from pc
    Command command = Command::NOP;
    uint8_t commandData[COMMAND_PACKET_SIZE - 4 - 1];
    while(true) {
        check_for_incoming_command(command, commandData);
        switch(command)
        {
        case ChangeWifiChannel: {
            uint8_t new_channel = commandData[0];
            if (new_channel > 14 || new_channel < 1) break;

            cfg.wifi_channel = new_channel;
            ESP_ERROR_CHECK(esp_wifi_set_channel(cfg.wifi_channel, cfg.wifi_channel_secondary));
            ack_command(command, commandData);
            break;
        }
        case WhitelistAddMacPair: {
            MacAddr newSrcMac;
            MacAddr newDstMac;
            std::memcpy(newSrcMac.data(), commandData, 6);
            std::memcpy(newDstMac.data(), commandData + 6, 6);
            csi_mac_pair_whitelist.push_back({newSrcMac, newDstMac});
            ack_command(command, commandData);
            break;
        }
        case WhitelistClear: {
            csi_mac_pair_whitelist.clear();
            ack_command(command, commandData);
            break;
        }
        case PauseAcquisition: {
            pause_acquisition = true;
            ack_command(command, commandData);
            break;
        }
        case UnpauseAcquisition: {
            pause_acquisition = false;
            ack_command(command, commandData);
            break;
        }
        case PauseWifiTransmit: {
            if (wifi_tx_task_handle != NULL) {
                // Only suspend if it's not already suspended to avoid issues and for cleaner logs
                if (eTaskGetState(wifi_tx_task_handle) != eSuspended) { 
                    vTaskSuspend(wifi_tx_task_handle);
                }
            }
            ack_command(command, commandData);
            break;
        }
        case UnpauseWifiTransmit:{
            if (wifi_tx_task_handle != NULL) {
                if (cfg.mode == CsiLoggerConfig::OperatingMode::ActiveFREE) {
                    if (eTaskGetState(wifi_tx_task_handle) == eSuspended) { 
                        vTaskResume(wifi_tx_task_handle);
                    }
                }
            }
            ack_command(command, commandData);
            break;
        }
        case ApplyDeviceConfig: {
            cfg.mode = static_cast<CsiLoggerConfig::OperatingMode>(commandData[0]);
            if (commandData[1] == 0x00)
                cfg.wifi_bandwidth = WIFI_BW_HT20;
            if (commandData[1] == 0x01) {
                cfg.wifi_bandwidth = WIFI_BW_HT40;
                if (commandData[2] == 0x00)
                    cfg.wifi_channel_secondary = WIFI_SECOND_CHAN_NONE;
                if (commandData[2] == 0x01)
                    cfg.wifi_channel_secondary = WIFI_SECOND_CHAN_BELOW;
                if (commandData[2] == 0x02)
                    cfg.wifi_channel_secondary = WIFI_SECOND_CHAN_ABOVE;
            }
            if (commandData[3] == 0x00)
                cfg.csi_selection = cfg.WIFI_CSI_L_LTF;
            if (commandData[3] == 0x01)
                cfg.csi_selection = cfg.WIFI_CSI_HT_LTF;
            cfg.experimental_csi_scaling = commandData[4];

            apply_config(cfg, true);
            //config_print(cfg);
            ack_command(command, commandData);
            break;
        }
        case WifiTransmitCustomFrame: {
            // static to keep in mem for task
            static n_transmit_task_config ntt_cfg;
            std::memcpy(&ntt_cfg.mac_dst,     commandData + 0,  6);
            std::memcpy(&ntt_cfg.mac_src,     commandData + 6,  6);
            std::memcpy(&ntt_cfg.n_reps,      commandData + 12, 4);
            std::memcpy(&ntt_cfg.pause_ms,    commandData + 16, 4);
            std::memcpy(&ntt_cfg.start_at_us, commandData + 20, 8);

            if (xTaskCreate(&wifi_transmit_frame_n_times_task, "customTxBurst", 4096, &ntt_cfg, tskIDLE_PRIORITY + 3, NULL) != pdPASS) {
                delete ntt_cfg; // Clean up memory if task creation fails
            }

            ack_command(command, commandData);
            break;
        }
        case SynchronizeTimeInit: {
            init_time = get_time();
            ack_command(command, commandData);
            break;
        }
        case SynchronizeTimeApply: {
            {
                //ensure init_time is valid (= SynchronizeTimeInit was called before)
                if (init_time != ~uint64_t(0)) {
                    uint64_t reply_received_time = get_time();
                    uint64_t server_time = *reinterpret_cast<uint64_t *>(commandData);
                    uint64_t rtt = reply_received_time - init_time;
                    set_time(server_time + rtt / 2);
                    ack_command(command, commandData);
                }
            }
            break;
        }
        case NOP: {
            break;
        }
        }


        if (command != Command::NOP) { // Only reset if it was a non-NOP command that was processed
             command = Command::NOP; 
        }

        vTaskDelay(pdMS_TO_TICKS(10 / portTICK_PERIOD_MS)); // Yield to other tasks
    }
}

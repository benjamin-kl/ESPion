#pragma once

#define FILTER_INVALID_CSI false //<- filter csi data the ESP32 marked as partially flawed

#include <vector>
#include <cstring>
#include <sstream>
#include <iostream>
#include <deque>
#include "time_component.h"
#include "math.h"

bool pause_acquisition = true;

int csi_queue_packet_size = -1;                  // The size of the packet we use to pass CSI from CB serial task
constexpr int csi_queue_max_num_packets = 100;   // Size of queue used to pass CSI from Cb to serial task
QueueHandle_t csi_queue;                         // Queue handle. Will be written to in CSI callback

using MacAddr = std::array<uint8_t, 6>;   // Mac Address Typedef

/*!
 * Whitelist is used to define which mac addresses (from the WiFi packet header) to filter for.
 * Filtering is based on a pair of (Source Mac Address, Destination Mac Address).
 */
using MacWhitelist = std::vector<std::pair<MacAddr, MacAddr>>;

bool mac_pair_check_whitelist(
    // checks if a pair of MACs is found in the whitelist, used to filter packets
    uint8_t const (&mac_src)[6],
    uint8_t const (&mac_dst)[6],
    MacWhitelist const & whitelist
)
{
    for (auto const& pair : whitelist) {
        auto const& whitelist_src = pair.first;
        auto const& whitelist_dst = pair.second;
        
        bool src_match = std::equal(std::begin(mac_src), std::end(mac_src), whitelist_src.begin());
        bool dst_match = std::equal(std::begin(mac_dst), std::end(mac_dst), whitelist_dst.begin());

        if (src_match && dst_match) {
            return true;
        }
    }
    
    return false;
}

void _wifi_csi_cb(void *ctx, wifi_csi_info_t *csi_i)
{

    if (pause_acquisition)
        return;

    if (FILTER_INVALID_CSI && csi_i->first_word_invalid)
        return;

    // copy the data from the callback type (which contains unnecessary data) into our own header format
    uint64_t timestamp    = get_time();
    int8_t rssi           = csi_i->rx_ctrl.rssi;
    uint16_t csi_data_len = csi_i->len;

    CsiDataHeader csi_header;

    // when set to 40 MHz, esp lets through 20 MHz csi. so maybe filter?
    // bool cwb = csi_i->rx_ctrl.cwb;
    
#ifdef CONFIG_IDF_TARGET_ESP32S3
    // try to get agc gain -> will only work for ESP32S3
    // this is a hack of the worst kind and might catch on fire at any given moment.
    // but its the only way to get this value, since it's an unnamed bitfield
    // it is not even mentioned in the API docs
    // it will likely break on every esp-idf update, when the rx_ctrl struct layout is changed
    // offset 168 bit = 21 byte (reverse engineered from a forum post)
    // type size 48B (tested) -> no padding, 168/8=21 is the correct offset for ESP32S3
    constexpr int AGC_OFFSET = 21;
    const uint8_t *base_ptr = (const uint8_t *)&csi_i->rx_ctrl;
    const uint32_t *unnamed24_ptr = (const uint32_t *)(base_ptr + AGC_OFFSET);
    // Dereference and mask the value to get the lower 24 bits
    uint32_t unnamed_24 = *unnamed24_ptr & 0xFFFFFF;
    uint8_t agc_gain = (unnamed_24 >> 16) & 0xFF;
    uint8_t fft_gain = (unnamed_24 >> 8) & 0xFF;
#else
    uint8_t agc_gain = 0u;
    uint8_t fft_gain = 0u;
#endif
    

    std::memcpy(&csi_header.timestamp, &timestamp,     8);
    std::memcpy(&csi_header.smac,      &csi_i->mac,    6);
    std::memcpy(&csi_header.dmac,      &csi_i->dmac,   6);
    std::memcpy(&csi_header.rx_seq,    &csi_i->rx_seq, 2);
    std::memcpy(&csi_header.rssi,      &rssi,          1);
    std::memcpy(&csi_header.agc_gain,  &agc_gain,      1);
    std::memcpy(&csi_header.fft_gain,  &fft_gain,      1);
    std::memcpy(&csi_header.len,       &csi_data_len,  2);


    // buffer to hold header and data
    std::vector<int8_t> buffer(CSI_HEADER_SIZE + csi_data_len);

    // serialize our header and put it in a buffer
    std::memcpy(buffer.data(), &csi_header, CSI_HEADER_SIZE);

    // append the csi data to the buffer
    std::memcpy(buffer.data() + CSI_HEADER_SIZE, csi_i->buf, csi_data_len);
    
    //this returns after 0 ticks if queue is full
    xQueueSendToBack(csi_queue, buffer.data(), 0);
}

void init_csi(CsiLoggerConfig cfg)
{
    // Either 64 or 128 complex CSI values 
    csi_queue_packet_size = CSI_HEADER_SIZE + 64 * 2;
    if (cfg.wifi_bandwidth == WIFI_BW_HT40 && cfg.csi_selection == cfg.WIFI_CSI_HT_LTF)
        csi_queue_packet_size = CSI_HEADER_SIZE + 128 * 2;

    csi_queue = xQueueCreate(csi_queue_max_num_packets, csi_queue_packet_size);
    //xQueueCreate returns 0 if e.g. numElements is too large (memory constraint)
    assert(csi_queue != NULL);

    ESP_ERROR_CHECK(esp_wifi_set_csi(1));

#ifdef CONFIG_SOC_WIFI_HE_SUPPORT
        wifi_csi_config_t configuration_csi = 
        {
            // @See: https://github.com/espressif/esp-idf/blob/master/components/esp_wifi/include/esp_wifi_he_types.h#L65
            .enable = 1,
            .acquire_csi_legacy = cfg.csi_selection == cfg.WIFI_CSI_L_LTF,
            .acquire_csi_ht20 = cfg.csi_selection == cfg.WIFI_CSI_HT_LTF,
            .acquire_csi_ht40 = cfg.csi_selection == cfg.WIFI_CSI_HT_LTF,
            .acquire_csi_su = 0,
            .acquire_csi_mu = 0,
            .acquire_csi_dcm = 0,
            .acquire_csi_beamformed = 0,
            .acquire_csi_he_stbc = 0,
            .val_scale_cfg = std::min(static_cast<uint8_t>(3), cfg.experimental_csi_scaling),
            .dump_ack_en = 0,
            .reserved = 0
        };
#else
        wifi_csi_config_t configuration_csi = 
        {
            // @See: https://github.com/espressif/esp-idf/blob/master/components/esp_wifi/include/local/esp_wifi_types_native.h#L96
            .lltf_en = cfg.csi_selection == cfg.WIFI_CSI_L_LTF,
            .htltf_en = cfg.csi_selection == cfg.WIFI_CSI_HT_LTF,
            .stbc_htltf2_en = 0,
            .ltf_merge_en = 0,
            .channel_filter_en = 0, //what does this do >exactly< (smoothes adjacent carriers) (default 1)
            .manu_scale = cfg.experimental_csi_scaling == 0x01 ? true : false, // false = "automatic scaling" (not further explained in docs)
            .shift = 0,
            .dump_ack_en = 0
        };
#endif
        ESP_ERROR_CHECK(esp_wifi_set_csi_config(&configuration_csi));
        ESP_ERROR_CHECK(esp_wifi_set_csi_rx_cb(&_wifi_csi_cb, NULL));
}

void deinit_csi() {
    if (csi_queue != NULL)
        vQueueDelete(csi_queue);
}
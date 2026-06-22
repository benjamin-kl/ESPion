#pragma once

#include <vector>
#include <string>
#include <cstring>
#include <algorithm>
#include "esp_wifi.h"

#include "time_component.h"
#include "comms_uart_component.h"
#include "comms_cdc_component.h"

enum Command : uint8_t {
    NOP                     = 0x00,
    ChangeWifiChannel       = 0x01,
    WhitelistAddMacPair     = 0x02,
    WhitelistClear          = 0x03,
    PauseAcquisition        = 0x04,
    UnpauseAcquisition      = 0x05,
    ApplyDeviceConfig       = 0x06,
    PauseWifiTransmit       = 0x07,
    UnpauseWifiTransmit     = 0x08,
    WifiTransmitCustomFrame = 0x09,
    SynchronizeTimeInit     = 0x0a,
    SynchronizeTimeApply    = 0x0b
};

/*
COMMAND FORMAT
    000 || 0xc3 | 0xc3 | 0xc3 | 0xc3  || 031 (magic bytes)
    032 || CMD  |(DATA)|(DATA)|(DATA) || 063
    064 || ... rest of command data

COMMAND REFERENCE

| CMD  | Name                    | Parameters (bytes)                         | Description                                                                 |
|------|-------------------------|--------------------------------------------|-----------------------------------------------------------------------------|
| 0x00 | NOP                     | n/a                                        | No operation                                                                |
| 0x01 | ChangeWifiChannel       | channel (1)                                | Sets the Wi-Fi channel                                                      |
| 0x02 | WhitelistAddMacPair     | SrcMac (6); DstMac (6)                     | Adds a source and destination MAC pair to the whitelist                     |
| 0x03 | WhitelistClear          | n/a                                        | Clears all MAC addresses from the whitelist                                 |
| 0x04 | PauseAcquisition        | n/a                                        | Pauses CSI (Channel State Information) collection                           |
| 0x05 | UnpauseAcquisition      | n/a                                        | Resumes CSI collection                                                      |
| 0x06 | ApplyDeviceConfig       | mode (1); wifi bw (1); abv/blw (1); manu(1)| Changes the ESP's operating mode (Passive/ActiveAP/ActiveSTA/Transmit)      |
| 0x07 | PauseWifiTransmit       | n/a                                        | Pauses Wi-Fi transmission in mode 1 (ActiveFREE)                            |
| 0x08 | UnpauseWifiTransmit     | n/a                                        | Resumes Wi-Fi transmission in mode 1 (ActiveFREE)                           |
| 0x09 | WifiTransmitCustomFrame | dst (6), src (6), n (4), pause (4), start_at_us (8) | Transmits a custom frame 'n' times with 'pause' ms in between; start_at_us=0 means immediately |
*/


char input_buffer[256];
int input_buffer_pointer = 0;

static std::vector<uint8_t> command_packet_buffer;
static const uint8_t command_preamble[] = { 0xc3, 0xc3, 0xc3, 0xc3 };
static const size_t COMMAND_PACKET_SIZE = 128;
uint8_t readBuffer[COMMAND_PACKET_SIZE];

void check_for_incoming_command(Command &ret_command, uint8_t *ret_command_data) {

#ifdef USE_CDC
    int bytesRead = usb_serial_jtag_read_bytes(readBuffer, sizeof(readBuffer), 20 / portTICK_PERIOD_MS); //todo comp
#else
    int bytesRead = recv_uart(readBuffer, sizeof(readBuffer));
#endif

    command_packet_buffer.insert(command_packet_buffer.end(), readBuffer, readBuffer + bytesRead);

    while (command_packet_buffer.size() >= sizeof(command_preamble)) {
        auto it = std::search(command_packet_buffer.begin(), command_packet_buffer.end(), std::begin(command_preamble), std::end(command_preamble));

        if (it == command_packet_buffer.end()) {
            //no preamble found, clear buffer
            command_packet_buffer.clear();
            return;
        } else if (std::distance(it, command_packet_buffer.end()) >= COMMAND_PACKET_SIZE) {
            //Preamble found and there are enough bytes for a full packet
            ret_command = static_cast<Command>(*(it + sizeof(command_preamble)));
            std::memcpy(ret_command_data, &(*it) + sizeof(command_preamble) + 1, COMMAND_PACKET_SIZE - sizeof(command_preamble) - 1);
            command_packet_buffer.erase(command_packet_buffer.begin(), it + COMMAND_PACKET_SIZE);
            return;
        } else {
            //preamble found but not enough bytes for a full packet
            // -> erase data before the preamble
            command_packet_buffer.erase(command_packet_buffer.begin(), it);
            return;
        }
    }
}





struct __attribute__((packed, aligned(1))) AckPacket {
    // data format //////////////////////////////////////
    //
    // 000 (000) || 0xaa | 0xaa | 0xaa | 0xaa || 031 (003)
    // 032 (004) || 0xaa | 0xaa | 0xaa | 0xaa || 063 (007)
    // 064 (008) ||  l   |  l   | CMD  |  D   || 095 (011)
    // 096 || (rest of ack data) ...
    //
    // l total packet length (int16) [also encodes packet type -> ack packet (neg sign)]
    // CMD to acknowledge (uint8)
    // D additional CMD data  (length * uint8)
    /////////////////////////////////////////////////////

    AckPacket() = default;

    AckPacket(Command cmd, uint8_t const *ack_data) {
        this->cmd = cmd;
        std::memcpy(this->ack_data, ack_data, COMMAND_PACKET_SIZE - sizeof(command_preamble) - 1);
    }

    uint64_t ack_preamble = 0xaaaaaaaaaaaaaaaa;
    int16_t packet_len = -static_cast<int16_t>(sizeof(ack_preamble) + sizeof(packet_len) + 1 + (COMMAND_PACKET_SIZE - sizeof(command_preamble) - 1));
    Command cmd;
    uint8_t ack_data[COMMAND_PACKET_SIZE - sizeof(command_preamble) - 1];
};

constexpr int ACK_PACKET_SIZE = sizeof(AckPacket);

void ack_command(Command ack_command, uint8_t const *ack_data) {

    AckPacket ack_packet(ack_command, ack_data);
#ifdef USE_UART
    send_uart(&ack_packet, ACK_PACKET_SIZE);
#endif
#ifdef USE_CDC
    send_cdc(&ack_packet, ACK_PACKET_SIZE);
#endif

}
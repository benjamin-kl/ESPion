# ESP32 CSI Logger

Firmware for extracting CSI from the ESP32

## Building

1. Set target: `idf.py set-target esp32s3` (esp32s3, esp32c6, esp32 are supported and tested, more devices will work but you might need to create a custom sdkconfig.defaults.DEVICE file)
2. Connect ESP32, preferably via USB port marked "USB" (if port marked "UART" is used on S3/C6, adjust macro and baudrate in `main.cc`, refer to [table below](#Tested-Boards). For standard ESP32 or "USB" port (=CDC), no adjustment is needed.)
4. Build and flash: `idf.py flash`
5. Note down serial device file (Unix) / port name (Windows) for this device, which is printed during the flash process. Alternatively, you can use the device manager on Windows, on linux/macos you can use `sudo dmesg | grep tty`.  UART device files will show up as `/dev/ttyUSBn`, CDC device files as `/dev/ttyACMn`. (Windows: both `COMn`, MacOS: `/dev/cu.usbmodem`)

## Using in sensession

1. Create ESP32 config `sensession.devices.esp32.ESP32Config` with serial device file / port name (baudrate only relevant if "UART" USB port used). Use `mode='tx'` if this device is intended to be used for transmitting or `mode='rx'` if you want to receive CSI from this device.
2. Create ESP32 device with this config `sensession.devices.esp32.ESP32`
3. Create ESP32 tool `sensession.tools.esp32.ESP32Tool`, add this device (and more, if you want). Now you can set up a capture, run, stop and reap the data. (see `esp_rx_usrp_tx.py` for example)
- You can also use the ESP to transmit frames, for this look at example `esp_rx_esp_tx.py`
- You can restrict CSI logging to certain MAC addresses, this is also shown in the example file.

## Technical Details

### Operation Mode

The ESP32 can operate in two "modes". Modes can be switched at runtime via USB serial command. When using sensession, selection of the appropriate operating mode is handled automatically according to the provided device config.

1. *Passive*:
    The device collects CSI data from all suitable frames (MAC address filtering) on the current wifi channel and sends the data over USB to the receiver (PC)
2. *ActiveFREE*:
    The device does not log CSI itself but transmits wifi frames on the current wifi channel, either continuously at the maximum possible rate or N times in a defined interval, when instructed to do so via USB serial command.

### Tested Boards

| Board | Controller | UART Bridge | Max Baudrate (datasheet) | USB benchmark result (CDC; UART) | WiFi Tx Benchmark result | Notes |
| ----------- | ----------- | ----------- | ----------- | ----------- | ----------- | ----------- |
| S3 DevKitC | esp32s3 | CP2102N | 3000000 | 3.15 Mbit/s; not tested | 3000 packets/s | no 802.11ax, max cpu clk 240MHz, CDC throughput seems to be lower on some Windows machines |
| C6 DevKitC | esp32c6 | CP2102N | 3000000 | 3.15 Mbit/s; not tested | 6000 packets/s | 802.11ax, max cpu clk 160MHz, CDC throughput seems to be lower on some Windows machines. Important: the official esp-idf for C6 is broken and does not report L-LTF CSI data. It does report HT-LTF CSI data, but this is in the wrong order. We opened an issue in the esp-idf repo that has beed acknowleged by the authors, but not fixed yet.|
| AZDelivery WROOM32 | esp32 | CP2102 | 921600 | n/a; not tested | 1000 packets/s | no 802.11ax, max cpu clk 240MHz|

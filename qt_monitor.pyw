#bklein 2024

import sys
import threading
import time
import datetime
import os
import serial
import serial.tools.list_ports
import struct

from PyQt5.QtWidgets import (
    QApplication, QMainWindow, QLabel, QComboBox, QLineEdit, QPushButton,
    QGridLayout , QWidget, QMessageBox, QSizePolicy, QFrame
)
from PyQt5.QtCore import Qt, QRect


class ClickableComboBox(QComboBox):
    def __init__(self, parent=None, a=None):
        super().__init__(parent)
        self.a = a
        
    def mousePressEvent(self, event):
        super().mousePressEvent(event)
        if self.a:
            self.a.populate_serial_ports()
            

def detect_serial_ports():
    ports = serial.tools.list_ports.comports()
    port_details = []
    for port in ports:
        details = {
            "device": port.device,
            "name": port.name,
            "description": port.description,
            "hwid": port.hwid,
            "vid": port.vid,
            "pid": port.pid,
            "serial_number": port.serial_number
        }
        port_details.append(details)
    return ports, port_details

class SerialMonitorApp(QMainWindow):
    def __init__(self, app):
        super().__init__()
        
        self.serial_connection = None
        self.running = False
        self.data_received = 0
        self.data_discarded = 0
        self.last_update_time = time.time()
        
        self.initUI()
        self.populate_serial_ports()
    
    def initUI(self):
        self.setWindowTitle("ESP32 CSI Logger")
        
        central_widget = QWidget(self)
        self.setCentralWidget(central_widget)
        
        layout1= QGridLayout (central_widget)
        
        # Serial port selection
        self.port_label = QLabel("Serial Port:")
        layout1.addWidget(self.port_label,0,0)
        
        self.port_dropdown = ClickableComboBox(self, self)
        layout1.addWidget(self.port_dropdown,0,1)
        
        # Baud rate selection
        self.baudrate_label = QLabel("Baud Rate:")
        layout1.addWidget(self.baudrate_label,1,0)
        
        self.baudrate_entry = QLineEdit(self)
        self.baudrate_entry.setText('921600')
        layout1.addWidget(self.baudrate_entry,1,1)
        
        #line 1
        self.line = QFrame()
        self.line.setGeometry(QRect(60, 110, 751, 20))
        self.line.setFrameShape(QFrame.HLine)
        self.line.setFrameShadow(QFrame.Sunken)
        layout1.addWidget(self.line, 2, 0, 1, 3)
        
        # WiFi Channel selection
        self.channel_label = QLabel("WiFi channel (1-13):")
        layout1.addWidget(self.channel_label,3,0)
        
        self.channel_dropdown = QComboBox(self)
        self.channel_dropdown.addItems([str(x) for x in range(1, 14)])
        layout1.addWidget(self.channel_dropdown,3,1)
        
        # Send button
        self.send_button = QPushButton("Set Channel", self)
        self.send_button.clicked.connect(self.change_channel)
        layout1.addWidget(self.send_button,3,2)
        
        # Start/Stop Monitoring button
        self.start_button = QPushButton("Start Monitoring", self)
        self.start_button.clicked.connect(self.start_monitoring)
        size_policy = QSizePolicy(QSizePolicy.Expanding, QSizePolicy.Expanding)
        self.start_button.setSizePolicy(size_policy)
        layout1.addWidget(self.start_button,0,2,2,1)
        
        #Data rate label
        self.data_rate_label = QLabel("Data Rate: 0 B/s", self)
        layout1.addWidget(self.data_rate_label, 7, 0, 1, 3)
        
        #line 2
        self.line2 = QFrame()
        self.line2.setGeometry(QRect(60, 110, 751, 20))
        self.line2.setFrameShape(QFrame.HLine)
        self.line2.setFrameShadow(QFrame.Sunken)
        layout1.addWidget(self.line2, 4, 0, 1, 3)
        
        #cmd label
        self.cmd_label = QLabel("Custom command:")
        layout1.addWidget(self.cmd_label,5,0,1,1)
        
        #hex data entry
        self.hexInput = QLineEdit(self)
        self.hexInput.setInputMask('H' * 248)
        self.hexInput.setText("05" + 123 * "00")
        self.hexInput.setCursorPosition(0)
        layout1.addWidget(self.hexInput, 5, 1, 1, 1)
        
        #command button
        self.commandButton = QPushButton("Send Command")
        self.commandButton.clicked.connect(self.send_gui_command)
        layout1.addWidget(self.commandButton, 5,2,1,1)
        
        #line 3
        self.line3 = QFrame()
        self.line3.setGeometry(QRect(60, 110, 751, 20))
        self.line3.setFrameShape(QFrame.HLine)
        self.line3.setFrameShadow(QFrame.Sunken)
        layout1.addWidget(self.line2, 6, 0, 1, 3)
        
        self.setGeometry(200, 200, 100, 100)
        
    def populate_serial_ports(self):
        ports, details = detect_serial_ports()
        port_values = [f"{port}" for port in ports]
        self.port_dropdown.clear()
        self.port_dropdown.addItems(port_values)
        if port_values:
            self.port_dropdown.setCurrentIndex(0)
    
    def open_serial_connection(self):
        try:
            port = self.port_dropdown.currentText().split(' - ')[0]
            baudrate = int(self.baudrate_entry.text())
            self.serial_connection = serial.Serial(port, baudrate, timeout=1, write_timeout=1) #dsrdtr=None
            #self.serial_connection.set_buffer_size(rx_size = 128000, tx_size = 128000) #doesnt work on unix
            self.serial_connection.setRTS(False) #to avoid ESP restart on serial close
            self.serial_connection.setDTR(False) #to avoid ESP restart on serial close
        except serial.SerialException as e:
            QMessageBox.critical(self, "Error", str(e))
    
    def close_serial_connection(self):
        if self.serial_connection and self.serial_connection.is_open:
            self.serial_connection.close()
    
    def change_channel(self):
        channel = self.channel_dropdown.currentText()
        if channel:
            channel_data = bytearray(1)
            channel_data[0] = int(channel)
            self.send_command(int(0x01), channel_data)
    
    def start_monitoring(self):
        if not self.running:
            if not self.serial_connection or not self.serial_connection.is_open:
                self.open_serial_connection()
            self.running = True
            self.start_button.setText("Stop Logging CSI")
            self.unpause_csi()
            self.thread = threading.Thread(target=self.monitor_serial)
            self.thread.start()
        else:
            self.running = False
            self.start_button.setText("Start Logging CSI")
            self.data_rate_label.setText("Data Rate: 0 b/s")
            self.close_serial_connection()

    def send_gui_command(self):
            cmd_text = self.hexInput.text()
            cmd_bytes = bytearray.fromhex(cmd_text)
            cmd = int(cmd_bytes[0])
            cmd_data = cmd_bytes[1:]
            self.send_command(cmd, cmd_data)
    
    
    def unpause_csi(self):
            self.send_command(int(0x05))
                
    def send_command(self, cmd, cmddata=None):
        if not self.serial_connection or not self.serial_connection.is_open:
            self.open_serial_connection()
        if self.serial_connection and self.serial_connection.is_open:
            assert(cmd < 255)
            if cmddata is None:
                cmddata = b''
            cmddata_len = len(cmddata)
            assert(cmddata_len < 124)
            data = bytearray(128)
            data[0] = int(0xc3)
            data[1] = int(0xc3)
            data[2] = int(0xc3)
            data[3] = int(0xc3)
            data[4] = cmd
            data[5:min(5+cmddata_len,128)] = cmddata
            print(f"sending command {data}")
            try:
                self.serial_connection.write(data)
            except serial.SerialException as e:
                QMessageBox.critical(self, "Error", str(e))
    
    
    def monitor_serial(self):
        if not self.serial_connection or not self.serial_connection.is_open:
            return
        filename = datetime.datetime.now().strftime("%Y_%m_%d__%H_%M_%S.txt")
        if not os.path.exists("CSI logs"):
            os.makedirs("CSI logs")
        filepath = os.path.join("CSI logs", filename)
        self.partial_buffer = b""
        header_len = 31
        with open(filepath, "w") as log_file:
            while self.running:
                bytes_waiting = self.serial_connection.in_waiting
                if bytes_waiting > 0:
                    message = self.serial_connection.read(bytes_waiting)
                    self.data_received += len(message)
                    self.partial_buffer += message
                    while True:
                        if len(self.partial_buffer) < header_len:
                            #not enough data, skip
                            break
                        
                        preamble = self.partial_buffer.find(b"\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa")
                        if preamble == -1:
                            #no preamble found, discard everything before the last 7 bytes
                            #(because worst case we received 7 of 8 bytes from the preamble)
                            self.data_discarded += len(self.partial_buffer) - 7
                            self.partial_buffer = self.partial_buffer[-7:]
                            break
                        
                        if preamble > 0:
                            #discard any bytes before the preamble
                            self.partial_buffer = self.partial_buffer[preamble:]
                        
                        if len(self.partial_buffer) < header_len:
                            #still not enough data
                            break
                        
                        #decode the "packet header"
                        header = self.partial_buffer[:header_len]
                        _, timestamp, source_mac, destination_mac, rx_seq, csi_length, rssi, agc_gain, fft_gain = struct.unpack("<Q I 6s 6s H H b B B", header)

                        total_length = header_len + csi_length
                        if len(self.partial_buffer) < total_length:
                            #not all data received yet
                            break
                            
                        if total_length + 8 <= len(self.partial_buffer):
                            next_preamble = self.partial_buffer[total_length:total_length + 8]
                            if next_preamble != b"\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa":
                                self.data_discarded += preamble + 8
                                #next preamble not in the expected position, discard up to the found preamble
                                self.partial_buffer = self.partial_buffer[preamble + 8:]
                                continue

                        packet = self.partial_buffer[:total_length]
                        csi_data = self.partial_buffer[header_len:total_length]
                        smac_str = ":".join(f"{b:02x}" for b in source_mac)
                        dmac_str = ":".join(f"{b:02x}" for b in destination_mac)
                        csi_values = list(struct.unpack(f"<{csi_length}b", csi_data))
                        formatted_string = (f"{timestamp};{smac_str};{dmac_str};{rssi};{agc_gain};{fft_gain};{rx_seq};{csi_length};{csi_values}\n")
                        log_file.write(formatted_string)
                        log_file.flush()
                        
                        #remove processed packet
                        self.partial_buffer = self.partial_buffer[total_length:]

                current_time = time.time()
                time_diff = current_time - self.last_update_time
                if time_diff >= 0.5:
                    data_rate = self.data_received / time_diff
                    error_rate = 0 if self.data_discarded == 0 else min(100,100 * data_rate / (self.data_discarded / time_diff))
                    self.update_data_rate_label(data_rate, error_rate)
                    self.data_received = 0
                    self.data_discarded = 0
                    self.last_update_time = current_time
                time.sleep(0.01)
    
    def update_data_rate_label(self, data_rate, error_rate):
        if data_rate < (1000 / 8):
            rate_text = f"Data Rate: {data_rate*8:.2f} b/s ({data_rate:.2f} B/s) ({error_rate}% discarded)"
        elif data_rate < (1000 * 1000) / 8:
            rate_text = f"Data Rate: {(data_rate / 1000)*8:.2f} kb/s ({data_rate / 1000:.2f} kB/s) ({error_rate}% discarded)"
        else:
            rate_text = f"Data Rate: {(data_rate / (1000 * 1000))*8:.2f} Mb/s ({data_rate / (1000 * 1000):.2f} MB/s) ({error_rate}% discarded))"
            
        self.data_rate_label.setText(rate_text)
    
    
    def closeEvent(self, event):
        self.running = False
        self.close_serial_connection()
        event.accept()

if __name__ == "__main__":
    app = QApplication(sys.argv)
    mainWindow = SerialMonitorApp(app)
    mainWindow.show()
    sys.exit(app.exec_())
# SPDX-FileCopyrightText: 2023-2024 Espressif Systems (Shanghai) CO LTD
# SPDX-License-Identifier: CC0-1.0

from serial import Serial
from serial.tools.list_ports import comports


def test_usb_composite_device_serial_example() -> None:
    # Find device with Espressif TinyUSB VID/PID
    ports = comports()
    for port, _, hwid in ports:
        if '303A:4001' in hwid:
            print(f'Found USB Composite device on port: {port}')
            with Serial(port) as s:
                print("writing to COM port...")
                s.write('text\r\n'.encode())  # Write dummy text to COM port
                res = s.readline()  # Check COM echo
                print('received:', res)
                assert b'text\r\n' in res
                print('Data echoed back from device:', res.decode().strip())
            return
    raise RuntimeError('USB Composite device not found')


test_usb_composite_device_serial_example()
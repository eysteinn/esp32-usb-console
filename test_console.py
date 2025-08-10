#!/usr/bin/env python3
"""
Test script for ESP32 USB Composite Console
"""

import serial
import time
import sys
import subprocess

def find_esp32_device():
    """Find ESP32 USB device"""
    try:
        # Try using pyserial's comports first
        from serial.tools.list_ports import comports
        ports = comports()
        for port, _, hwid in ports:
            if '303A:4001' in hwid:  # Espressif VID:PID
                return port
    except ImportError:
        pass
    
    # Fallback: try common Linux device names
    import glob
    for device in glob.glob('/dev/ttyACM*'):
        try:
            # Try to open briefly to see if it's available
            with serial.Serial(device, timeout=0.1):
                return device
        except:
            continue
    
    return None

def send_command(ser, command, expect_prompt=True):
    """Send a command and read response"""
    print(f"\n>>> Sending: {command}")
    ser.write(command.encode() + b'\r\n')
    
    response = b""
    start_time = time.time()
    
    while time.time() - start_time < 3:  # 3 second timeout
        if ser.in_waiting > 0:
            chunk = ser.read(ser.in_waiting)
            response += chunk
            
            # Check if we got a prompt back
            if expect_prompt and b'esp32> ' in response:
                break
        else:
            time.sleep(0.1)
    
    decoded = response.decode('utf-8', errors='ignore')
    print(f"<<< Response:\n{decoded}")
    return decoded

def test_console_commands():
    """Test console commands"""
    port = find_esp32_device()
    if not port:
        print("ESP32 USB device not found!")
        print("Make sure:")
        print("1. Device is connected")
        print("2. Device is flashed with the console firmware")
        print("3. You have permission to access the device")
        print("   Try: sudo usermod -a -G dialout $USER")
        print("   Then logout and login again")
        return False
    
    print(f"Found ESP32 device on port: {port}")
    
    try:
        with serial.Serial(port, 115200, timeout=1) as ser:
            print("Connected to device. Waiting for console...")
            
            # Wait for device to be ready
            time.sleep(2)
            
            # Clear any initial data
            ser.reset_input_buffer()
            
            print("\n=== Testing Console Commands ===")
            
            # Send an empty line to get prompt
            send_command(ser, "", True)
            
            # Test help command
            send_command(ser, "help")
            
            # Test hello command
            send_command(ser, "hello")
            
            # Test hello with name
            send_command(ser, "hello ESP32")
            
            # Test GPIO command
            send_command(ser, "gpio 2 1")
            
            # Test system info
            send_command(ser, "sysinfo")
            
            # Test invalid command
            send_command(ser, "invalid_command")
            
            print("\n=== Test Complete ===")
            return True
            
    except serial.SerialException as e:
        print(f"Serial Error: {e}")
        print("Try running with sudo or add user to dialout group:")
        print("sudo usermod -a -G dialout $USER")
        return False
    except Exception as e:
        print(f"Error: {e}")
        return False

def interactive_console():
    """Interactive console mode"""
    port = find_esp32_device()
    if not port:
        print("ESP32 USB device not found!")
        return False
    
    print(f"Found ESP32 device on port: {port}")
    print("Entering interactive mode. Type 'exit' to quit.")
    print("Commands: help, hello [name], gpio <pin> <0|1>, sysinfo")
    
    try:
        with serial.Serial(port, 115200, timeout=0.1) as ser:
            # Clear buffers
            time.sleep(1)
            ser.reset_input_buffer()
            
            while True:
                # Read any incoming data
                if ser.in_waiting > 0:
                    data = ser.read(ser.in_waiting).decode('utf-8', errors='ignore')
                    print(data, end='')
                
                # Check for user input (non-blocking)
                try:
                    import select
                    if select.select([sys.stdin], [], [], 0.1)[0]:
                        user_input = input().strip()
                        if user_input.lower() == 'exit':
                            break
                        ser.write(user_input.encode() + b'\r\n')
                except:
                    # Fallback for systems without select
                    user_input = input("esp32> ")
                    if user_input.lower() == 'exit':
                        break
                    ser.write(user_input.encode() + b'\r\n')
                
                time.sleep(0.05)
                
    except KeyboardInterrupt:
        print("\nExiting...")
        return True
    except Exception as e:
        print(f"Error: {e}")
        return False

if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--interactive":
        interactive_console()
    else:
        test_console_commands()

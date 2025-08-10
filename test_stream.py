#!/usr/bin/env python3
"""
Test script for ESP32 USB CDC console with stream command
"""

import serial
import time
import sys
import re

def find_esp32_device():
    """Find ESP32 CDC device"""
    import serial.tools.list_ports
    
    for port in serial.tools.list_ports.comports():
        if 'Espressif' in port.manufacturer or 'ESP32' in port.description:
            return port.device
    
    # Common CDC device paths
    devices = ['/dev/ttyACM0', '/dev/ttyACM1', '/dev/ttyUSB0', '/dev/ttyUSB1']
    for device in devices:
        try:
            ser = serial.Serial(device, timeout=1)
            ser.close()
            return device
        except:
            continue
    
    return None

def test_stream_command():
    """Test the stream command"""
    device = find_esp32_device()
    if not device:
        print("Error: Could not find ESP32 device")
        return False
    
    print(f"Connecting to {device}...")
    
    try:
        ser = serial.Serial(device, 115200, timeout=2)
        time.sleep(1)  # Wait for connection
        
        # Clear any initial data
        ser.read_all()
        
        # Send a newline to get prompt
        ser.write(b'\r\n')
        time.sleep(0.5)
        
        # Test help command first
        print("Testing help command...")
        ser.write(b'help\r\n')
        time.sleep(1)
        response = ser.read_all().decode('utf-8', errors='ignore')
        print("Help response:", response)
        
        if 'stream' not in response:
            print("Error: Stream command not found in help")
            return False
        
        # Test stream command with default parameters
        print("\nTesting stream command with defaults...")
        ser.write(b'stream\r\n')
        time.sleep(6)  # Wait for 5 second default stream + margin
        
        response = ser.read_all().decode('utf-8', errors='ignore')
        print("Stream response:", response)
        
        # Test stream command with custom parameters
        print("\nTesting stream command with custom parameters...")
        ser.write(b'stream -d 3000 -r 50\r\n')
        time.sleep(4)  # Wait for 3 second stream + margin
        
        response = ser.read_all().decode('utf-8', errors='ignore')
        print("Custom stream response:", response)
        
        # Test binary mode
        print("\nTesting binary stream...")
        ser.write(b'stream -d 2000 -r 100 -b\r\n')
        time.sleep(3)  # Wait for 2 second stream + margin
        
        response = ser.read_all()
        print(f"Binary stream received {len(response)} bytes")
        
        # Look for [STREAM] markers in the response
        text_response = response.decode('utf-8', errors='ignore')
        stream_markers = re.findall(r'\[STREAM[:\d]*\]', text_response)
        print(f"Found {len(stream_markers)} stream markers")
        
        ser.close()
        return True
        
    except Exception as e:
        print(f"Error: {e}")
        return False

if __name__ == "__main__":
    print("ESP32 Stream Command Test")
    print("=" * 40)
    
    success = test_stream_command()
    
    if success:
        print("\nTest completed successfully!")
        sys.exit(0)
    else:
        print("\nTest failed!")
        sys.exit(1)

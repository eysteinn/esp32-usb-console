#!/bin/bash

# ESP32 Stream Command Test Script

DEVICE="/dev/ttyACM0"

# Check if device exists
if [ ! -e "$DEVICE" ]; then
    echo "Error: Device $DEVICE not found"
    echo "Available devices:"
    ls -la /dev/ttyACM* /dev/ttyUSB* 2>/dev/null || echo "No CDC devices found"
    exit 1
fi

echo "Testing ESP32 Stream Command on $DEVICE"
echo "========================================"

# Function to send command and wait for response
send_command() {
    local cmd="$1"
    local wait_time="$2"
    
    echo "Sending: $cmd"
    echo -e "$cmd\r" > "$DEVICE"
    sleep "$wait_time"
    
    # Read response (non-blocking)
    timeout 1s cat "$DEVICE" | head -20
    echo ""
}

# Configure terminal settings
stty -F "$DEVICE" 115200 raw -echo

echo "1. Testing help command..."
send_command "help" 2

echo "2. Testing stream command with defaults..."
send_command "stream" 7

echo "3. Testing stream with custom duration and rate..."
send_command "stream -d 3000 -r 50" 5

echo "4. Testing binary stream..."
send_command "stream -d 2000 -r 100 -b" 4

echo "5. Testing system info..."
send_command "sysinfo" 2

echo "Test completed!"

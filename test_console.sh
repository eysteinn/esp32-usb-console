#!/bin/bash

# ESP32 Console Test Script

echo "ESP32 USB Composite Console Test"
echo "================================="

# Function to find ESP32 device
find_esp32_device() {
    # Check for common CDC-ACM devices
    for device in /dev/ttyACM*; do
        if [[ -e "$device" ]]; then
            echo "$device"
            return 0
        fi
    done
    
    # Check for USB serial devices
    for device in /dev/ttyUSB*; do
        if [[ -e "$device" ]]; then
            echo "$device"
            return 0
        fi
    done
    
    return 1
}

# Check if device exists
DEVICE=$(find_esp32_device)
if [[ $? -ne 0 ]]; then
    echo "Error: No USB serial device found!"
    echo "Make sure your ESP32 is connected and recognized."
    echo "Try: lsusb | grep 303A"
    exit 1
fi

echo "Found device: $DEVICE"

# Check permissions
if [[ ! -r "$DEVICE" ]] || [[ ! -w "$DEVICE" ]]; then
    echo "Error: No permission to access $DEVICE"
    echo "Try one of these solutions:"
    echo "1. Run with sudo: sudo $0"
    echo "2. Add user to dialout group: sudo usermod -a -G dialout \$USER"
    echo "   (then logout and login again)"
    exit 1
fi

# Function to send command and wait for response
send_command() {
    local cmd="$1"
    local delay="${2:-2}"
    
    echo
    echo ">>> Sending: $cmd"
    echo -e "$cmd\r" > "$DEVICE"
    sleep "$delay"
}

# Function to read available data
read_response() {
    if command -v timeout >/dev/null 2>&1; then
        timeout 2s cat "$DEVICE" 2>/dev/null || true
    else
        # Fallback without timeout
        sleep 1
        dd if="$DEVICE" bs=1 count=1024 2>/dev/null || true
    fi
}

echo
echo "Testing console commands..."
echo "Press Ctrl+C to interrupt"

# Configure terminal settings
if command -v stty >/dev/null 2>&1; then
    stty -F "$DEVICE" 115200 cs8 -cstopb -parenb raw
fi

# Test sequence
echo
echo "=== Starting automated test ==="

# Wait for device to be ready
echo "Waiting for device to initialize..."
sleep 3

# Send empty line to get prompt
send_command "" 1

# Test help command
send_command "help" 2
echo "<<< Response:"
read_response

# Test hello command
send_command "hello" 1
echo "<<< Response:"
read_response

# Test hello with parameter
send_command "hello Bash" 1
echo "<<< Response:"
read_response

# Test GPIO command
send_command "gpio 2 1" 1
echo "<<< Response:"
read_response

# Test system info
send_command "sysinfo" 2
echo "<<< Response:"
read_response

# Test invalid command
send_command "invalid_command" 1
echo "<<< Response:"
read_response

echo
echo "=== Test complete ==="
echo
echo "For interactive mode, use:"
echo "  screen $DEVICE 115200"
echo "  minicom -D $DEVICE -b 115200"
echo "  picocom -b 115200 $DEVICE"

// Copy this file to secrets.h and fill in your values. secrets.h is ignored by git.
#pragma once

#define WIFI_SSID "your-2.4GHz-network"
#define WIFI_PASSWORD "your-password"

// Same value as TRANSLATOR_TOKEN on the PC (16-128 printable ASCII characters, no spaces).
#define DEVICE_TOKEN "change-this-example-token-123456"

// Leave empty to find the PC automatically (UDP broadcast on the local network).
// Set it to the PC's IP, e.g. "192.168.1.100", if your network blocks broadcasts.
#define BRIDGE_HOST ""

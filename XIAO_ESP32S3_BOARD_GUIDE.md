# Seeed XIAO ESP32S3 Board Configuration Guide

## Overview

The Seeed Studio XIAO ESP32S3 is a compact, powerful development board with the following advantages for this project:

### Key Features & Advantages

- **External Antenna Support**: U.FL/IPEX connector for connecting external WiFi antenna (improves range and reliability)
- **Compact Size**: 21mm x 17.5mm footprint - perfect for space-constrained applications
- **8MB Flash**: Ample space for OTA firmware, LittleFS filesystem, and dual app partitions
- **2MB PSRAM**: Additional memory for complex web applications and multiple concurrent connections
- **ESP32-S3 Core**: Dual-core 240MHz Xtensa LX7 processor with WiFi and BLE
- **USB-C Native**: Built-in USB CDC for debugging without external USB-to-Serial adapter
- **Rich I/O**: 11 digital I/O, 9 analog inputs, I2C, SPI, UART interfaces

## PlatformIO Configuration

### Environment: `[env:esp32s3]`

This is the main development environment for serial upload and testing:

```ini
[env:esp32s3]
platform = espressif32
board = seeed_xiao_esp32s3
framework = arduino
board_build.mcu = esp32s3
board_build.f_cpu = 240000000L
board_build.psram = enabled
board_build.partitions = partitions_xiao.csv
board_build.filesystem = littlefs
upload_protocol = esptool
upload_speed = 921600
monitor_speed = 115200
monitor_filters = esp32_exception_decoder
build_src_filter = -<main_blink.cpp> +<main.cpp>

build_flags = 
    -DESP32_S3
    -DESP32
    -std=c++14
    -DARDUINO_USB_CDC_ON_BOOT=1
    -DARDUINO_USB_MODE=1
    -DBOARD_HAS_PSRAM
```

### Environment: `[env:esp32s3_ota]`

OTA (Over-The-Air) update environment for wireless firmware updates:

```ini
[env:esp32s3_ota]
extends = esp32s3
upload_protocol = espota
upload_port = 192.168.4.1  # Update to your device's actual IP
# upload_flags =
#     --auth=yourPassword  # Optional: enable for OTA password protection
```

### Environment: `[env:seeed_xiao_esp32s3]`

Minimal blink test environment for hardware validation:

```ini
[env:seeed_xiao_esp32s3]
platform = espressif32
board = seeed_xiao_esp32s3
framework = arduino
board_build.mcu = esp32s3
board_build.f_cpu = 240000000L
upload_speed = 921600
monitor_speed = 115200
monitor_filters = esp32_exception_decoder
build_src_filter = +<main_blink.cpp> -<main.cpp>
build_flags = 
    -DARDUINO_USB_CDC_ON_BOOT=1
    -DARDUINO_USB_MODE=1
```

## Configuration Details

### Build Flags Explained

| Flag | Purpose |
|------|---------|
| `-DESP32_S3` | Identifies ESP32-S3 chip variant |
| `-DESP32` | Generic ESP32 flag for library compatibility |
| `-std=c++14` | C++14 standard for modern C++ features |
| `-DARDUINO_USB_CDC_ON_BOOT=1` | Enables USB serial on boot (critical for ESP32-S3) |
| `-DARDUINO_USB_MODE=1` | Sets USB to CDC mode |
| `-DBOARD_HAS_PSRAM` | Enables PSRAM-aware optimizations |

### Partition Table (`partitions_xiao.csv`)

```csv
# Name,   Type, SubType, Offset,   Size,      Flags
nvs,      data, nvs,     0x9000,   0x5000,    # Non-volatile storage
otadata,  data, ota,     0xe000,   0x2000,    # OTA data
app0,     app,  ota_0,   0x10000,  0x160000,  # App partition 1 (1.4MB)
app1,     app,  ota_1,   0x170000, 0x160000,  # App partition 2 (1.4MB)
littlefs, data, spiffs,  0x2d0000, 0x110000,  # Filesystem (1.06MB)
coredump, data, coredump,0x3e0000, 0x20000,   # Core dump storage
```

**Total Flash Usage**: ~6.9MB of 8MB (leaves safety margin)

### GPIO Pin Assignments

| Function | GPIO | Notes |
|----------|------|-------|
| PSU Serial TX | GPIO 6 | D0/A0 - Connect to PSU RX |
| PSU Serial RX | GPIO 7 | D1/A1 - Connect to PSU TX |
| User LED | GPIO 21 | Built-in LED (if available) |

**Pin Naming**: XIAO pins can be referenced as D0-D10 or their GPIO numbers

## Upload Procedure

### ⚠️ CRITICAL: Manual Boot Mode Required

The XIAO ESP32S3 **ALWAYS** requires manual boot mode entry for code uploads. This is a hardware limitation.

**Upload Sequence** (must be followed for EVERY upload):

1. **Disconnect** USB-C cable from XIAO
2. **Hold down** the BOOT button (small button near USB)
3. **Connect** USB-C cable while holding BOOT
4. **Press and release** RESET button while still holding BOOT
5. **Release** BOOT button
6. **Immediately run** upload command:
   ```bash
   pio run -e esp32s3 -t upload
   ```

### First-Time Setup Commands

```bash
# 1. Erase flash (clean slate)
pio run -e esp32s3 -t erase

# 2. Upload firmware (after entering boot mode)
pio run -e esp32s3 -t upload

# 3. Upload filesystem data
pio run -e esp32s3 -t uploadfs

# 4. Monitor serial output
pio device monitor -e esp32s3
```

### Hardware Validation (Blink Test)

```bash
# Test basic hardware functionality
pio run -e seeed_xiao_esp32s3 -t upload
pio device monitor -e seeed_xiao_esp32s3
```

Expected output:
```
XIAO ESP32S3 Blink Test Starting...
CPU Frequency: 240 MHz
Chip Model: ESP32-S3
Flash Size: 8 MB
Tick 0 - millis: 2088
Tock 1 - millis: 2588
```

## WiFi Setup Workflow

### Phase 1: Initial WiFi Configuration

1. Upload firmware via serial (see upload procedure above)
2. Device creates "PowerLinkConfig" access point
3. Connect to WiFi network: `PowerLinkConfig`
4. Browser should auto-open captive portal (or navigate to 192.168.4.1)
5. Configure WiFi credentials, timezone, and NTP server
6. Device connects to your network

### Phase 2: Verify Connection

Monitor serial output for:
```
WiFi connected! IP: 192.168.1.xxx
HTTP server started
```

Access web interface at the displayed IP address.

### Phase 3: Switch to OTA Updates

Once WiFi is stable:

1. Update `upload_port` in `[env:esp32s3_ota]` to device IP
2. Upload wirelessly:
   ```bash
   pio run -e esp32s3_ota -t upload
   ```

**No boot mode required for OTA uploads!**

## Troubleshooting

### No Serial Output After Upload

**Symptoms**: Upload succeeds but no output in serial monitor

**Solutions**:
- Press RESET button after upload completes
- Unplug and replug USB-C cable
- Verify correct COM port: `pio device list`
- Check USB cable supports data (not just power)

### Upload Fails / Stuck at "Connecting..."

**Symptoms**: `esptool` cannot connect to board

**Solutions**:
- Verify boot mode sequence was followed correctly
- Try slower upload speed: change `upload_speed = 460800`
- Check Windows Device Manager → Ports for COM port
- Try different USB port (prefer USB 2.0 over 3.0)
- Check USB cable quality

### Board Keeps Resetting / Boot Cycling

**Symptoms**: Continuous reset loop, can't complete boot

**Solutions**:
- Check power supply (USB port may not provide enough current)
- Disable PSRAM temporarily: comment out `board_build.psram = enabled`
- Erase flash completely: `pio run -e esp32s3 -t erase`
- Check for hardware shorts or damaged components

### WiFi Connection Issues

**Symptoms**: Can't connect to WiFi or frequent disconnections

**Solutions**:
- **Use external antenna**: Connect U.FL antenna for better range
- Configure WiFi Manager with longer timeout
- Check WiFi credentials (case-sensitive)
- Verify 2.4GHz network (ESP32 doesn't support 5GHz)
- Move device closer to access point

### OTA Upload Fails

**Symptoms**: `espota.py` times out or connection refused

**Solutions**:
- Verify device IP is correct and reachable: `ping 192.168.1.xxx`
- Check firewall isn't blocking port 3232
- Ensure device is on same network as development machine
- Try OTA password if configured
- Fall back to serial upload if needed

## External Antenna Configuration

### Antenna Switch (Hardware)

The XIAO ESP32S3 has a **hardware antenna switch** that must be configured:

1. Locate tiny resistor marked "0Ω" near U.FL connector
2. **For PCB antenna**: Leave 0Ω resistor in default position
3. **For external antenna**: 
   - Carefully desolder and move 0Ω resistor to alternate pads
   - OR: check Seeed documentation for your board revision

**Note**: Some board revisions may not require physical modification - check your board version.

### Recommended Antennas

- **2.4GHz WiFi Antenna with U.FL/IPEX connector**
- Gain: 2-5dBi for general use
- Higher gain (5-9dBi) for long-range applications
- Ensure antenna matches 2.4GHz frequency (2400-2500MHz)

## Performance Considerations

### PSRAM Usage

With PSRAM enabled, you have ~2MB additional memory for:
- Large JSON buffers
- Multiple simultaneous HTTP connections
- AsyncWebServer request handling
- Ring buffer logging

### SoftwareSerial Limitations

- Maximum reliable baud: ~115200 (project uses 9600 for PSU)
- Uses CPU interrupts (small performance impact)
- Pins GPIO 6/7 are not hardware UART (by design for this project)

### Web Server Optimization

- AsyncWebServer handles multiple connections efficiently
- LittleFS provides fast file access
- Consider enabling gzip compression for static files
- Chart.js is ~200KB - ensure sufficient filesystem space

## Library Compatibility

All libraries have been tested with ESP32-S3:

| Library | Version | Notes |
|---------|---------|-------|
| AsyncTCP | Latest (GitHub) | ESP32-S3 compatible |
| ESPAsyncWebServer | Latest (GitHub) | Works with ESP32-S3 |
| ESPAsync_WiFiManager | 1.15.1+ | Full support |
| ESP_DoubleResetDetector | 1.3.2+ | LittleFS storage |
| ArduinoJson | Latest | No issues |
| TaskScheduler | 3.8.5+ | Compatible |
| ESPSoftwareSerial | Latest (GitHub) | ESP32-S3 tested |

## Additional Resources

- [Seeed XIAO ESP32S3 Wiki](https://wiki.seeedstudio.com/xiao_esp32s3_getting_started/)
- [ESP32-S3 Datasheet](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf)
- [PlatformIO ESP32 Platform](https://docs.platformio.org/en/latest/platforms/espressif32.html)
- [ESPAsyncWebServer Documentation](https://github.com/me-no-dev/ESPAsyncWebServer)

## Summary

The XIAO ESP32S3 is an excellent choice for this project due to:

✅ External antenna support for reliable WiFi in industrial environments  
✅ Compact size for space-constrained installations  
✅ Ample flash and PSRAM for rich web interface  
✅ USB-C CDC for convenient debugging  
✅ ESP32-S3 power and efficiency  

Main gotcha: **Always use boot mode for serial uploads** - but OTA makes this a one-time hassle!

---

*Last Updated: November 2025*  
*Board: Seeed Studio XIAO ESP32S3*  
*Platform: PlatformIO with espressif32 framework*


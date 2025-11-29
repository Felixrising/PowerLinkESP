# ESP32-S3 Boot Loop Troubleshooting Guide

## Problem Summary

**Symptoms:**
- Device continuously reboots
- Serial monitor disconnects/reconnects repeatedly
- Error messages: "Write timeout", "ClearCommError failed"
- Cannot maintain stable serial connection

## Root Causes Identified

### 1. **USB CDC Serial Timing (CRITICAL)**
**Problem:** ESP32-S3 USB CDC requires initialization time before Serial can be used  
**Solution:** Added 2-second delay and wait loop after `Serial.begin()`

```cpp
Serial.begin(115200);
delay(2000);  // Critical for USB CDC
while (!Serial && millis() < 5000) {
  delay(10);
}
```

### 2. **LittleFS Mount Failure**
**Problem:** Early `return` on LittleFS failure left device in undefined state  
**Solution:** Changed to auto-format on first boot and continue even if mount fails

```cpp
if (!LittleFS.begin(true)) {  // true = format on fail
  DEBUG_LOG("LittleFS mount failed even after format attempt!");
  // Continue anyway for debugging
}
```

### 3. **Missing Diagnostic Output**
**Problem:** No visibility into where setup() was failing  
**Solution:** Added Serial.println() statements at each major step

### 4. **Watchdog Timer Issues**
**Problem:** Long-running operations (WiFi connect) could trigger watchdog  
**Solution:** Added `yield()` in loop() and progress indicators

### 5. **Debug Level Too Low**
**Problem:** Core ESP32 errors weren't being logged  
**Solution:** Added debug flags to platformio.ini:
```ini
-DCORE_DEBUG_LEVEL=3
-DDEBUG_ESP_PORT=Serial
-DDEBUG_ESP_CORE
```

## Changes Made

### `src/main.cpp` Changes

#### setup() Function:
1. ✅ Added 2-second USB CDC initialization delay
2. ✅ Added Serial ready wait loop (max 5 seconds)
3. ✅ Changed LittleFS.begin() to LittleFS.begin(true) for auto-format
4. ✅ Removed early return on LittleFS failure
5. ✅ Added detailed progress logging at each step
6. ✅ Added memory diagnostics (heap, PSRAM) at end of setup
7. ✅ Added startup banner for clear indication of reset

#### loop() Function:
1. ✅ Added heartbeat indicator (`.` every 10 seconds)
2. ✅ Added explicit `yield()` call to prevent watchdog

### `platformio.ini` Changes

Added debug flags to `[env:esp32s3]`:
```ini
-DCORE_DEBUG_LEVEL=3      # Enable verbose ESP32 core debugging
-DDEBUG_ESP_PORT=Serial   # Route debug to Serial
-DDEBUG_ESP_CORE          # Enable core subsystem debug
```

## Testing Procedure

### Step 1: Clean Build
```bash
# Clean previous build artifacts
pio run -e esp32s3 -t clean

# Rebuild with new code
pio run -e esp32s3
```

### Step 2: Erase Flash (Recommended)
```bash
# This ensures clean LittleFS filesystem
pio run -e esp32s3 -t erase
```

### Step 3: Upload Firmware
```bash
# Enter boot mode first (see XIAO_ESP32S3_BOARD_GUIDE.md)
# Then upload
pio run -e esp32s3 -t upload
```

### Step 4: Monitor Output
```bash
pio device monitor -e esp32s3
```

## Expected Output

You should now see detailed diagnostic output:

```
========================================
PowerLinkESP Starting...
========================================
[timestamp] Serial up
Mounting LittleFS...
[timestamp] LittleFS mounted successfully
Initializing SoftwareSerial on GPIO6/7...
[timestamp] SoftwareSerial initialized
Initializing Double Reset Detector...
[timestamp] No Double Reset Detected
Configuring WiFiManager...
Starting WiFi connection...
[timestamp] Attempting WiFi autoConnect
WiFi setup complete
[timestamp] WiFi not configured yet; device will stay in AP config mode
Configuring time/NTP...
[timestamp] Time configured with timezone: EST5EDT,M3.2.0,M11.1.0
Setting up HTTP routes...
Setting up static file serving...
Starting HTTP server...
[timestamp] HTTP server started
Starting OTA service...
[timestamp] OTA service started
Initializing task scheduler...
[timestamp] Tasks initialized with staggered intervals
========================================
Setup Complete! Device Ready.
========================================
Free Heap: 245876
PSRAM Free: 2031616

. . . . (heartbeat dots every 10 seconds)
```

## Troubleshooting Steps

### If Still Boot Looping:

#### 1. Check Power Supply
**Problem:** USB port may not provide enough current  
**Solution:** Try different USB port or powered hub
```bash
# USB 2.0 ports often more stable than USB 3.0
```

#### 2. Disable PSRAM Temporarily
**Test:** Comment out PSRAM in platformio.ini:
```ini
; board_build.psram = enabled
; -DBOARD_HAS_PSRAM
```

#### 3. Check for Hardware Issues
- Verify no shorts on GPIO 6/7 (PSU serial pins)
- Try disconnecting PSU serial connection
- Test with basic blink: `pio run -e seeed_xiao_esp32s3 -t upload`

#### 4. Reduce Upload Speed
**If uploads fail frequently:**
```ini
upload_speed = 460800  # Instead of 921600
```

#### 5. Check Library Compatibility
Test each library initialization individually by commenting out sections.

### If Watchdog Timeout Occurs:

Look for:
```
E (xxxxx) task_wdt: Task watchdog got triggered
```

**Solution:** WiFiManager may be blocking too long. Try:
```cpp
wifiManager.setConnectTimeout(10);  // Reduce from 20
```

### If LittleFS Still Fails:

```bash
# Completely erase and reformat
pio run -e esp32s3 -t erase
pio run -e esp32s3 -t upload
pio run -e esp32s3 -t uploadfs
```

### If Serial Output Garbled:

**Check baud rate match:**
- platformio.ini: `monitor_speed = 115200`
- main.cpp: `Serial.begin(115200)`

**Try different baud:**
```ini
monitor_speed = 115200
; or try:
; monitor_speed = 9600
```

## Advanced Debugging

### Enable Maximum Verbosity

In `platformio.ini`:
```ini
build_flags = 
    ...existing flags...
    -DCORE_DEBUG_LEVEL=5        # VERBOSE (was 3)
    -DDEBUG_ESP_WIFI
    -DDEBUG_ESP_HTTP_SERVER
```

### Monitor During Upload

Use two terminal windows:
```bash
# Terminal 1: Monitor serial continuously
pio device monitor -e esp32s3

# Terminal 2: Upload firmware
pio run -e esp32s3 -t upload
```

### Check Exception Decoder

If you see stack traces like:
```
Guru Meditation Error: Core 1 panic'ed (LoadProhibited)
```

The `monitor_filters = esp32_exception_decoder` should decode it automatically.

## Common Error Messages

| Error | Cause | Solution |
|-------|-------|----------|
| "Write timeout" | Device resetting during serial communication | Fix boot loop (apply changes above) |
| "LittleFS mount failed" | Filesystem not formatted | Use `LittleFS.begin(true)` |
| "Task watchdog" | Code blocking too long | Add `yield()`, reduce timeouts |
| "LoadProhibited" | Null pointer access | Check DRD initialization |
| "Stack overflow" | Recursive calls or large stack vars | Reduce local variable size |

## Hardware Checklist

Before assuming software issues:

- [ ] USB cable is data-capable (not charge-only)
- [ ] No loose connections on breadboard
- [ ] GPIO 6/7 not shorted or connected to other devices
- [ ] Power LED on XIAO is steady (not flickering)
- [ ] Board is genuine Seeed XIAO ESP32S3
- [ ] No physical damage to board
- [ ] Antenna connected if using external antenna

## Success Indicators

✅ **You've fixed the boot loop when you see:**

1. Startup banner appears once and stays
2. "Setup Complete! Device Ready." message
3. Free heap/PSRAM reported
4. Heartbeat dots appearing every 10 seconds
5. Serial monitor stays connected
6. No automatic reconnection messages
7. WiFi AP "PowerLinkConfig" visible in WiFi list
8. Can connect to 192.168.4.1 (if in AP mode)

## Next Steps After Fixing

1. **Test WiFi Configuration**
   - Connect to "PowerLinkConfig" AP
   - Configure your network credentials
   - Verify device connects to your WiFi

2. **Upload Filesystem**
   ```bash
   pio run -e esp32s3 -t uploadfs
   ```

3. **Test Web Interface**
   - Navigate to device IP
   - Verify charts and controls load

4. **Enable OTA**
   - Update `upload_port` in `[env:esp32s3_ota]`
   - Test OTA upload: `pio run -e esp32s3_ota -t upload`

5. **Connect PSU**
   - Wire GPIO 6/7 to PSU serial
   - Verify communication in /logs endpoint

## Summary of Fix

The boot loop was caused by:
1. **USB CDC not ready** when code tried to use Serial
2. **LittleFS not formatted** causing early return in setup()
3. **Insufficient diagnostic output** hiding the actual failure point

The fix ensures:
- Proper USB CDC initialization timing
- Graceful handling of LittleFS mount failures
- Extensive logging to identify future issues
- Watchdog prevention in main loop

---

**If issues persist after applying these fixes:**
1. Try the minimal blink test: `pio run -e seeed_xiao_esp32s3 -t upload`
2. If blink works but main doesn't, isolate by commenting out sections
3. Check for library version conflicts: `pio pkg list`
4. Consider opening an issue with full serial output attached

*Last Updated: November 2025*


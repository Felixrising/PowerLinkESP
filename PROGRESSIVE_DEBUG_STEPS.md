# Progressive Debugging Steps for Boot Loop

## Critical Fix Applied

**Root Cause:** Global object construction (AsyncWebServer, WiFiManager) was crashing **before** `setup()` even ran.

**Solution:** Changed to pointer-based delayed initialization in `setup()`.

## Testing Sequence

Follow these steps IN ORDER to isolate the problem:

### Step 1: Minimal Test (No Libraries)

```bash
pio run -e esp32s3_minimal -t upload
pio device monitor -e esp32s3_minimal
```

**Expected Output:**
```
MINIMAL TEST - Stage 1: Serial OK
CPU Frequency: 240 MHz
Free Heap: ~250000
Tick 1 - Heap: 245000
Tick 2 - Heap: 245000
```

**If this FAILS:** Hardware or USB CDC issue
**If this WORKS:** Proceed to Step 2

---

### Step 2: Full Firmware with Fixed Global Init

```bash
# Clean build
pio run -e esp32s3 -t clean

# Upload
pio run -e esp32s3 -t upload
pio device monitor -e esp32s3
```

**Expected Output:**
```
========================================
PowerLinkESP Starting...
========================================
Serial up
Mounting LittleFS...
...
Creating network objects...
Network objects created successfully
...
Setup Complete! Device Ready.
```

**If this FAILS:** Check where it stops (see Diagnosis below)
**If this WORKS:** Success! Proceed to enable PSRAM

---

### Step 3: Re-enable PSRAM (After Step 2 works)

In `platformio.ini`:
```ini
board_build.psram = enabled
...
-DBOARD_HAS_PSRAM
```

Rebuild and test again.

---

## Diagnosis Guide

### If crashes at "Mounting LittleFS..."

**Problem:** Filesystem not formatted or partition table issue

**Fix:**
```bash
pio run -e esp32s3 -t erase
pio run -e esp32s3 -t upload
```

### If crashes at "Creating network objects..."

**Problem:** AsyncWebServer or DNS server library issue

**Debug:**
1. Check library versions: `pio pkg list`
2. Update libraries: `pio pkg update`
3. Try different AsyncTCP version

### If crashes at "Starting WiFi connection..."

**Problem:** WiFiManager or DoubleResetDetector issue

**Fix:** Temporarily disable double reset:
```cpp
// Comment out in setup():
// drd = new DoubleResetDetector(DRD_TIMEOUT, DRD_ADDRESS);
// bool doubleResetDetected = drd->detectDoubleReset();
bool doubleResetDetected = false;  // Force false for testing
```

### If get "Guru Meditation" or Stack Trace

The exception decoder should show where it crashed. Common causes:
- Null pointer access
- Stack overflow
- Invalid memory access

---

## What Was Changed

### main.cpp Changes:

1. **Global Objects Changed to Pointers:**
```cpp
// OLD (crashed during global init):
AsyncWebServer      server(80);
AsyncDNSServer      dnsServer;
ESPAsync_WiFiManager wifiManager(&server, &dnsServer);

// NEW (initialized in setup()):
AsyncWebServer*      server = nullptr;
AsyncDNSServer*      dnsServer = nullptr;
ESPAsync_WiFiManager* wifiManager = nullptr;
```

2. **Initialization in setup():**
```cpp
server = new AsyncWebServer(80);
dnsServer = new AsyncDNSServer();
wifiManager = new ESPAsync_WiFiManager(server, dnsServer);
```

3. **All references updated:**
```cpp
// Changed from:
server.on(...)

// To:
server->on(...)
```

### platformio.ini Changes:

1. **PSRAM Temporarily Disabled:**
```ini
; board_build.psram = enabled  # Commented out for debugging
```

2. **Debug Build Enabled:**
```ini
build_type = debug
-O0      # No optimization
-g3      # Maximum debug info
-ggdb    # GDB debug format
```

3. **Enhanced Logging:**
```ini
-DCORE_DEBUG_LEVEL=5  # VERBOSE
-DDEBUG_ESP_CORE
-DDEBUG_ESP_WIFI
```

4. **New Test Environment:**
```ini
[env:esp32s3_minimal]  # For progressive testing
```

---

## Common Issues and Solutions

### Issue: Still No Serial Output

**Cause:** USB CDC not initializing
**Solution:** 
- Increase delay in setup(): `delay(5000);`
- Try different USB cable
- Try USB 2.0 port instead of 3.0

### Issue: "Brownout detector" messages

**Cause:** Insufficient power
**Solution:** 
- Use powered USB hub
- Different USB port
- External 5V supply

### Issue: Stack Overflow

**Cause:** Large local variables or deep recursion
**Solution:**
- Reduce LOG_LINE_LEN from 128 to 64
- Reduce LOG_BUF_SIZE from 16 to 8
- Check for recursive calls

### Issue: Heap Exhausted

**Cause:** Memory leak or insufficient heap
**Solution:**
- Monitor heap: `ESP.getFreeHeap()`
- Reduce buffer sizes
- Enable PSRAM for more memory

---

## Library Compatibility Check

If issues persist, verify library versions:

```bash
pio pkg list
```

**Known Good Versions:**
- AsyncTCP: Latest from GitHub (me-no-dev)
- ESPAsyncWebServer: Latest from GitHub (me-no-dev)
- ESPAsync_WiFiManager: 1.15.1+
- ESP_DoubleResetDetector: 1.3.2+
- ArduinoJson: 7.x
- TaskScheduler: 3.8.5+

**Update if needed:**
```bash
pio pkg update
```

---

## Success Criteria

✅ **You've fixed it when:**

1. Minimal test runs perfectly
2. Full firmware boots without crashes
3. See "Setup Complete! Device Ready."
4. Serial monitor stays connected (no reconnects)
5. Heartbeat dots appear every 10 seconds
6. Can connect to "PowerLinkConfig" WiFi AP
7. Web interface accessible at 192.168.4.1

---

## Next Steps After Success

1. **Upload Filesystem:**
   ```bash
   pio run -e esp32s3 -t uploadfs
   ```

2. **Test Web Interface:**
   - Connect to PowerLinkConfig
   - Open browser to 192.168.4.1
   - Configure WiFi

3. **Re-enable PSRAM:**
   - Uncomment PSRAM lines in platformio.ini
   - Rebuild and test

4. **Reduce Debug Level:**
   - Change CORE_DEBUG_LEVEL from 5 to 3
   - Remove -O0 for better performance
   - Remove heartbeat dots if annoying

5. **Enable OTA:**
   - Note device IP after WiFi connects
   - Update esp32s3_ota environment
   - Test OTA: `pio run -e esp32s3_ota -t upload`

---

## Emergency Fallback

If nothing works, test with ESP8266:

```bash
pio run -e esp8266 -t upload
pio device monitor -e esp8266
```

If ESP8266 works but ESP32-S3 doesn't, it's a platform-specific issue.

---

*Last Updated: November 2025*
*Critical Fix: Deferred global object construction*


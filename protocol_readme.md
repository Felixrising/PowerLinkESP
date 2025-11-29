# PowerLinkESP Serial Protocol & Firmware Notes

This document summarizes how the current firmware communicates with the NICE-POWER bench PSU, catalogs the major functions/features in `src/main.cpp`, and captures external protocol research for future reference.

## 1. Firmware Building Blocks

### 1.1 Logging, timing, and configuration
- `debugLog`, `DEBUG_LOG`, and the 16-entry ring buffer provide timestamped diagnostics that can be fetched via `/logs`.
- Time is sourced from NTP with user-configurable timezone and server values persisted through ESPAsync WiFi Manager custom parameters; a double-reset detector (`ESP_DoubleResetDetector`) decides whether to force the captive portal for reconfiguration.

```160:205:src/main.cpp
void debugLog(const char* line) {
  ...
}

void saveConfigCallback()
{
  ...
  configTime();
}
```

### 1.2 Network + storage stack
- `ESPAsyncWebServer` serves:
  - `/` → `index.html` (LittleFS),
  - `/data` → live PSU+time JSON (`handleData`),
  - `/logs`, `/config`, `/wifi-reset`, OTA trigger endpoints,
  - `/setpsu{1,2}{voltage,current}` and `/turnpsu{1,2}{on,off}` which enqueue serial commands.
- `LittleFS` holds the UI bundle (`index.html`, `config_page.html`, `chart.js`).
- OTA updates are enabled through `ArduinoOTA.begin()` after Wi-Fi comes up.

```307:372:src/main.cpp
void handleData(AsyncWebServerRequest *req) {
  JsonDocument doc;
  ...
  req->send(200, "application/json", out);
}
```

### 1.3 Task scheduler and polling loop
- Four recurring `TaskScheduler` jobs poll PSU telemetry (V/A for each channel) every 5–8 seconds to keep `/data` updated.
- `loop()` continuously feeds the scheduler, drains incoming serial frames (`readSerial()`), pumps the command queue (`processQueue()`), and services OTA/DRD hooks.

## 2. Serial Transport Pipeline

### 2.1 Physical layer assumptions
- The NICE-POWER supply exposes a UART header. The firmware drives it via `SoftwareSerial` on pins 6/7 (XIAO ESP32S3) at 9600 baud, 8 data bits, no parity, 1 stop bit—matching the vendor protocol spec (RS-232/RS-485/USB, selectable baud 1200–19200, default 9600 8N1).[1]

### 2.2 Queue-driven command execution
- `PSUQueue` enforces a minimum 300 ms gap between commands and tracks outstanding transactions by two-digit response IDs. Timeouts (5 s) invoke the handler with `"TIMEOUT"`.

```21:75:src/PSUQueue.h
class PSUQueue {
private:
  std::queue<PSUCommand> commandQueue;
  std::map<String, PSUCommand> commandMap;
  ...
  static const unsigned long SEND_INTERVAL = 300;
  static const unsigned long TIMEOUT_MS = 5000;
```

- `readSerial()` calls `psuQueue.handleResponse(line + ">")` for every `<...>` frame read from `virtualSerial`. Responses are routed by `response.substring(1,3)` (`extractID` mirrors the same logic when enqueuing).

### 2.3 Frame format (observed)
- Frames are human-readable ASCII enclosed in `< >`.
- Byte 0 is `<`.
- Bytes 1–2: **command/response ID** (e.g., `11`, `12`, `19`).
- Bytes 3–7: 5-digit numeric payload in milli-units (e.g., `01234` for 12.34 V or A). `handleVoltagePSU*` and `handleCurrentPSU*` divide this substring by 1000.0.
- Remaining digits (padding `000`/`0000`) are ignored today but preserved to stay compatible with the vendor’s original 11-digit frame length.
- Byte N is `>`.

### 2.4 Command catalog

| Purpose                              | Channel | ID  | Request format                        | Response handler / effect                |
|--------------------------------------|---------|-----|---------------------------------------|------------------------------------------|
| Read measured voltage                | 1       | 12  | `<12000000000>`                       | `handleVoltagePSU1` updates live V/power |
| Read measured current                | 1       | 14  | `<14000000000>`                       | `handleCurrentPSU1` updates A/power      |
| Read measured voltage                | 2       | 22  | `<22000000000>`                       | `handleVoltagePSU2`                      |
| Read measured current                | 2       | 24  | `<24000000000>`                       | `handleCurrentPSU2`                      |
| Set voltage setpoint (mV precision)  | 1       | 11  | `<11vvvvv000>` where `vvvvv = V*1000` | Lambda inside `handleSetPSU1V`, persists |
| Set current limit (mA precision)     | 1       | 13  | `<13ccccc000>` where `ccccc = A*1000` | Lambda inside `handleSetPSU1A`           |
| Set voltage setpoint                 | 2       | 21  | `<21vvvvv000>`                        | `handleSetPSU2V`                         |
| Set current limit                    | 2       | 23  | `<23ccccc000>`                        | `handleSetPSU2A`                         |
| Output enable                        | 1       | 19  | `<19000000000>`                       | `handleOnOff1(true)` marks `psu1On`      |
| Output disable                       | 1       | 18  | `<18000000000>`                       | `handleOnOff1(false)`                    |
| Output enable                        | 2       | 27  | `<27000000000>`                       | `handleOnOff2(true)`                     |
| Output disable                       | 2       | 28  | `<28000000000>`                       | `handleOnOff2(false)`                    |

*Notes:*
- Value setters enforce firmware-side safety windows—0–31 V and 0–10.1 A before queueing a command.
- Dual-channel logic comes from the first digit: `1x` targets PSU1, `2x` targets PSU2.

### 2.5 Response decoding

```264:303:src/main.cpp
void handleVoltagePSU1(const String& r) {
  int v = r.substring(3,8).toInt();
  voltageValuePSU1 = v/1000.0;
  powerValuePSU1 = voltageValuePSU1 * currentValuePSU1;
  pSU1Responding = true;
}
```

- Any valid reading marks the channel as “responding” so the UI can surface serial health.
- Power is derived locally (`V * A`), so no dedicated wattage command is required.

### 2.6 HTTP API ↔ serial mapping

| Endpoint                  | HTTP | Description                                  | Serial command(s) triggered        |
|---------------------------|------|----------------------------------------------|-----------------------------------|
| `/data`                   | GET  | Returns JSON snapshot with live+set values, timestamps, serial health flags. | None (relies on background polls) |
| `/setpsu1voltage`         | POST | Body parameter `voltage` (float, 0–31).       | `<11vvvvv000>`                    |
| `/setpsu1current`         | POST | `current` (float, 0–10.1).                    | `<13ccccc000>`                    |
| `/turnpsu1on` / `/turnpsu1off` | POST | Toggle output relay.                        | `<19…>` / `<18…>`                 |
| `/setpsu2voltage`, `/setpsu2current`, `/turnpsu2on/off` | POST | Channel 2 equivalents. | `<21…>`, `<23…>`, `<27…>`, `<28…>` |

All handlers wrap the request pointer in a lambda so responses (or timeouts) are relayed to the HTTP caller and mirrored in UI state.

## 3. Dual-Channel Considerations
- Both regulators share the same UART. The ID prefix (`1x` vs `2x`) is the only selector, so commands must not interleave identical IDs if you expect deterministic matching.
- Scheduled polling staggers each channel’s V/A reads (5/6/7/8 s) to reduce queue contention and avoid prolonged blocking when one channel stalls.
- `psuQueue.queueSize()` feeds `adjustTaskIntervals()` so additional throttling could be added if the PSU or MCU starts lagging.

## 4. External Protocol Research

| Source | Summary | Relevance |
|--------|---------|-----------|
| NICE-POWER “Communication protocol of programmable regulated power supply” datasheet[1] | Documents the electrical layer (RS-232/USB/RS-485), selectable baud (1200–19200), and framing requirement of ≥3.5-char idle gap to delineate messages. | Confirms the firmware’s 9600 baud default and explains why the queue enforces spacing. |
| Hackaday.io “Controlling Benchtop Power Supply with RPi/Python” project[2] | Provides a Raspberry Pi/Python Modbus RTU stack plus abstractions for setting V/I and reading status from low-cost supplies. Highlights benefits of standardized Modbus registers and ready-made Python tooling. | Reference for adding Modbus-RTU compatibility or bridging existing ASCII protocol to Modbus for broader ecosystem support. |
| Hackaday.io “DIY programmable (SCPI) bench power supply” project[3] | Describes an Arduino-based dual-channel PSU that exposes SCPI commands; firmware supports both AVR (Mega2560) and ARM (Due) while remaining protocol-compatible with SCPI command parsers. | Demonstrates how hobby-grade supplies adopt SCPI to interoperate with lab automation. Serves as inspiration if migrating to SCPI-style strings or building a translator on top of the current ASCII IDs. |

## 5. Potential Next Steps
1. **Document remaining vendor opcodes** – e.g., memory presets or protection toggles if the hardware supports them.
2. **Response validation** – include checksum/length checks before accepting parsed values to guard against line noise.
3. **Protocol translation layer** – expose SCPI or Modbus façade endpoints that translate into the existing ASCII frames, easing integration with test rigs mentioned above.
4. **Queue backpressure metrics** – export queue depth via `/data` so the UI can warn about saturated serial links.

## References
1. NICE-POWER, *Communication protocol of programmable regulated power supply* (PDF), https://manuals.plus/m/34d7783b54ace68f4d6e48f57cb15434b8c0a41aac298cba8c22214a37bcb14b  
2. Joey M, *Controlling Benchtop Power Supply with RPi/Python*, Hackaday.io, https://hackaday.io/project/191282-controlling-benchtop-power-supply-with-rpipython  
3. Boris Landoni, *DIY programmable (SCPI) bench power supply*, Hackaday.io, https://hackaday.io/project/9491-diy-programmable-scpi-bench-power-supply



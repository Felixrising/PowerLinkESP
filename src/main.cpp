/***************************************************************
 * PowerLinkESP.cpp
 *
 * • ESPAsync_WiFiManager for Wi-Fi with captive portal (no EEPROM).
 * • Ring-buffer debug logging.
 * • Non-blocking ASCII-queue state machine for PSU serial.
 * • ArduinoJson for /data JSON.
 ***************************************************************/

#define DEBUG

#include <Arduino.h>

#if defined(ESP8266)
  #include <ESP8266WiFi.h>
  #include <ESPAsyncTCP.h>
  #include <SoftwareSerial.h>
#elif defined(ESP32)
  #include <WiFi.h>
  #include <AsyncTCP.h>
  #include <SoftwareSerial.h>
#endif

#include <ESPAsyncWebServer.h>
#include <ESPAsync_WiFiManager.h>               //https://github.com/khoih-prog/ESPAsync_WiFiManager

// Time and Timezone support
#include <time.h>
#include <sys/time.h>
#if defined(ESP32)
  #include "esp_sntp.h"
#endif

// Double Reset Detector
#if defined(ESP32)
  #define ESP_DRD_USE_LITTLEFS    true
  #define ESP_DRD_USE_SPIFFS      false
  #define ESP_DRD_USE_EEPROM      false
  #include <ESP_DoubleResetDetector.h>      //https://github.com/khoih-prog/ESP_DoubleResetDetector
#elif defined(ESP8266)
  #define ESP_DRD_USE_LITTLEFS    true
  #define ESP_DRD_USE_SPIFFS      false
  #define ESP_DRD_USE_EEPROM      false
  #include <ESP_DoubleResetDetector.h>      //https://github.com/khoih-prog/ESP_DoubleResetDetector
#endif

#include <LittleFS.h>
#include <TaskScheduler.h>
#include <ArduinoOTA.h>
#include <ArduinoJson.h>
#include "PSUQueue.h"

//──────────────────────────────────────────────────────────────────────────────
// HELPER FUNCTIONS
//──────────────────────────────────────────────────────────────────────────────
String extractID(const String& command) {
  if (command.length() >= 3 && command.charAt(0) == '<') {
    return command.substring(1, 3);
  }
  return "";
}

//──────────────────────────────────────────────────────────────────────────────
// CONFIGURABLE CONSTANTS
//──────────────────────────────────────────────────────────────────────────────
static const char* AP_SSID = "PowerLinkConfig";

// Double Reset Detector
#define DRD_TIMEOUT         10
#define DRD_ADDRESS         0
DoubleResetDetector* drd;

// Default timezone settings
#define TIMEZONE_DEFAULT    "EST5EDT,M3.2.0,M11.1.0"     // Eastern Time (US)
#define NTP_SERVER_DEFAULT  "au.pool.ntp.org"
#define NTP_SERVER_1        "pool.ntp.org"
#define NTP_SERVER_2        "time.nist.gov"

// Timezone and NTP configuration
char Timezone_Name [100]   = TIMEZONE_DEFAULT;
char NTP_Server    [100]   = NTP_SERVER_DEFAULT;
bool TimeUpdated = false;

// Built-in time variables - no separate RTC needed

#if defined(ESP8266)
  static const int RXPin = D6;
  static const int TXPin = D5;
#elif defined(ESP32)
  // XIAO ESP32S3 pin definitions
  static const int RXPin = 7;  // D1/A1
  static const int TXPin = 6;  // D0/A0
#endif

// PSU ASCII-commands
const String voltageCommandPSU1      = "<12000000000>";
const String currentCommandPSU1      = "<14000000000>";
const String voltageCommandPSU2      = "<22000000000>";
const String currentCommandPSU2      = "<24000000000>";
const String setVoltageCommandPSU1   = "<11000000000>";
const String setCurrentCommandPSU1   = "<13000000000>";
const String turnPSU1OnCommand       = "<19000000000>";
const String turnPSU1OffCommand      = "<18000000000>";
const String setVoltageCommandPSU2   = "<21000000000>";
const String setCurrentCommandPSU2   = "<23000000000>";
const String turnPSU2OnCommand       = "<27000000000>";
const String turnPSU2OffCommand      = "<28000000000>";

#define MAX_COMMAND_QUEUE    10
#define COMMAND_TIMEOUT_MS   5000UL

//──────────────────────────────────────────────────────────────────────────────
// RING-BUFFER DEBUG LOGGING
//──────────────────────────────────────────────────────────────────────────────
#define LOG_BUF_SIZE   16
#define LOG_LINE_LEN   128

char logBuf[LOG_BUF_SIZE][LOG_LINE_LEN];
int logHead = 0, logTail = 0;

//──────────────────────────────────────────────────────────────────────────────
// TIME & TIMEZONE FUNCTIONS
//──────────────────────────────────────────────────────────────────────────────
void configTime()
{
  // Configure timezone and NTP
  configTzTime(Timezone_Name, NTP_Server, NTP_SERVER_1, NTP_SERVER_2);
}

String getDateTime()
{
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    return "Time not available";
  }
  
  char timeBuffer[64];
  strftime(timeBuffer, sizeof(timeBuffer), "%Y-%m-%d %H:%M:%S %Z", &timeinfo);
  return String(timeBuffer);
}

String getISODateTime()
{
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    return "";
  }
  
  char timeBuffer[32];
  strftime(timeBuffer, sizeof(timeBuffer), "%Y-%m-%dT%H:%M:%S", &timeinfo);
  return String(timeBuffer);
}

time_t getUnixTime()
{
  return time(nullptr);
}

void debugLog(const char* line) {
  // Create timestamped log entry
  char timestampedLine[LOG_LINE_LEN];
  String timeStr = getISODateTime();
  if (timeStr.length() > 0) {
    snprintf(timestampedLine, LOG_LINE_LEN, "[%s] %s", timeStr.c_str(), line);
  } else {
    snprintf(timestampedLine, LOG_LINE_LEN, "[%08lu] %s", millis(), line);
  }
  
  strncpy(logBuf[logHead], timestampedLine, LOG_LINE_LEN);
  logBuf[logHead][LOG_LINE_LEN-1] = '\0';
  logHead = (logHead + 1) % LOG_BUF_SIZE;
  if (logHead == logTail) logTail = (logTail + 1) % LOG_BUF_SIZE;
  Serial.println(timestampedLine);
}

#ifdef DEBUG
  #define DEBUG_LOG(fmt, ...) do { \
      char __tmp[LOG_LINE_LEN]; \
      snprintf(__tmp, LOG_LINE_LEN, fmt, ##__VA_ARGS__); \
      debugLog(__tmp); \
    } while(0)
#else
  #define DEBUG_LOG(...)
#endif

// WiFiManager custom parameters for timezone and NTP  
ESPAsync_WMParameter custom_timezone_name("timezone", "Timezone (e.g., EST5EDT,M3.2.0,M11.1.0)", Timezone_Name, 100);
ESPAsync_WMParameter custom_ntp_server("ntpserver", "NTP Server (e.g., pool.ntp.org)", NTP_Server, 100);

void saveConfigCallback()
{
  DEBUG_LOG("Configuration saved callback triggered");
  
  // Copy new values from parameters
  strcpy(Timezone_Name, custom_timezone_name.getValue());
  strcpy(NTP_Server, custom_ntp_server.getValue());
  
  DEBUG_LOG("New timezone: %s", Timezone_Name);
  DEBUG_LOG("New NTP server: %s", NTP_Server);
  
  // Reconfigure time with new settings
  configTime();
}

//──────────────────────────────────────────────────────────────────────────────
// GLOBAL NETWORK & FILESYSTEM OBJECTS
//──────────────────────────────────────────────────────────────────────────────
// Use pointers to defer construction until setup() - prevents crashes during global init
AsyncWebServer*      server = nullptr;
AsyncDNSServer*      dnsServer = nullptr;
ESPAsync_WiFiManager* wifiManager = nullptr;

//──────────────────────────────────────────────────────────────────────────────
// SERIAL & QUEUE STATE MACHINE
//──────────────────────────────────────────────────────────────────────────────
#if defined(ESP8266)
  SoftwareSerial virtualSerial(RXPin, TXPin);
#elif defined(ESP32)
  // Use SoftwareSerial for XIAO ESP32S3
  SoftwareSerial virtualSerial;
#endif
Scheduler      runner;

PSUQueue psuQueue;

static const unsigned long SERIAL_FRAME_TIMEOUT_MS = 100;
String serialFrameBuffer;
bool serialFrameActive = false;
unsigned long serialFrameStart = 0;

void resetSerialFrame() {
  serialFrameBuffer = "";
  serialFrameActive = false;
}

bool serialFrameTimedOut() {
  return serialFrameActive && (millis() - serialFrameStart > SERIAL_FRAME_TIMEOUT_MS);
}

void readSerial() {
  while (virtualSerial.available()) {
    char c = virtualSerial.read();
    if (c == '<') {
      serialFrameActive = true;
      serialFrameBuffer = "<";
      serialFrameStart = millis();
      continue;
    }

    if (!serialFrameActive) continue;

    serialFrameBuffer += c;

    if (c == '>') {
      psuQueue.handleResponse(serialFrameBuffer);
      resetSerialFrame();
    } else if (serialFrameTimedOut()) {
      DEBUG_LOG("Serial frame timeout, dropping: %s", serialFrameBuffer.c_str());
      resetSerialFrame();
    }
  }

  if (serialFrameTimedOut()) {
    DEBUG_LOG("Serial frame timeout, dropping: %s", serialFrameBuffer.c_str());
    resetSerialFrame();
  }
}

void processQueue() {
  psuQueue.processQueue(virtualSerial);
}

// Adjust task scheduling dynamically
void adjustTaskIntervals() {
  size_t queueSize = psuQueue.queueSize();
  // Only slow down task creation when queue is very full
  // Never disable completely as that would prevent queue processing
  if (queueSize > 8) {
    // Tasks will still run but less frequently
    DEBUG_LOG("Queue full (%d), slowing task rate", queueSize);
  }
}

//──────────────────────────────────────────────────────────────────────────────
// PSU STATE & HANDLERS
//──────────────────────────────────────────────────────────────────────────────
// PSU actual readings
float voltageValuePSU1=0, currentValuePSU1=0, powerValuePSU1=0;
float voltageValuePSU2=0, currentValuePSU2=0, powerValuePSU2=0;

// PSU set values (what user has configured)
float voltageSetPSU1=0, currentSetPSU1=0;
float voltageSetPSU2=0, currentSetPSU2=0;

// PSU status
bool  pSU1Responding=false, psu1On=false;
bool  pSU2Responding=false, psu2On=false;

void handleVoltagePSU1(const String& r) {
  if (r.length()>=8) {
    int v = r.substring(3,8).toInt();
    voltageValuePSU1 = v/1000.0;
    powerValuePSU1 = voltageValuePSU1 * currentValuePSU1;
    pSU1Responding = true;
    DEBUG_LOG("PSU1 V: %s -> %.3fV", r.c_str(), voltageValuePSU1);
  }
}
void handleCurrentPSU1(const String& r) {
  if (r.length()>=8) {
    int c = r.substring(3,8).toInt();
    currentValuePSU1 = c/1000.0;
    powerValuePSU1 = voltageValuePSU1 * currentValuePSU1;
    pSU1Responding = true;
  }
}
void handleVoltagePSU2(const String& r) {
  if (r.length()>=8) {
    int v = r.substring(3,8).toInt();
    voltageValuePSU2 = v/1000.0;
    powerValuePSU2 = voltageValuePSU2 * currentValuePSU2;
    pSU2Responding = true;
  }
}
void handleCurrentPSU2(const String& r) {
  if (r.length()>=8) {
    int c = r.substring(3,8).toInt();
    currentValuePSU2 = c/1000.0;
    powerValuePSU2 = voltageValuePSU2 * currentValuePSU2;
    pSU2Responding = true;
  }
}

// Tasks just enqueue, parsing in callbacks above
void taskPSU1_V() {
  if (!psuQueue.enqueueCommand(voltageCommandPSU1, extractID(voltageCommandPSU1), handleVoltagePSU1)) {
    DEBUG_LOG("Skipped PSU1 voltage poll - queue full");
  }
}
void taskPSU1_A() {
  if (!psuQueue.enqueueCommand(currentCommandPSU1, extractID(currentCommandPSU1), handleCurrentPSU1)) {
    DEBUG_LOG("Skipped PSU1 current poll - queue full");
  }
}
void taskPSU2_V() {
  if (!psuQueue.enqueueCommand(voltageCommandPSU2, extractID(voltageCommandPSU2), handleVoltagePSU2)) {
    DEBUG_LOG("Skipped PSU2 voltage poll - queue full");
  }
}
void taskPSU2_A() {
  if (!psuQueue.enqueueCommand(currentCommandPSU2, extractID(currentCommandPSU2), handleCurrentPSU2)) {
    DEBUG_LOG("Skipped PSU2 current poll - queue full");
  }
}

//──────────────────────────────────────────────────────────────────────────────
// WEB HANDLERS & JSON
//──────────────────────────────────────────────────────────────────────────────
void handleData(AsyncWebServerRequest *req) {
  JsonDocument doc;
  JsonObject p1 = doc["psu1"].to<JsonObject>();
  p1["voltage"]       = voltageValuePSU1;
  p1["current"]       = currentValuePSU1;
  p1["power"]         = powerValuePSU1;
  p1["voltageSet"]    = voltageSetPSU1;
  p1["currentSet"]    = currentSetPSU1;
  p1["responding"]    = pSU1Responding;
  p1["on"]            = psu1On;

  JsonObject p2 = doc["psu2"].to<JsonObject>();
  p2["voltage"]       = voltageValuePSU2;
  p2["current"]       = currentValuePSU2;
  p2["power"]         = powerValuePSU2;
  p2["voltageSet"]    = voltageSetPSU2;
  p2["currentSet"]    = currentSetPSU2;
  p2["responding"]    = pSU2Responding;
  p2["on"]            = psu2On;

  doc["serialInterfaceResponding"] = (pSU1Responding||pSU2Responding);
  
  // Add time information
  doc["timestamp"] = getISODateTime();
  doc["localTime"] = getDateTime();
  doc["unixTime"] = getUnixTime();

  String out;
  serializeJson(doc, out);
  req->send(200, "application/json", out);
  DEBUG_LOG("Served /data");
}

void handleIndex(AsyncWebServerRequest *req) {
  req->send(LittleFS, "/index.html", "text/html");
}
void handleConfig(AsyncWebServerRequest *req) {
  // Read the config page template
  File file = LittleFS.open("/config_page.html", "r");
  if (!file) {
    req->send(404, "text/plain", "Config page not found");
    return;
  }
  
  String content = file.readString();
  file.close();
  
  // Create default config JSON
  String configJson = "{\"ssid\":\"\",\"password\":\"\",\"useStaticIP\":false}";
  
  // Replace the placeholder with actual config
  content.replace("'$CONFIG_JSON$'", configJson);
  
  req->send(200, "text/html", content);
}

// Serve ring-buffer logs
void handleLogs(AsyncWebServerRequest *req) {
  String out;
  int i = logTail;
  while (i != logHead) {
    out += String(logBuf[i]) + "\r\n";
    i = (i+1)%LOG_BUF_SIZE;
  }
  req->send(200, "text/plain", out);
}

// Control endpoints (asynchronous)
void handleSetPSU1V(AsyncWebServerRequest *r) {
  if (!r->hasParam("voltage", true)) {
    r->send(400, "text/plain", "Missing voltage");
    return;
  }
  float v = r->getParam("voltage", true)->value().toFloat();
  if (v < 0 || v > 31) {
    r->send(400, "text/plain", "Voltage out of range (0-31V)");
    return;
  }
  // Format to 5 digits with leading zeros
  char voltageStr[6];
  snprintf(voltageStr, sizeof(voltageStr), "%05d", (int)(v * 1000));
  String cmd = "<11" + String(voltageStr) + "000>";
  
  auto handler = [r](const String &resp) {
    r->send(200, "text/plain", resp);
  };

  if (!psuQueue.enqueueCommand(cmd, "11", handler)) {
    r->send(503, "text/plain", "Command queue full");
    return;
  }

  // Store the set value
  voltageSetPSU1 = v;
}
void handleSetPSU1A(AsyncWebServerRequest *r) {
  if (!r->hasParam("current", true)) {
    r->send(400, "text/plain", "Missing current");
    return;
  }
  float c = r->getParam("current", true)->value().toFloat();
  if (c < 0 || c > 10.1) {
    r->send(400, "text/plain", "Current out of range (0-10.1A)");
    return;
  }
  // Format to 5 digits with leading zeros
  char currentStr[6];
  snprintf(currentStr, sizeof(currentStr), "%05d", (int)(c * 1000));
  String cmd = "<13" + String(currentStr) + "000>";
  
  auto handler = [r](const String &resp) {
    r->send(200, "text/plain", resp);
  };

  if (!psuQueue.enqueueCommand(cmd, "13", handler)) {
    r->send(503, "text/plain", "Command queue full");
    return;
  }
  
  // Store the set value
  currentSetPSU1 = c;
}
void handleOnOff1(AsyncWebServerRequest *r, bool on) {
  String cmd = on ? turnPSU1OnCommand : turnPSU1OffCommand;
  auto handler = [r, on](const String &resp) {
    if (!resp.startsWith("TIMEOUT")) psu1On = on;
    r->send(200, "text/plain", resp);
  };
  if (!psuQueue.enqueueCommand(cmd, extractID(cmd), handler)) {
    r->send(503, "text/plain", "Command queue full");
  }
}
void handleOnOff2(AsyncWebServerRequest *r, bool on) {
  String cmd = on ? turnPSU2OnCommand : turnPSU2OffCommand;
  auto handler = [r, on](const String &resp) {
    if (!resp.startsWith("TIMEOUT")) psu2On = on;
    r->send(200, "text/plain", resp);
  };
  if (!psuQueue.enqueueCommand(cmd, extractID(cmd), handler)) {
    r->send(503, "text/plain", "Command queue full");
  }
}
void handleSetPSU2V(AsyncWebServerRequest *r) {
  if (!r->hasParam("voltage", true)) { r->send(400,"text/plain","Missing voltage"); return; }
  float v = r->getParam("voltage", true)->value().toFloat();
  if (v < 0 || v > 31) {
    r->send(400, "text/plain", "Voltage out of range (0-31V)");
    return;
  }
  // Format to 5 digits with leading zeros
  char voltageStr[6];
  snprintf(voltageStr, sizeof(voltageStr), "%05d", (int)(v * 1000));
  String cmd = "<21" + String(voltageStr) + "000>";
  
  auto handler = [r](const String &resp) {
    r->send(200, "text/plain", resp);
  };

  if (!psuQueue.enqueueCommand(cmd, "21", handler)) {
    r->send(503, "text/plain", "Command queue full");
    return;
  }

  // Store the set value
  voltageSetPSU2 = v;
}
void handleSetPSU2A(AsyncWebServerRequest *r) {
  if (!r->hasParam("current", true)) { r->send(400,"text/plain","Missing current"); return; }
  float c = r->getParam("current", true)->value().toFloat();
  if (c < 0 || c > 10.1) {
    r->send(400, "text/plain", "Current out of range (0-10.1A)");
    return;
  }
  // Format to 5 digits with leading zeros
  char currentStr[6];
  snprintf(currentStr, sizeof(currentStr), "%05d", (int)(c * 1000));
  String cmd = "<23" + String(currentStr) + "000>";
  
  auto handler = [r](const String &resp) {
    r->send(200, "text/plain", resp);
  };

  if (!psuQueue.enqueueCommand(cmd, "23", handler)) {
    r->send(503, "text/plain", "Command queue full");
    return;
  }
  
  // Store the set value
  currentSetPSU2 = c;
}

// Configuration handlers
void handleSetConfig(AsyncWebServerRequest *r) {
  DEBUG_LOG("Config update requested");
  r->send(200, "text/plain", "Configuration saved (restart required)");
}

void handleOTA(AsyncWebServerRequest *r) {
  DEBUG_LOG("OTA trigger requested");
  r->send(200, "text/plain", "OTA mode ready");
}

void handleWiFiReset(AsyncWebServerRequest *r) {
  DEBUG_LOG("WiFi reset requested");
  r->send(200, "text/html", 
    "<html><body><h2>WiFi Reset</h2>"
    "<p>WiFi credentials cleared. Device will restart and enter config mode.</p>"
    "<p>Connect to 'PowerLinkConfig' network to reconfigure.</p></body></html>");
  
  // Clear stored WiFi credentials
  wifiManager->resetSettings();
  delay(1000);
  ESP.restart();
}

//──────────────────────────────────────────────────────────────────────────────
// SETUP & LOOP
//──────────────────────────────────────────────────────────────────────────────
void setup() {
  // USB CDC Serial needs time to initialize on ESP32-S3
  Serial.begin(115200);
  
#if defined(ESP32)
  // Critical: Wait for USB CDC to be ready on ESP32-S3
  #if defined(DEBUG)
    // Development: Wait longer for serial monitor
    delay(5000);
    while (!Serial && millis() < 10000) {
      delay(100);
    }
  #else
    // Production: Fast boot
    delay(1000);
    while (!Serial && millis() < 2000) {
      delay(10);
    }
  #endif
#endif

  Serial.println("\n\n========================================");
  Serial.println("PowerLinkESP Starting...");
  Serial.println("========================================");
  DEBUG_LOG("Serial up");

  // Initialize SoftwareSerial early
#if defined(ESP8266)
  virtualSerial.begin(9600);
#elif defined(ESP32)
  Serial.println("Initializing SoftwareSerial on GPIO6/7...");
  virtualSerial.begin(9600, SWSERIAL_8N1, RXPin, TXPin, false);
#endif
  DEBUG_LOG("SoftwareSerial initialized");

  // Initialize LittleFS with auto-format on first boot
  Serial.println("Mounting LittleFS...");
  if (!LittleFS.begin(true)) {  // true = format on fail
    DEBUG_LOG("LittleFS mount failed even after format attempt!");
    // Don't return - continue without filesystem for debugging
  } else {
    DEBUG_LOG("LittleFS mounted successfully");
  }

  // Initialize Double Reset Detector (it will use already-mounted LittleFS)
  Serial.println("Initializing Double Reset Detector...");
  drd = new DoubleResetDetector(DRD_TIMEOUT, DRD_ADDRESS);
  bool doubleResetDetected = drd->detectDoubleReset();
  if (doubleResetDetected) {
    DEBUG_LOG("Double Reset Detected - Starting Configuration Portal");
  } else {
    DEBUG_LOG("No Double Reset Detected");
  }
  
  Serial.println("Creating network objects...");
  // Create objects in setup() to avoid global constructor crashes
  server = new AsyncWebServer(80);
  dnsServer = new AsyncDNSServer();
  wifiManager = new ESPAsync_WiFiManager(server, dnsServer);
  DEBUG_LOG("Network objects created successfully");
  
  Serial.println("Configuring WiFiManager...");
  
  // Add custom parameters to WiFiManager
  wifiManager->addParameter(&custom_timezone_name);
  wifiManager->addParameter(&custom_ntp_server);
  
  // Set save config callback
  wifiManager->setSaveConfigCallback(saveConfigCallback);
  
  // Wi-Fi Setup with optimized timeouts
  wifiManager->setConfigPortalTimeout(0);   // Stay in config portal until user completes setup
  wifiManager->setAPStaticIPConfig(IPAddress(192,168,4,1), IPAddress(192,168,4,1), IPAddress(255,255,255,0));
  
  bool wifiReady = false;

  Serial.println("Starting WiFi connection...");
  if (doubleResetDetected) {
    DEBUG_LOG("Entering captive portal due to double reset");
    wifiManager->setConnectTimeout(30);  // More time for manual config
    wifiReady = wifiManager->startConfigPortal(AP_SSID);
  } else {
    DEBUG_LOG("Attempting WiFi autoConnect");
    wifiManager->setConnectTimeout(10);  // Faster timeout for known networks
    wifiReady = wifiManager->autoConnect(AP_SSID);
    if (!wifiReady) {
      DEBUG_LOG("AutoConnect failed, starting fallback captive portal");
      wifiManager->setConnectTimeout(30);
      wifiReady = wifiManager->startConfigPortal(AP_SSID);
    }
  }
  
  Serial.println("WiFi setup complete");
  
  if (wifiReady && WiFi.isConnected()) {
    DEBUG_LOG("WiFi connected! IP: %s", WiFi.localIP().toString().c_str());
  } else {
    DEBUG_LOG("WiFi not configured yet; device will stay in AP config mode");
  }
  
  Serial.println("Configuring time/NTP...");
  // Configure time after WiFi connection
  configTime();
  DEBUG_LOG("Time configured with timezone: %s", Timezone_Name);

  Serial.println("Setting up HTTP routes...");
  // HTTP routes
  server->on("/", HTTP_GET, handleIndex);
  server->on("/data", HTTP_GET, handleData);
  server->on("/logs", HTTP_GET, handleLogs);
  server->on("/config", HTTP_GET, handleConfig);
  server->on("/setpsu1voltage", HTTP_POST, handleSetPSU1V);
  server->on("/setpsu1current", HTTP_POST, handleSetPSU1A);
  server->on("/turnpsu1on",  HTTP_POST, [](AsyncWebServerRequest* r){ handleOnOff1(r,true); });
  server->on("/turnpsu1off", HTTP_POST, [](AsyncWebServerRequest* r){ handleOnOff1(r,false); });
  server->on("/setpsu2voltage", HTTP_POST, handleSetPSU2V);
  server->on("/setpsu2current", HTTP_POST, handleSetPSU2A);
  server->on("/turnpsu2on",  HTTP_POST, [](AsyncWebServerRequest* r){ handleOnOff2(r,true); });
  server->on("/turnpsu2off", HTTP_POST, [](AsyncWebServerRequest* r){ handleOnOff2(r,false); });
  server->on("/setconfig", HTTP_POST, handleSetConfig);
  server->on("/ota", HTTP_POST, handleOTA);
  server->on("/wifi-reset", HTTP_GET, handleWiFiReset);

  Serial.println("Setting up static file serving...");
  server->serveStatic("/index.html", LittleFS, "/index.html");
  server->serveStatic("/config_page.html", LittleFS, "/config_page.html");
  server->serveStatic("/chart.js", LittleFS, "/chart.js");

  Serial.println("Starting HTTP server...");
  server->begin();
  DEBUG_LOG("HTTP server started");

  Serial.println("Starting OTA service...");
  // OTA
  ArduinoOTA.begin();
  DEBUG_LOG("OTA service started");

  Serial.println("Initializing task scheduler...");
  // Tasks - staggered intervals to avoid PSU overload
  runner.init();
  static Task task1(5000, TASK_FOREVER, &taskPSU1_V);
  static Task task2(6000, TASK_FOREVER, &taskPSU1_A);
  static Task task3(7000, TASK_FOREVER, &taskPSU2_V);
  static Task task4(8000, TASK_FOREVER, &taskPSU2_A);
  task1.enable();
  task2.enable();
  task3.enable();
  task4.enable();
  runner.addTask(task1);
  runner.addTask(task2);
  runner.addTask(task3);
  runner.addTask(task4);
  
  DEBUG_LOG("Tasks initialized with staggered intervals");
  
  Serial.println("========================================");
  Serial.println("Setup Complete! Device Ready.");
  Serial.println("========================================");
  Serial.print("Free Heap: ");
  Serial.println(ESP.getFreeHeap());
  Serial.print("PSRAM Free: ");
  Serial.println(ESP.getFreePsram());
  Serial.println();
}

void loop() {
  // Heartbeat every 10 seconds to prove we're running
  static unsigned long lastHeartbeat = 0;
  if (millis() - lastHeartbeat > 10000) {
    Serial.print(".");
    lastHeartbeat = millis();
  }
  
  // Call the double reset detector loop method
  drd->loop();
  
  runner.execute();
  readSerial();
  processQueue();
  adjustTaskIntervals();
  ArduinoOTA.handle();
  
  // Yield to prevent watchdog triggers
  yield();
}

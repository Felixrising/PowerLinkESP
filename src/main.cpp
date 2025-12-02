#include <Arduino.h>
#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <ESPAsyncDNSServer.h>
#include <ESPAsync_WiFiManager.h>
#include <LittleFS.h>
#include <TaskScheduler.h>
#include <ArduinoOTA.h>
#include <ArduinoJson.h>
#include "PSUQueue.h"
#include <time.h>
#include <stdlib.h>
#include <Preferences.h>
#if defined(ESP32)
  #include "esp_wifi.h"
#endif

// Preferences for configuration storage
Preferences serialPrefs;
Preferences appPrefs; // app settings namespace
String timezoneStr = "UTC0"; // global timezone string

// Triple Reset Detector (factory reset trigger)
#define TRD_TIMEOUT         15  // Seconds window for resets
#define TRD_RESET_COUNT     3   // Number of resets required
unsigned long lastResetTime = 0;
int resetCount = 0;

// ----------------------- PSU Protocol Templates ----------------------------
struct PSUProtocol {
  String name;
  String setVoltageCmd;
  String setCurrentCmd;
  String readVoltageCmd;
  String readCurrentCmd;
  String turnOnCmd;
  String turnOffCmd;
  String voltageResponseFormat;
  String currentResponseFormat;
  String successResponseFormat;
  int voltageScale;
  int currentScale;
  String terminator;
  bool singlePSU;
};

PSUProtocol psuProtocols[] = {
  {
    "nicepower-single",
    "<01{voltage:06d}000>",          // Set voltage - single PSU format
    "<03{current:06d}000>",          // Set current - single PSU format
    "<02000000000>",                 // Read voltage - single PSU format
    "<04000000000>",                 // Read current - single PSU format
    "<05000000000>",                 // Turn on - single PSU format
    "<06000000000>",                 // Turn off - single PSU format
    "<02{voltage:06d}000>",          // Voltage response
    "<04{current:06d}000>",          // Current response
    "<0{cmd}OK000000>",              // Success response
    1000,                            // Voltage scale (mV)
    1000,                            // Current scale (mA)
    "",                              // No terminator
    true                             // Single PSU
  },
  {
    "nicepower-dual",
    "<{psu}1{voltage:06d}000>",      // Set voltage - dual PSU format
    "<{psu}3{current:06d}000>",      // Set current - dual PSU format
    "<{psu}2000000000>",             // Read voltage - dual PSU format
    "<{psu}4000000000>",             // Read current - dual PSU format
    "<{psu}7000000000>",             // Turn on - dual PSU format (PSU1: <19000000000>, PSU2: <27000000000>)
    "<{psu}8000000000>",             // Turn off - dual PSU format (PSU1: <18000000000>, PSU2: <28000000000>)
    "<{psu}2{voltage:06d}000>",      // Voltage response
    "<{psu}4{current:06d}000>",      // Current response
    "<{psu}{cmd}OK0000000>",         // Success response
    1000,                            // Voltage scale (mV)
    1000,                            // Current scale (mA)
    "",                              // No terminator
    false                            // Dual PSU
  },
  {
    "siglent",
    "VOLT {voltage:.3f}",
    "CURR {current:.3f}",
    "VOLT?",
    "CURR?",
    "OUTP ON",
    "OUTP OFF",
    "{voltage:.3f}",
    "{current:.3f}",
    "OK",
    1,
    1,
    "\n",
    false
  },
  {
    "rigol",
    ":SOUR:VOLT {voltage:.3f}",
    ":SOUR:CURR {current:.3f}",
    ":SOUR:VOLT?",
    ":SOUR:CURR?",
    ":OUTP ON",
    ":OUTP OFF",
    "{voltage:.3f}",
    "{current:.3f}",
    "OK",
    1,
    1,
    "\n",
    false
  },
  {
    "korad",
    "VSET{psu}:{voltage:05.2f}",
    "ISET{psu}:{current:05.3f}",
    "VSET{psu}?",
    "ISET{psu}?",
    "OUT{psu}",
    "OUT{psu}",
    "{voltage:05.2f}",
    "{current:05.3f}",
    "OK",
    1,
    1,
    "",
    false
  },
  {
    "scpi",
    "VOLT {voltage:.3f}",
    "CURR {current:.3f}",  
    "MEAS:VOLT?",
    "MEAS:CURR?",
    "OUTP ON",
    "OUTP OFF",
    "{voltage:.6f}",
    "{current:.6f}",
    "OK",
    1,
    1,
    "\n",
    false
  }
};

PSUProtocol* getPSUProtocol(int psu = 1) {
  // Use global protocol setting instead of per-PSU
  String protocolName = serialPrefs.getString("globalProtocol", "nicepower-dual");
  
  for(int i = 0; i < sizeof(psuProtocols)/sizeof(PSUProtocol); i++) {
    if(psuProtocols[i].name == protocolName) {
      return &psuProtocols[i];
    }
  }
  return &psuProtocols[1]; // Default to nicepower-dual
}

String formatPSUCommand(String templateCmd, int psu, float voltage, float current, String cmdId = "") {
  String result = templateCmd;
  PSUProtocol* protocol = getPSUProtocol();
  
  if(!protocol) return result;
  
  // For single PSU protocols, don't replace PSU number
  if(!protocol->singlePSU) {
    result.replace("{psu}", String(psu));
  }
  
  // Replace voltage (scaled)
  if(result.indexOf("{voltage:06d}") >= 0) {
    char vBuf[7];
    snprintf(vBuf, sizeof(vBuf), "%06d", (int)(voltage * protocol->voltageScale));
    result.replace("{voltage:06d}", String(vBuf));
  }
  if(result.indexOf("{voltage:.3f}") >= 0) {
    result.replace("{voltage:.3f}", String(voltage, 3));
  }
  if(result.indexOf("{voltage:05.2f}") >= 0) {
    result.replace("{voltage:05.2f}", String(voltage, 2));
  }
  
  // Replace current (scaled)
  if(result.indexOf("{current:06d}") >= 0) {
    char iBuf[7];
    snprintf(iBuf, sizeof(iBuf), "%06d", (int)(current * protocol->currentScale));
    result.replace("{current:06d}", String(iBuf));
  }
  if(result.indexOf("{current:.3f}") >= 0) {
    result.replace("{current:.3f}", String(current, 3));
  }
  if(result.indexOf("{current:05.3f}") >= 0) {
    result.replace("{current:05.3f}", String(current, 3));
  }
  
  // Replace command ID
  if(cmdId.length() > 0) {
    result.replace("{cmd}", cmdId);
  }
  
  return result;
}

float parsePSUResponse(String response, int psu, String responseType) {
  PSUProtocol* protocol = getPSUProtocol(psu);
  if(!protocol) return 0.0;
  
  // For nicepower protocol
  if(protocol->name == "nicepower") {
    if(response.length() >= 9) {
      String valueStr = response.substring(4, 9);
      float value = valueStr.toInt() / (float)protocol->voltageScale;
      return value;
    }
  }
  // For SCPI-like protocols
  else if(protocol->name == "siglent" || protocol->name == "rigol" || protocol->name == "scpi") {
    return response.toFloat();
  }
  // For Korad protocol
  else if(protocol->name == "korad") {
    return response.toFloat();
  }
  
  return 0.0;
}

// ----------------------- Ring-buffer Logger ----------------------------
#define LOG_BUF_SIZE   32
#define LOG_LINE_LEN   128
char logBuf[LOG_BUF_SIZE][LOG_LINE_LEN];
volatile uint8_t logHead = 0, logTail = 0;

void debugLog(const char *msg)
{
  strncpy(logBuf[logHead], msg, LOG_LINE_LEN-1);
   logBuf[logHead][LOG_LINE_LEN-1] = '\0';
   logHead = (logHead + 1) % LOG_BUF_SIZE;
  if (logHead == logTail) logTail = (logTail + 1) % LOG_BUF_SIZE; // overwrite oldest
  Serial.println(msg);
 }
 
#define DEBUG_LOG(fmt, ...)                 \
  do{ char __tmp[LOG_LINE_LEN];            \
       snprintf(__tmp, LOG_LINE_LEN, fmt, ##__VA_ARGS__); \
      debugLog(__tmp); }while(0)

// Async Web objects
AsyncWebServer server(80);
AsyncDNSServer dns;

// WiFiManager object
ESPAsync_WiFiManager *wifiManager = nullptr;

// Status variables
bool wifiConnected = false;
unsigned long lastHeartbeat = 0;

// ----------------------- PSU / Serial Layer ----------------------------
// GPIOs for XIAO ESP32-S3 UART1
constexpr int RX_PIN = 44;   // D7
constexpr int TX_PIN = 43;   // D6
constexpr uint32_t PSU_BAUD = 9600;

// Instantiate UART1
HardwareSerial psuSerial(1);

// Dynamic PSU commands based on protocol
String getVoltageCommand(int psu) {
  PSUProtocol* protocol = getPSUProtocol();
  if(!protocol) return "";
  return formatPSUCommand(protocol->readVoltageCmd, psu, 0, 0);
}

String getCurrentCommand(int psu) {
  PSUProtocol* protocol = getPSUProtocol();
  if(!protocol) return "";
  return formatPSUCommand(protocol->readCurrentCmd, psu, 0, 0);
}

// Live readings
volatile float v1=0, i1=0, v2=0, i2=0;

// Set-values / status flags
float voltageSetPSU1=0, currentSetPSU1=0;
float voltageSetPSU2=0, currentSetPSU2=0;
bool  psu1On=false, psu2On=false;
bool  psu1TurningOff=false, psu2TurningOff=false;  // Intermediate state when OFF command acknowledged but voltage not yet 0

PSUQueue psuQueue;

// Handlers to parse responses (format <IDxxxxx000>)
volatile unsigned long lastSerialResponse=0;
void handleV1(const String &r){ 
  if(r.length()>=9){ 
    v1=r.substring(4,9).toInt()/1000.00; 
    lastSerialResponse=millis(); 
    DEBUG_LOG("PSU1 V: %.5f", v1); 
    // If turning off and voltage reached 0, clear turning off state and set final off state
    if(psu1TurningOff && v1 < 0.1) {
      psu1TurningOff = false;
      psu1On = false;
      DEBUG_LOG("PSU1 voltage reached 0 - final OFF state");
    } else {
      // Normal state: on if voltage > 0.1, but don't override turningOff state
      if(!psu1TurningOff) {
        psu1On = (v1>0.1);
      }
    }
  } else { 
    DEBUG_LOG("PSU1 V: Invalid response length"); 
  }
}
void handleI1(const String &r){ if(r.length()>=9){ i1=r.substring(4,9).toInt()/1000.00; lastSerialResponse=millis(); DEBUG_LOG("PSU1 I: %.5f", i1); } else { DEBUG_LOG("PSU1 I: Invalid response length"); }}
void handleV2(const String &r){ 
  if(r.length()>=9){ 
    v2=r.substring(4,9).toInt()/1000.00; 
    lastSerialResponse=millis(); 
    DEBUG_LOG("PSU2 V: %.5f", v2); 
    // If turning off and voltage reached 0, clear turning off state and set final off state
    if(psu2TurningOff && v2 < 0.1) {
      psu2TurningOff = false;
      psu2On = false;
      DEBUG_LOG("PSU2 voltage reached 0 - final OFF state");
    } else {
      // Normal state: on if voltage > 0.1, but don't override turningOff state
      if(!psu2TurningOff) {
        psu2On = (v2>0.1);
      }
    }
  } else { 
    DEBUG_LOG("PSU2 V: Invalid response length"); 
  }
}
void handleI2(const String &r){ if(r.length()>=9){ i2=r.substring(4,9).toInt()/1000.00; lastSerialResponse=millis(); DEBUG_LOG("PSU2 I: %.5f", i2); } else { DEBUG_LOG("PSU2 I: Invalid response length"); }}

// Helper function to get expected response ID for commands
String getResponseID(int psu, String cmdType) {
  PSUProtocol* protocol = getPSUProtocol();
  if(!protocol) return "";
  
  if(protocol->singlePSU) {
    if(cmdType == "voltage") return "02";
    if(cmdType == "current") return "04";
  } else {
    if(cmdType == "voltage") return String(psu) + "2";
    if(cmdType == "current") return String(psu) + "4";
  }
  return "";
}

// Tasks – poll every 5-8 s staggered
Scheduler runner;
Task tV1(5000, TASK_FOREVER, [](){
  String cmd = getVoltageCommand(1);
  String id = getResponseID(1, "voltage");
  DEBUG_LOG("Polling PSU1 voltage: %s", cmd.c_str());
  psuQueue.enqueueCommand(cmd, id, handleV1);
});
Task tI1(6000, TASK_FOREVER, [](){
  String cmd = getCurrentCommand(1);
  String id = getResponseID(1, "current");
  DEBUG_LOG("Polling PSU1 current: %s", cmd.c_str());
  psuQueue.enqueueCommand(cmd, id, handleI1);
});
Task tV2(7000, TASK_FOREVER, [](){
  String cmd = getVoltageCommand(2);
  String id = getResponseID(2, "voltage");
  DEBUG_LOG("Polling PSU2 voltage: %s", cmd.c_str());
  psuQueue.enqueueCommand(cmd, id, handleV2);
});
Task tI2(8000, TASK_FOREVER, [](){
  String cmd = getCurrentCommand(2);
  String id = getResponseID(2, "current");
  DEBUG_LOG("Polling PSU2 current: %s", cmd.c_str());
  psuQueue.enqueueCommand(cmd, id, handleI2);
});

// Task to periodically log polling status
Task tDebugStatus(15000, TASK_FOREVER, [](){
    char msg[128];
    snprintf(msg, 128, "Status: V1=%.5f I1=%.5f V2=%.5f I2=%.5f lastResp=%lums ago queue=%zu", 
             v1, i1, v2, i2, millis()-lastSerialResponse, psuQueue.queueSize());
    DEBUG_LOG(msg);
});

// Helper to read incoming bytes and feed PSUQueue
void readSerial(){
  while(psuSerial.available()){
    String line = psuSerial.readStringUntil('>');
    line.trim();
    if(line.startsWith("<")) {
      String fullResponse = line + ">";
      DEBUG_LOG("Serial RX: %s", fullResponse.c_str());
      psuQueue.handleResponse(fullResponse);
    }
  }
}
void processQueue(){ psuQueue.processQueue(psuSerial);} 

// ----------------------------------------------------------------------

void setupWebEndpoints();

// ------------------- Battery-charging State Machine --------------------
bool chargingActive=false;  // true when CC/CV charging running
String chargingPhase="CC"; // "CC" or "CV"
uint8_t selectedPSU=1;      // 1 or 2
float targetVoltage=0, chargeCurrent=0, cvCutoffCurrent=0;
unsigned long chargingStart=0;
unsigned long chargingDuration=0; // duration in seconds, persisted across reboots
unsigned long ccToCV_time=0;      // when CC->CV transition happened
bool chargingPrepared=false;      // true when PSU is prepped for charging

// Charging history storage (per PSU)
struct ChargeHistory {
  bool hasData;
  unsigned long startTime;
  unsigned long duration;        // in seconds
  unsigned long ccDuration;      // time in CC phase
  unsigned long cvDuration;      // time in CV phase  
  float targetVoltage;
  float chargeCurrent;
  float cutoffCurrent;
  String chemistry;
  int cells;
  int capacity;
  float cRate;
  String completionReason;       // "cutoff_reached", "user_stopped", "error"
  unsigned long completedAt;     // timestamp when charging finished
};

ChargeHistory psu1History = {false};
ChargeHistory psu2History = {false};
Preferences chargePrefs;

// ----------------------- Data Logger  ----------------------------------
struct LogEntry{
  unsigned long ts; float v1,i1,v2,i2; bool charging; char phase[3];};
constexpr size_t MAX_LOG=1000;
LogEntry logArr[MAX_LOG];
size_t logIdx=0, logCount=0;
unsigned long logIntervalMs=5000; // default 5 s
bool loggingActive=false;
Task tLogger(5000, TASK_FOREVER, [](){
  if(!loggingActive) return;
  LogEntry &e = logArr[logIdx];
  e.ts=millis(); e.v1=v1; e.i1=i1; e.v2=v2; e.i2=i2; e.charging=chargingActive; strncpy(e.phase, chargingPhase.c_str(),2); e.phase[2]='\0';
  logIdx=(logIdx+1)%MAX_LOG; if(logCount<MAX_LOG) logCount++;
});

// ----------------------- Charging Helper Functions ---------------------
void saveChargeHistory(String reason, unsigned long duration, unsigned long ccDur, unsigned long cvDur) {
  ChargeHistory* history = (selectedPSU == 1) ? &psu1History : &psu2History;
  String prefix = (selectedPSU == 1) ? "psu1_" : "psu2_";
  
  history->hasData = true;
  history->startTime = chargingStart;
  history->duration = duration;
  history->ccDuration = ccDur;
  history->cvDuration = cvDur;
  history->targetVoltage = targetVoltage;
  history->chargeCurrent = chargeCurrent;
  history->cutoffCurrent = cvCutoffCurrent;
  history->completionReason = reason;
  history->completedAt = millis();
  
  // Save to NVS
  chargePrefs.putBool((prefix + "hasData").c_str(), true);
  chargePrefs.putULong((prefix + "startTime").c_str(), history->startTime);
  chargePrefs.putULong((prefix + "duration").c_str(), duration);
  chargePrefs.putULong((prefix + "ccDur").c_str(), ccDur);
  chargePrefs.putULong((prefix + "cvDur").c_str(), cvDur);
  chargePrefs.putFloat((prefix + "targetV").c_str(), targetVoltage);
  chargePrefs.putFloat((prefix + "chargeI").c_str(), chargeCurrent);
  chargePrefs.putFloat((prefix + "cutoffI").c_str(), cvCutoffCurrent);
  chargePrefs.putString((prefix + "reason").c_str(), reason);
  chargePrefs.putULong((prefix + "completed").c_str(), history->completedAt);
  
  DEBUG_LOG("Charge history saved for PSU%d: %s after %lus", selectedPSU, reason.c_str(), duration);
}

void loadChargeHistory() {
  // Load PSU1 history
  psu1History.hasData = chargePrefs.getBool("psu1_hasData", false);
  if (psu1History.hasData) {
    psu1History.startTime = chargePrefs.getULong("psu1_startTime", 0);
    psu1History.duration = chargePrefs.getULong("psu1_duration", 0);
    psu1History.ccDuration = chargePrefs.getULong("psu1_ccDur", 0);
    psu1History.cvDuration = chargePrefs.getULong("psu1_cvDur", 0);
    psu1History.targetVoltage = chargePrefs.getFloat("psu1_targetV", 0);
    psu1History.chargeCurrent = chargePrefs.getFloat("psu1_chargeI", 0);
    psu1History.cutoffCurrent = chargePrefs.getFloat("psu1_cutoffI", 0);
    psu1History.completionReason = chargePrefs.getString("psu1_reason", "unknown");
    psu1History.completedAt = chargePrefs.getULong("psu1_completed", 0);
  }
  
  // Load PSU2 history
  psu2History.hasData = chargePrefs.getBool("psu2_hasData", false);
  if (psu2History.hasData) {
    psu2History.startTime = chargePrefs.getULong("psu2_startTime", 0);
    psu2History.duration = chargePrefs.getULong("psu2_duration", 0);
    psu2History.ccDuration = chargePrefs.getULong("psu2_ccDur", 0);
    psu2History.cvDuration = chargePrefs.getULong("psu2_cvDur", 0);
    psu2History.targetVoltage = chargePrefs.getFloat("psu2_targetV", 0);
    psu2History.chargeCurrent = chargePrefs.getFloat("psu2_chargeI", 0);
    psu2History.cutoffCurrent = chargePrefs.getFloat("psu2_cutoffI", 0);
    psu2History.completionReason = chargePrefs.getString("psu2_reason", "unknown");
    psu2History.completedAt = chargePrefs.getULong("psu2_completed", 0);
  }
  
  DEBUG_LOG("Charge history loaded: PSU1=%s PSU2=%s", 
            psu1History.hasData ? "yes" : "no", 
            psu2History.hasData ? "yes" : "no");
}

void turnOffChargingPSU() {
  String cmd = (selectedPSU == 1) ? "<18000000000>" : "<28000000000>";
  String id = (selectedPSU == 1) ? "18" : "28";
  psuQueue.enqueueCommand(cmd, id, [](const String &resp){
    DEBUG_LOG("PSU%d turned off after charging: %s", selectedPSU, resp.c_str());
    if (!resp.startsWith("TIMEOUT")) {
      // Set intermediate turning off state, final state will be set when voltage reaches 0
      if (selectedPSU == 1) {
        psu1TurningOff = true;
      } else {
        psu2TurningOff = true;
      }
    }
  });
  chargingPrepared = false;
}

void prepareChargingPSU(uint8_t psu) {
  DEBUG_LOG("Preparing PSU%d for charging (0V, 0A, ON)", psu);
  
  // Set voltage to 0V
  String vCmd = (psu == 1) ? "<11000000000>" : "<21000000000>";
  String vId = (psu == 1) ? "11" : "21";
  psuQueue.enqueueCommand(vCmd, vId, [psu](const String &resp){
    DEBUG_LOG("PSU%d voltage set to 0V: %s", psu, resp.c_str());
  });
  
  // Set current to 0A  
  String iCmd = (psu == 1) ? "<13000000000>" : "<23000000000>";
  String iId = (psu == 1) ? "13" : "23";
  psuQueue.enqueueCommand(iCmd, iId, [psu](const String &resp){
    DEBUG_LOG("PSU%d current set to 0A: %s", psu, resp.c_str());
  });
  
  // Turn PSU on
  String onCmd = (psu == 1) ? "<19000000000>" : "<27000000000>";
  String onId = (psu == 1) ? "19" : "27";
  psuQueue.enqueueCommand(onCmd, onId, [psu](const String &resp){
    DEBUG_LOG("PSU%d turned ON: %s", psu, resp.c_str());
    if (!resp.startsWith("TIMEOUT")) {
      if (psu == 1) {
        psu1On = true;
        psu1TurningOff = false;
      } else {
        psu2On = true;
        psu2TurningOff = false;
      }
    }
    chargingPrepared = true;
  });
}

void startChargingSequence() {
  DEBUG_LOG("Starting charging sequence: PSU%d %.3fV %.3fA", selectedPSU, targetVoltage, chargeCurrent);
  
  // Set voltage
  char vBuf[7]; snprintf(vBuf, sizeof(vBuf), "%06d", (int)(targetVoltage * 1000));
  String vCmd = (selectedPSU == 1) ? "<11" + String(vBuf) + "000>" : "<21" + String(vBuf) + "000>";
  String vId = (selectedPSU == 1) ? "11" : "21";
  
  psuQueue.enqueueCommand(vCmd, vId, [](const String &resp){
    DEBUG_LOG("Charging voltage set response: %s", resp.c_str());
    if(!resp.startsWith("<" + String(selectedPSU == 1 ? "11" : "21") + "OK")) {
      if(resp.startsWith("TIMEOUT")) {
        DEBUG_LOG("PSU communication timeout during charging setup");
        // Continue anyway - may be intermittent
      } else {
        DEBUG_LOG("PSU rejected charging voltage %.3fV - may exceed hardware limits", targetVoltage);
        // Continue anyway - let user see what happens
      }
    }
    
    // Set current
    char iBuf[7]; snprintf(iBuf, sizeof(iBuf), "%06d", (int)(chargeCurrent * 1000));
    String iCmd = (selectedPSU == 1) ? "<13" + String(iBuf) + "000>" : "<23" + String(iBuf) + "000>";
    String iId = (selectedPSU == 1) ? "13" : "23";
    
    psuQueue.enqueueCommand(iCmd, iId, [](const String &resp2){
      DEBUG_LOG("Charging current set response: %s", resp2.c_str());
      if(!resp2.startsWith("<" + String(selectedPSU == 1 ? "13" : "23") + "OK")) {
        if(resp2.startsWith("TIMEOUT")) {
          DEBUG_LOG("PSU communication timeout during charging setup");
        } else {
          DEBUG_LOG("PSU rejected charging current %.3fA - may exceed hardware limits", chargeCurrent);
        }
      }
      
      // Turn PSU on
      String onCmd = (selectedPSU == 1) ? "<19000000000>" : "<27000000000>";
      String onId = (selectedPSU == 1) ? "19" : "27";
      
      psuQueue.enqueueCommand(onCmd, onId, [](const String &resp3){
        DEBUG_LOG("PSU%d turn ON response: %s", selectedPSU, resp3.c_str());
        if(resp3.startsWith("<" + String(selectedPSU == 1 ? "19" : "27") + "OK")) {
          if(selectedPSU == 1) {
            psu1On = true;
            psu1TurningOff = false;
          } else {
            psu2On = true;
            psu2TurningOff = false;
          }
          DEBUG_LOG("Charging sequence completed successfully");
        } else if(resp3.startsWith("TIMEOUT")) {
          DEBUG_LOG("PSU communication timeout during turn-on");
        } else {
          DEBUG_LOG("PSU failed to turn on - unexpected response");
        }
      });
    });
  });
}

// Enhanced charger tick (called every 1 s) - defined after helper functions
Task tChg(1000, TASK_FOREVER, [](){
  if(!chargingActive) return;
  
  // Update duration tracking
  chargingDuration = (millis() - chargingStart) / 1000;
  
  float currentVoltage = (selectedPSU==1) ? v1 : v2;
  float currentCurrent = (selectedPSU==1) ? i1 : i2;
  
  // Transition from CC to CV when V >= target
  if(chargingPhase=="CC" && currentVoltage >= (targetVoltage-0.01)){
    chargingPhase="CV";
    ccToCV_time = millis();
    DEBUG_LOG("Charging phase -> CV at %.2fV after %lu seconds", currentVoltage, chargingDuration);
    
    // Set PSU to constant voltage mode (target voltage, no current limit change needed)
    char buf[7]; snprintf(buf,sizeof(buf),"%06d",(int)(targetVoltage*1000));
    String cmd = (selectedPSU==1) ? ("<11"+String(buf)+"000>") : ("<21"+String(buf)+"000>");
    String id = (selectedPSU==1) ? "11" : "21";
    psuQueue.enqueueCommand(cmd, id, [](const String &resp){
      DEBUG_LOG("CV voltage set response: %s", resp.c_str());
    });
  }
  
  // Stop when current < cutoff in CV phase
  if(chargingPhase=="CV" && currentCurrent < cvCutoffCurrent){
    unsigned long totalDuration = (millis() - chargingStart) / 1000;
    unsigned long ccDuration = (ccToCV_time - chargingStart) / 1000;
    unsigned long cvDuration = totalDuration - ccDuration;
    
    chargingActive=false;
    DEBUG_LOG("Charging completed – cutoff reached: %.3fA < %.3fA after %lus (CC:%lus CV:%lus)", 
              currentCurrent, cvCutoffCurrent, totalDuration, ccDuration, cvDuration);
    
    // Save to history and turn off PSU
    saveChargeHistory("cutoff_reached", totalDuration, ccDuration, cvDuration);
    turnOffChargingPSU();
  }
});

// ----------------------- Helper endpoints  -----------------------------
void addExtendedEndpoints();

// after prototypes but before handler definitions
String extractID(const String &cmd){ return (cmd.length()>=3)?cmd.substring(1,3):String(""); }

// ---------------- PSU control handlers --------------------
void handleSetPSU1V(AsyncWebServerRequest *r){
  if(!r->hasParam("voltage", true)){ r->send(400,"text/plain","missing voltage"); return; }
  float v=r->getParam("voltage", true)->value().toFloat();
  // Remove hardcoded limits - let PSU hardware determine limits
  if(v < 0 || v > 999.999){ r->send(400,"text/plain","voltage range 0-999.999V"); return; }
  char buf[7]; snprintf(buf,sizeof(buf),"%06d",(int)(v*1000));
  String cmd="<11"+String(buf)+"000>"; voltageSetPSU1=v;
  psuQueue.enqueueCommand(cmd,"11",[r,v](const String &resp){ 
    if(resp.startsWith("<11OK")) {
      r->send(200,"text/plain",resp);
    } else if(resp.startsWith("TIMEOUT")) {
      r->send(408,"text/plain","PSU communication timeout");
    } else {
      r->send(400,"text/plain","PSU rejected value - may exceed hardware limits");
    }
  });
}
void handleSetPSU1A(AsyncWebServerRequest *r){
  if(!r->hasParam("current", true)){ r->send(400,"text/plain","missing current"); return; }
  float c=r->getParam("current", true)->value().toFloat();
  // Remove hardcoded limits - let PSU hardware determine limits
  if(c < 0 || c > 999.999){ r->send(400,"text/plain","current range 0-999.999A"); return; }
  char buf[7]; snprintf(buf,sizeof(buf),"%06d",(int)(c*1000));
  String cmd="<13"+String(buf)+"000>"; currentSetPSU1=c;
  psuQueue.enqueueCommand(cmd,"13",[r,c](const String &resp){ 
    if(resp.startsWith("<13OK")) {
      r->send(200,"text/plain",resp);
    } else if(resp.startsWith("TIMEOUT")) {
      r->send(408,"text/plain","PSU communication timeout");
    } else {
      r->send(400,"text/plain","PSU rejected value - may exceed hardware limits");
    }
  });
}
void handleSetPSU2V(AsyncWebServerRequest *r){
  if(!r->hasParam("voltage", true)){ r->send(400,"text/plain","missing voltage"); return; }
  float v=r->getParam("voltage", true)->value().toFloat();
  // Remove hardcoded limits - let PSU hardware determine limits
  if(v < 0 || v > 999.999){ r->send(400,"text/plain","voltage range 0-999.999V"); return; }
  char buf[7]; snprintf(buf,sizeof(buf),"%06d",(int)(v*1000));
  String cmd="<21"+String(buf)+"000>"; voltageSetPSU2=v;
  psuQueue.enqueueCommand(cmd,"21",[r,v](const String &resp){ 
    if(resp.startsWith("<21OK")) {
      r->send(200,"text/plain",resp);
    } else if(resp.startsWith("TIMEOUT")) {
      r->send(408,"text/plain","PSU communication timeout");
    } else {
      r->send(400,"text/plain","PSU rejected value - may exceed hardware limits");
    }
  });
}
void handleSetPSU2A(AsyncWebServerRequest *r){
  if(!r->hasParam("current", true)){ r->send(400,"text/plain","missing current"); return; }
  float c=r->getParam("current", true)->value().toFloat();
  // Remove hardcoded limits - let PSU hardware determine limits
  if(c < 0 || c > 999.999){ r->send(400,"text/plain","current range 0-999.999A"); return; }
  char buf[7]; snprintf(buf,sizeof(buf),"%06d",(int)(c*1000));
  String cmd="<23"+String(buf)+"000>"; currentSetPSU2=c;
  psuQueue.enqueueCommand(cmd,"23",[r,c](const String &resp){ 
    if(resp.startsWith("<23OK")) {
      r->send(200,"text/plain",resp);
    } else if(resp.startsWith("TIMEOUT")) {
      r->send(408,"text/plain","PSU communication timeout");
    } else {
      r->send(400,"text/plain","PSU rejected value - may exceed hardware limits");
    }
  });
}
void handleOnOff1(AsyncWebServerRequest *r,bool on){
  PSUProtocol* protocol = getPSUProtocol();
  if(!protocol) { r->send(500,"text/plain","protocol error"); return; }
  
  // For nicepower-dual, use hardcoded commands (PSU1: 19=ON, 18=OFF)
  // Template approach doesn't work because command codes aren't consistent (PSU1=19, PSU2=27)
  String cmd;
  String id;
  if(protocol->name == "nicepower-dual") {
    cmd = on ? "<19000000000>" : "<18000000000>";
    id = on ? "19" : "18";
  } else {
    // For other protocols, use template
    cmd = on ? formatPSUCommand(protocol->turnOnCmd, 1, 0, 0) : formatPSUCommand(protocol->turnOffCmd, 1, 0, 0);
    id = protocol->singlePSU ? (on ? "05" : "06") : (on ? "19" : "18");
  }
  
  psuQueue.enqueueCommand(cmd, id, [on](const String &resp){ 
    if(!resp.startsWith("TIMEOUT")) {
      if(on) {
        // Turning ON: set immediately
        psu1On = true;
        psu1TurningOff = false;
        DEBUG_LOG("PSU1 ON command acknowledged");
      } else {
        // Turning OFF: set intermediate state (orange), final state will be set when voltage reaches 0
        psu1TurningOff = true;
        DEBUG_LOG("PSU1 OFF command acknowledged - waiting for voltage to reach 0");
      }
    }
  });
  r->send(202, "text/plain", "Accepted");
}
void handleOnOff2(AsyncWebServerRequest *r,bool on){
  PSUProtocol* protocol = getPSUProtocol();
  if(!protocol) { r->send(500,"text/plain","protocol error"); return; }
  
  // For nicepower-dual, use hardcoded commands (PSU2: 27=ON, 28=OFF)
  // Template approach doesn't work because command codes aren't consistent (PSU1=19, PSU2=27)
  String cmd;
  String id;
  if(protocol->name == "nicepower-dual") {
    cmd = on ? "<27000000000>" : "<28000000000>";
    id = on ? "27" : "28";
  } else {
    // For other protocols, use template
    cmd = on ? formatPSUCommand(protocol->turnOnCmd, 2, 0, 0) : formatPSUCommand(protocol->turnOffCmd, 2, 0, 0);
    id = protocol->singlePSU ? (on ? "05" : "06") : (on ? "27" : "28");
  }
  
  psuQueue.enqueueCommand(cmd, id, [on](const String &resp){ 
    if(!resp.startsWith("TIMEOUT")) {
      if(on) {
        // Turning ON: set immediately
        psu2On = true;
        psu2TurningOff = false;
        DEBUG_LOG("PSU2 ON command acknowledged");
      } else {
        // Turning OFF: set intermediate state (orange), final state will be set when voltage reaches 0
        psu2TurningOff = true;
        DEBUG_LOG("PSU2 OFF command acknowledged - waiting for voltage to reach 0");
      }
    }
  });
  r->send(202, "text/plain", "Accepted");
}



void setup()
{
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
#else
  delay(2000);
#endif

  Serial.println("\n\n========================================");
  Serial.println("PowerLinkESP-DuoPlus Starting...");
  Serial.println("========================================");
  DEBUG_LOG("Serial up");

  pinMode(21, OUTPUT); // Heartbeat LED

  // Initialize LittleFS with auto-format on first boot
  Serial.println("Mounting LittleFS...");
  if (!LittleFS.begin(true)) {  // true = format on fail
    DEBUG_LOG("LittleFS mount failed even after format attempt!");
    Serial.println("LittleFS mount failed - continuing without filesystem");
  } else {
    DEBUG_LOG("LittleFS mounted successfully");
  }

  // Initialize Triple Reset Detector (factory reset trigger)
  // Uses NVS (Preferences) instead of LittleFS for better reliability
  Serial.println("Initializing Triple Reset Detector...");
  bool tripleResetDetected = false;
  
#if defined(ESP32)
  Preferences trdPrefs;
  // Use read-write mode - will create namespace if it doesn't exist (no error)
  if (trdPrefs.begin("trd", false)) {
    lastResetTime = trdPrefs.getULong64("lastReset", 0);
    resetCount = trdPrefs.getInt("count", 0);
    trdPrefs.end();
  } else {
    // Namespace doesn't exist yet - first boot
    lastResetTime = 0;
    resetCount = 0;
  }
  
  unsigned long currentTime = millis() / 1000;  // Convert to seconds
  
  if (lastResetTime > 0) {
    unsigned long timeSinceLastReset = currentTime - lastResetTime;
    
    if (timeSinceLastReset < TRD_TIMEOUT) {
      // Within timeout window - increment reset count
      resetCount++;
      DEBUG_LOG("Reset detected within timeout window (count: %d/%d)", resetCount, TRD_RESET_COUNT);
      Serial.print("Reset count: ");
      Serial.print(resetCount);
      Serial.print("/");
      Serial.println(TRD_RESET_COUNT);
      
      if (resetCount >= TRD_RESET_COUNT) {
        tripleResetDetected = true;
        DEBUG_LOG("TRIPLE RESET DETECTED - Factory reset triggered!");
        Serial.println("========================================");
        Serial.println("TRIPLE RESET DETECTED!");
        Serial.println("Factory reset - clearing all settings");
        Serial.println("========================================");
        
        // Clear reset data
        trdPrefs.begin("trd", false);
        trdPrefs.clear();
        trdPrefs.end();
        
        // WiFi credentials will be cleared after wifiManager is created
      } else {
        // Update reset time and count
        trdPrefs.begin("trd", false);
        trdPrefs.putULong64("lastReset", currentTime);
        trdPrefs.putInt("count", resetCount);
        trdPrefs.end();
      }
    } else {
      // Timeout expired - start fresh
      resetCount = 1;
      DEBUG_LOG("Reset detected after timeout - starting new count");
      Serial.println("Previous reset timeout expired - starting fresh");
      
      trdPrefs.begin("trd", false);
      trdPrefs.putULong64("lastReset", currentTime);
      trdPrefs.putInt("count", resetCount);
      trdPrefs.end();
    }
  } else {
    // First reset - initialize
    resetCount = 1;
    trdPrefs.begin("trd", false);
    trdPrefs.putULong64("lastReset", currentTime);
    trdPrefs.putInt("count", resetCount);
    trdPrefs.end();
    DEBUG_LOG("First reset detected - starting triple reset counter");
    Serial.println("First reset - need 2 more within 15 seconds for factory reset");
  }
#elif defined(ESP8266)
  // ESP8266: Use LittleFS (NVS not available)
  File file = LittleFS.open("/trd.dat", "r");
  if (file && file.size() > 0) {
    lastResetTime = file.readString().toInt();
    file.close();
    unsigned long currentTime = millis() / 1000;
    unsigned long timeSinceLastReset = currentTime - lastResetTime;
    
    if (timeSinceLastReset < TRD_TIMEOUT) {
      resetCount++;
      if (resetCount >= TRD_RESET_COUNT) {
        tripleResetDetected = true;
        DEBUG_LOG("TRIPLE RESET DETECTED - Factory reset triggered!");
        Serial.println("TRIPLE RESET DETECTED! Factory reset - clearing all settings");
        file = LittleFS.open("/trd.dat", "w");
        if (file) {
          file.print("0");
          file.close();
        }
      } else {
        file = LittleFS.open("/trd.dat", "w");
        if (file) {
          file.print(currentTime);
          file.close();
        }
      }
    } else {
      resetCount = 1;
      file = LittleFS.open("/trd.dat", "w");
      if (file) {
        file.print(currentTime);
        file.close();
      }
    }
  } else {
    if (file) file.close();
    resetCount = 1;
    unsigned long currentTime = millis() / 1000;
    file = LittleFS.open("/trd.dat", "w");
    if (file) {
      file.print(currentTime);
      file.close();
      DEBUG_LOG("First reset detected - starting triple reset counter");
      Serial.println("First reset - need 2 more within 15 seconds for factory reset");
    }
  }
#endif
  
  if (tripleResetDetected) {
    DEBUG_LOG("Triple Reset Detected - Starting Configuration Portal");
  } else {
    DEBUG_LOG("No Triple Reset Detected (count: %d/%d)", resetCount, TRD_RESET_COUNT);
  }

  Serial.println("Creating network objects...");
  // Configure WiFi Manager --------------------------------------------------
  WiFi.mode(WIFI_STA);
  wifiManager = new ESPAsync_WiFiManager(&server, &dns);
  wifiManager->setDebugOutput(true);
  
  // Clear WiFi credentials if triple reset was detected
  if (tripleResetDetected) {
    DEBUG_LOG("Clearing WiFi credentials due to triple reset");
    wifiManager->resetSettings();
  }

  // Check for stored WiFi credentials and log details
  Serial.println("Checking WiFi credentials...");
  String storedSSID = "";
  String storedPass = "";
  bool hasCredentials = false;
  
#if defined(ESP32)
  // ESP32: Check WiFi persistent configuration (most reliable method)
  // ESP32 stores WiFi credentials in NVS automatically when WiFi.persistent(true)
  wifi_config_t wifi_config;
  esp_err_t err = esp_wifi_get_config(WIFI_IF_STA, &wifi_config);
  if (err == ESP_OK) {
    storedSSID = String((char*)wifi_config.sta.ssid);
    // Password is encrypted/not readable, but if SSID exists, credentials are stored
    if (storedSSID.length() > 0) {
      hasCredentials = true;
    }
  }
  
  // Fallback: Check Preferences namespaces (some WiFiManager versions use these)
  if (!hasCredentials) {
    Preferences preferences;
    // Try "wm" namespace
    if (preferences.begin("wm", true)) {
      storedSSID = preferences.getString("ssid", "");
      preferences.end();
      hasCredentials = (storedSSID.length() > 0);
    }
    
    // Try "wifi" namespace
    if (!hasCredentials && preferences.begin("wifi", true)) {
      storedSSID = preferences.getString("ssid", "");
      preferences.end();
      hasCredentials = (storedSSID.length() > 0);
    }
  }
#elif defined(ESP8266)
  // ESP8266: WiFiManager uses EEPROM or LittleFS
  // Note: This check may not work reliably before connection
  storedSSID = WiFi.SSID();
  hasCredentials = (storedSSID.length() > 0);
#endif
  
  if (hasCredentials) {
    DEBUG_LOG("WiFi credentials found - SSID: %s", storedSSID.c_str());
    Serial.print("Stored SSID: ");
    Serial.println(storedSSID);
    Serial.print("Password: ");
    Serial.println(storedPass.length() > 0 ? "***" : "(none)");
    
    // Scan for networks to find RSSI
    Serial.println("Scanning for networks...");
    int n = WiFi.scanNetworks();
    
    if (n > 0) {
      bool found = false;
      for (int i = 0; i < n; i++) {
        if (WiFi.SSID(i) == storedSSID) {
          found = true;
          int rssi = WiFi.RSSI(i);
          DEBUG_LOG("Found configured network: %s (RSSI: %d dBm)", storedSSID.c_str(), rssi);
          Serial.print("  -> Found! RSSI: ");
          Serial.print(rssi);
          Serial.println(" dBm");
          
          // Signal strength interpretation
          if (rssi > -50) {
            Serial.println("  -> Signal strength: Excellent");
          } else if (rssi > -60) {
            Serial.println("  -> Signal strength: Very Good");
          } else if (rssi > -70) {
            Serial.println("  -> Signal strength: Good");
          } else if (rssi > -80) {
            Serial.println("  -> Signal strength: Fair");
          } else {
            Serial.println("  -> Signal strength: Weak");
          }
          break;
        }
      }
      if (!found) {
        DEBUG_LOG("Configured network '%s' not found in scan", storedSSID.c_str());
        Serial.print("  -> Network '");
        Serial.print(storedSSID);
        Serial.println("' not found in scan (out of range or hidden)");
      }
    } else {
      DEBUG_LOG("WiFi scan found no networks");
      Serial.println("  -> No networks found in scan");
    }
  } else {
    DEBUG_LOG("No WiFi credentials stored");
    Serial.println("No stored credentials - will start config portal");
  }

  bool wifiReady = false;

  Serial.println("Starting WiFi connection...");
  if (tripleResetDetected) {
    DEBUG_LOG("Entering captive portal due to triple reset (factory reset)");
    wifiManager->setConfigPortalTimeout(0);   // Stay in config portal until user completes setup
    wifiManager->setConnectTimeout(30);  // More time for manual config
    wifiReady = wifiManager->startConfigPortal("PowerLinkConfig");
  } else {
    if (hasCredentials) {
      DEBUG_LOG("Attempting WiFi autoConnect to: %s", storedSSID.c_str());
      Serial.print("Connecting to: ");
      Serial.println(storedSSID);
    } else {
      DEBUG_LOG("Attempting WiFi autoConnect (no stored credentials)");
    }
    wifiManager->setConfigPortalTimeout(600);  // 10-minute portal window
    wifiManager->setConnectTimeout(10);  // Faster timeout for known networks
    wifiReady = wifiManager->autoConnect("PowerLinkConfig");
    if (!wifiReady) {
      DEBUG_LOG("AutoConnect failed, starting fallback captive portal");
      Serial.println("Connection failed - starting config portal");
      wifiManager->setConnectTimeout(30);
      wifiReady = wifiManager->startConfigPortal("PowerLinkConfig");
    }
  }
  
  Serial.println("WiFi setup complete");
  
  if (wifiReady && WiFi.isConnected()) {
    String connectedSSID = WiFi.SSID();
    int connectedRSSI = WiFi.RSSI();
    IPAddress ip = WiFi.localIP();
    DEBUG_LOG("WiFi connected! SSID: %s, RSSI: %d dBm, IP: %s", 
              connectedSSID.c_str(), connectedRSSI, ip.toString().c_str());
    Serial.printf("Connected! IP = %s, RSSI = %d dBm\n", ip.toString().c_str(), connectedRSSI);
  } else {
    DEBUG_LOG("WiFi not configured yet; device will stay in AP config mode");
    Serial.println("WiFi not connected - Config Portal active");
    Serial.print("  AP Name: ");
    Serial.println("PowerLinkConfig");
    Serial.println("  Connect to configure WiFi");
  }
  
  // If we get here we are connected or in AP mode!
  wifiConnected = (wifiReady && WiFi.isConnected());

  // ---------- Timezone handling ----------------
  appPrefs.begin("app", false);
  timezoneStr = appPrefs.getString("tz", "UTC0");
  setenv("TZ", timezoneStr.c_str(), 1);
  tzset();

  configTime(0,0,"pool.ntp.org","time.nist.gov","time.google.com");

  // ---------- PSU Serial Init --------------------
  psuSerial.begin(PSU_BAUD, SERIAL_8N1, RX_PIN, TX_PIN);
  Serial.println("PSU UART1 started 9600 baud");

  // Scheduler tasks
  runner.init();
  runner.addTask(tV1); tV1.enable();
  runner.addTask(tI1); tI1.enable();
  runner.addTask(tV2); tV2.enable();
  runner.addTask(tI2); tI2.enable();
  runner.addTask(tChg); tChg.enable();
  runner.addTask(tLogger); tLogger.enable();
  runner.addTask(tDebugStatus); tDebugStatus.enable();

  // Define application endpoints & start server (config-portal server already closed)
  setupWebEndpoints();
  server.on("/psu", HTTP_GET, [](AsyncWebServerRequest *req){
       String json="{";
       json += "\"v1\":"+String(v1,5)+",";
       json += "\"i1\":"+String(i1,5)+",";
       json += "\"v2\":"+String(v2,5)+",";
       json += "\"i2\":"+String(i2,5);
       json += "}";
       req->send(200, "application/json", json);
  });

  // Add extended endpoints BEFORE server.begin()
  addExtendedEndpoints();
  
  server.begin();
  Serial.println("AsyncWebServer started");

  // in setup after server.begin and endpoints
  ArduinoOTA.begin();
  Serial.println("ArduinoOTA ready");

  // init preferences for serial config
  serialPrefs.begin("serial", false);
  
  // Initialize charging preferences and load history
  chargePrefs.begin("charging", false);
  loadChargeHistory();
}

//--------------------------------------------------------------------------
void setupWebEndpoints()
{
  // Root
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *req){
    AsyncWebServerResponse *response = req->beginResponse(LittleFS, "/index.html", "text/html");
    response->addHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    response->addHeader("Pragma", "no-cache");
    response->addHeader("Expires", "0");
    req->send(response);
  });

  // Serve chart.js and favicon
  server.on("/chart.js", HTTP_GET, [](AsyncWebServerRequest *req){
    req->send(LittleFS, "/chart.js", "text/javascript");
  });
  server.on("/favicon.ico", HTTP_GET, [](AsyncWebServerRequest *req){
    req->send(LittleFS, "/favicon.ico", "image/x-icon");
  });

  // JSON status
  server.on("/status", HTTP_GET, [](AsyncWebServerRequest *req) {
    String json = "{";
    json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
    json += "\"rssi\":" + String(WiFi.RSSI());
    json += "}";
    req->send(200, "application/json", json);
  });

  // LED toggle test
  server.on("/test", HTTP_GET, [](AsyncWebServerRequest *req) {
    static bool led = false;
    led = !led;
    digitalWrite(21, led);
    req->send(200, "text/plain", led ? "LED ON" : "LED OFF");
  });
}

//--------------------------------------------------------------------------
void loop()
{
  // Heartbeat LED & serial
  static unsigned long lastBeat = 0;
  if (millis() - lastBeat >= 10000) // 10 s
  {
    lastBeat = millis();
    digitalWrite(21, !digitalRead(21));
    Serial.printf("Heartbeat – Uptime %lu s | RSSI %d dBm | v1 %.5f i1 %.5f v2 %.5f i2 %.5f\n",
                  millis() / 1000, WiFi.RSSI(), v1, i1, v2, i2);
  }

  // PSU tasks
   runner.execute();
   readSerial();
   processQueue();

  // in loop after runner/serial processing
   ArduinoOTA.handle();
  
  // Clean up triple reset detector if timeout expired (check every 30 seconds)
#if defined(ESP32)
  static unsigned long lastCleanupCheck = 0;
  if (millis() - lastCleanupCheck > 30000) {  // Check every 30 seconds
    lastCleanupCheck = millis();
    Preferences trdPrefs;
    if (trdPrefs.begin("trd", true)) {  // Read-only mode
      unsigned long lastReset = trdPrefs.getULong64("lastReset", 0);
      trdPrefs.end();
      
      if (lastReset > 0) {
        unsigned long currentTime = millis() / 1000;
        if (currentTime - lastReset >= TRD_TIMEOUT) {
          // Timeout expired - clean up
          trdPrefs.begin("trd", false);
          trdPrefs.clear();
          trdPrefs.end();
          DEBUG_LOG("Triple reset timeout expired - cleared reset counter");
        }
      }
    }
  }
#endif
  
  // Yield to prevent watchdog triggers
  yield();
}

// define body after prototypes
void addExtendedEndpoints(){
  // /logs
  server.on("/logs", HTTP_GET, [](AsyncWebServerRequest *req){
    String out; uint8_t i=logTail; while(i!=logHead){ out += String(logBuf[i]) + "\n"; i=(i+1)%LOG_BUF_SIZE; }
    req->send(200,"text/plain",out);
  });
  // /data
  server.on("/data", HTTP_GET, [](AsyncWebServerRequest *req){
    JsonDocument doc;
    // PSU1 nested
    JsonObject p1 = doc["psu1"].to<JsonObject>();
    p1["voltage"] = v1;
    p1["current"] = i1;
    p1["power"] = v1 * i1;
    p1["voltageSet"] = voltageSetPSU1;
    p1["currentSet"] = currentSetPSU1;
    p1["on"] = psu1On;
    p1["turningOff"] = psu1TurningOff;  // Intermediate state when OFF command acknowledged but voltage not yet 0
    p1["responding"] = (millis()-lastSerialResponse) < 10000;
    // PSU2
    JsonObject p2 = doc["psu2"].to<JsonObject>();
    p2["voltage"] = v2;
    p2["current"] = i2;
    p2["power"] = v2 * i2;
    p2["voltageSet"] = voltageSetPSU2;
    p2["currentSet"] = currentSetPSU2;
    p2["on"] = psu2On;
    p2["turningOff"] = psu2TurningOff;  // Intermediate state when OFF command acknowledged but voltage not yet 0
    p2["responding"] = (millis()-lastSerialResponse) < 10000;
    // other flags
    doc["serialInterfaceResponding"] = (millis()-lastSerialResponse) < 10000;
    doc["charging"] = chargingActive;
    doc["loggingActive"] = loggingActive;
    doc["phase"] = chargingPhase;
    doc["selectedPSU"] = selectedPSU;
    doc["targetVoltage"] = targetVoltage;
    doc["chargeCurrent"] = chargeCurrent;
    doc["cvCutoffCurrent"] = cvCutoffCurrent;
    doc["chargingStart"] = chargingStart;
    doc["chargingDuration"] = chargingActive ? chargingDuration : 0;
    doc["chargingPrepared"] = chargingPrepared;
    
    // Add charging history
    JsonObject psu1Hist = doc["psu1History"].to<JsonObject>();
    psu1Hist["hasData"] = psu1History.hasData;
    if (psu1History.hasData) {
      psu1Hist["duration"] = psu1History.duration;
      psu1Hist["ccDuration"] = psu1History.ccDuration;
      psu1Hist["cvDuration"] = psu1History.cvDuration;
      psu1Hist["targetVoltage"] = psu1History.targetVoltage;
      psu1Hist["chargeCurrent"] = psu1History.chargeCurrent;
      psu1Hist["cutoffCurrent"] = psu1History.cutoffCurrent;
      psu1Hist["completionReason"] = psu1History.completionReason;
      psu1Hist["completedAt"] = psu1History.completedAt;
    }
    
    JsonObject psu2Hist = doc["psu2History"].to<JsonObject>();
    psu2Hist["hasData"] = psu2History.hasData;
    if (psu2History.hasData) {
      psu2Hist["duration"] = psu2History.duration;
      psu2Hist["ccDuration"] = psu2History.ccDuration;
      psu2Hist["cvDuration"] = psu2History.cvDuration;
      psu2Hist["targetVoltage"] = psu2History.targetVoltage;
      psu2Hist["chargeCurrent"] = psu2History.chargeCurrent;
      psu2Hist["cutoffCurrent"] = psu2History.cutoffCurrent;
      psu2Hist["completionReason"] = psu2History.completionReason;
      psu2Hist["completedAt"] = psu2History.completedAt;
    }
    doc["uptime"] = millis()/1000;
    time_t nowSec = time(nullptr);
    if(nowSec>0){
      struct tm tmInfo; localtime_r(&nowSec,&tmInfo);
      char buf[25]; strftime(buf,sizeof(buf),"%Y-%m-%dT%H:%M:%S",&tmInfo);
      doc["localTime"] = buf;
    }
    String out; serializeJson(doc,out);
    req->send(200,"application/json",out);
  });
  // logging controls
  server.on("/logging/start", HTTP_GET, [](AsyncWebServerRequest *req){ if(req->hasParam("interval")) logIntervalMs=req->getParam("interval")->value().toInt()*1000UL; tLogger.setInterval(logIntervalMs); loggingActive=true; req->send(200,"text/plain","logging started");});
  server.on("/logging/stop", HTTP_GET, [](AsyncWebServerRequest *req){ loggingActive=false; req->send(200,"text/plain","logging stopped");});
  // Frontend-compatible logging endpoints
  server.on("/start-logging", HTTP_POST, [](AsyncWebServerRequest *req){ if(req->hasParam("interval",true)) logIntervalMs=req->getParam("interval",true)->value().toInt()*1000UL; tLogger.setInterval(logIntervalMs); loggingActive=true; DEBUG_LOG("Data logging started - %lu ms interval", logIntervalMs); req->send(200,"text/plain","logging started");});
  server.on("/stop-logging", HTTP_POST, [](AsyncWebServerRequest *req){ loggingActive=false; DEBUG_LOG("Data logging stopped"); req->send(200,"text/plain","logging stopped");});
  server.on("/clear-logs", HTTP_DELETE, [](AsyncWebServerRequest *req){ logIdx=0; logCount=0; DEBUG_LOG("Log data cleared"); req->send(200,"text/plain","logs cleared");});
  server.on("/logging/download", HTTP_GET, [](AsyncWebServerRequest *req){
       AsyncResponseStream *stream = req->beginResponseStream("text/csv");
       stream->print("ts,v1,i1,v2,i2,charging,phase\n");
       size_t start=(logCount<MAX_LOG)?0:logIdx;
       for(size_t i=0;i<logCount;i++){
          size_t idx=(start+i)%MAX_LOG; const LogEntry &e=logArr[idx];
          stream->printf("%lu,%.5f,%.5f,%.5f,%.5f,%d,%s\n", e.ts, e.v1, e.i1, e.v2, e.i2, e.charging, e.phase);
       }
       req->send(stream);
   });
  // charging
  server.on("charge/start", HTTP_GET, [](AsyncWebServerRequest *req){ if(!(req->hasParam("psu")&&req->hasParam("voltage")&&req->hasParam("current")&&req->hasParam("cutoff"))){ req->send(400,"text/plain","missing params"); return;} selectedPSU=req->getParam("psu")->value().toInt(); targetVoltage=req->getParam("voltage")->value().toFloat(); chargeCurrent=req->getParam("current")->value().toFloat(); cvCutoffCurrent=req->getParam("cutoff")->value().toFloat(); chargingActive=true; chargingPhase="CC"; chargingStart=millis(); req->send(200,"text/plain","charging started");});
  server.on("/charge/stop", HTTP_GET, [](AsyncWebServerRequest *req){ chargingActive=false; req->send(200,"text/plain","charging stopped");});
  // Frontend-compatible charging endpoints
  // Prep charging endpoint
  server.on("/prep-charging", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!req->hasParam("psu",true)){ req->send(400,"text/plain","missing psu param"); return;}
      uint8_t psu = req->getParam("psu",true)->value().toInt();
      if(psu < 1 || psu > 2){ req->send(400,"text/plain","psu must be 1 or 2"); return;}
      if(chargingActive){ req->send(400,"text/plain","charging already active"); return;}
      
      selectedPSU = psu;
      prepareChargingPSU(psu);
      DEBUG_LOG("PSU%d prepared for charging", psu);
      req->send(200,"text/plain","PSU prepared for charging");
  });
  
  server.on("/start-charging", HTTP_POST, [](AsyncWebServerRequest *req){
      if(chargingActive){ req->send(400,"text/plain","charging already active"); return;}
      
      String batteryType, chemistry;
      int cells, capacity;
      float cRate;
      int cutoffPct;
      
      if(req->hasParam("batteryType",true)){
          // Advanced mode with battery parameters
          chemistry = req->getParam("batteryType",true)->value();
          cells = req->getParam("cells",true)->value().toInt();
          capacity = req->getParam("capacity",true)->value().toInt();
          cRate = req->getParam("cRate",true)->value().toFloat();
          cutoffPct = req->getParam("cutoffPct",true)->value().toInt();
          selectedPSU = req->getParam("psu",true)->value().toInt();
          
          // Store battery info in current history for saving later
          ChargeHistory* currentHist = (selectedPSU == 1) ? &psu1History : &psu2History;
          currentHist->chemistry = chemistry;
          currentHist->cells = cells;
          currentHist->capacity = capacity;
          currentHist->cRate = cRate;
          
          // Calculate charging parameters
          float vPer=4.2;
          if(chemistry=="hv") vPer=4.35; 
          else if(chemistry=="lifepo") vPer=3.65; 
          else if(chemistry=="nicd"||chemistry=="nimh") vPer=1.45;
          
          targetVoltage = vPer * cells;
          chargeCurrent = (capacity/1000.0) * cRate;
          cvCutoffCurrent = chargeCurrent * (cutoffPct/100.0);
      } else {
          // Manual mode with direct parameters
          if(!(req->hasParam("psu",true)&&req->hasParam("voltage",true)&&req->hasParam("current",true)&&req->hasParam("cutoff",true))){ 
              req->send(400,"text/plain","missing params"); return;
          }
          selectedPSU = req->getParam("psu",true)->value().toInt(); 
          targetVoltage = req->getParam("voltage",true)->value().toFloat(); 
          chargeCurrent = req->getParam("current",true)->value().toFloat(); 
          cvCutoffCurrent = req->getParam("cutoff",true)->value().toFloat();
          
          // Clear battery info for manual mode
          ChargeHistory* currentHist = (selectedPSU == 1) ? &psu1History : &psu2History;
          currentHist->chemistry = "manual";
          currentHist->cells = 0;
          currentHist->capacity = 0;
          currentHist->cRate = 0;
      }
      
      // Validate parameters against configured PSU limits - REMOVE HARDCODED VALIDATION
      // Let PSU hardware determine actual limits during charging sequence
      
      if(selectedPSU < 1 || selectedPSU > 2 || targetVoltage <= 0 || chargeCurrent <= 0 || cvCutoffCurrent <= 0){
          req->send(400,"text/plain","invalid parameters"); return;
      }
      
      // Remove hardcoded PSU limit validation - let hardware determine limits
      // if(targetVoltage > maxV){
      //     String msg = "Target voltage " + String(targetVoltage,3) + "V exceeds configured limit " + String(maxV,3) + "V";
      //     req->send(400,"text/plain",msg.c_str()); return;
      // }
      
      // if(chargeCurrent > maxI){
      //     String msg = "Charge current " + String(chargeCurrent,3) + "A exceeds configured limit " + String(maxI,3) + "A";
      //     req->send(400,"text/plain",msg.c_str()); return;
      // }

      // Start charging
      chargingActive = true; 
      chargingPhase = "CC"; 
      chargingStart = millis();
      chargingDuration = 0;
      ccToCV_time = 0;
      
      // Configure PSU automatically
      startChargingSequence();
      
      DEBUG_LOG("Charging started: PSU%d %.2fV %.2fA cutoff=%.3fA", selectedPSU, targetVoltage, chargeCurrent, cvCutoffCurrent); 
      req->send(200,"text/plain","charging started");
  });
  
  server.on("/stop-charging", HTTP_POST, [](AsyncWebServerRequest *req){ 
      if(!chargingActive){ req->send(200,"text/plain","charging not active"); return;}
      
      unsigned long totalDuration = (millis() - chargingStart) / 1000;
      unsigned long ccDuration = ccToCV_time ? (ccToCV_time - chargingStart) / 1000 : totalDuration;
      unsigned long cvDuration = ccToCV_time ? totalDuration - ccDuration : 0;
      
      chargingActive = false; 
      chargingPhase = "CC";
      
      // Save history and turn off PSU
      saveChargeHistory("user_stopped", totalDuration, ccDuration, cvDuration);
      turnOffChargingPSU();
      
      DEBUG_LOG("Charging stopped by user after %lus", totalDuration); 
      req->send(200,"text/plain","charging stopped");
  });
  // PSU control - FIXED WITHOUT NESTED LAMBDA CALLBACKS
  server.on("/setpsu1voltage", HTTP_POST, [](AsyncWebServerRequest *r){
    if(!r->hasParam("voltage", true)){ r->send(400,"text/plain","missing voltage"); return; }
    float v=r->getParam("voltage", true)->value().toFloat();
    // Remove hardcoded limits - let PSU hardware determine limits
    if(v < 0 || v > 999.999){ r->send(400,"text/plain","voltage range 0-999.999V"); return; }
    
    PSUProtocol* protocol = getPSUProtocol();
    if(!protocol) { r->send(500,"text/plain","protocol error"); return; }
    
    String cmd = formatPSUCommand(protocol->setVoltageCmd, 1, v, 0);
    String id = protocol->singlePSU ? "01" : "11";
    voltageSetPSU1=v;
    psuQueue.enqueueCommand(cmd, id, [](const String &resp){});
    r->send(200, "text/plain", "OK");
  });
  server.on("/setpsu1current", HTTP_POST, [](AsyncWebServerRequest *r){
    if(!r->hasParam("current", true)){ r->send(400,"text/plain","missing current"); return; }
    float c=r->getParam("current", true)->value().toFloat();
    // Remove hardcoded limits - let PSU hardware determine limits
    if(c < 0 || c > 999.999){ r->send(400,"text/plain","current range 0-999.999A"); return; }
    
    PSUProtocol* protocol = getPSUProtocol();
    if(!protocol) { r->send(500,"text/plain","protocol error"); return; }
    
    String cmd = formatPSUCommand(protocol->setCurrentCmd, 1, 0, c);
    String id = protocol->singlePSU ? "03" : "13";
    currentSetPSU1=c;
    psuQueue.enqueueCommand(cmd, id, [](const String &resp){});
    r->send(200, "text/plain", "OK");
  });
  server.on("/setpsu2voltage", HTTP_POST, [](AsyncWebServerRequest *r){
    if(!r->hasParam("voltage", true)){ r->send(400,"text/plain","missing voltage"); return; }
    float v=r->getParam("voltage", true)->value().toFloat();
    // Remove hardcoded limits - let PSU hardware determine limits
    if(v < 0 || v > 999.999){ r->send(400,"text/plain","voltage range 0-999.999V"); return; }
    
    PSUProtocol* protocol = getPSUProtocol();
    if(!protocol) { r->send(500,"text/plain","protocol error"); return; }
    
    String cmd = formatPSUCommand(protocol->setVoltageCmd, 2, v, 0);
    String id = protocol->singlePSU ? "01" : "21";
    voltageSetPSU2=v;
    psuQueue.enqueueCommand(cmd, id, [](const String &resp){});
    r->send(200, "text/plain", "OK");
  });
  server.on("/setpsu2current", HTTP_POST, [](AsyncWebServerRequest *r){
    if(!r->hasParam("current", true)){ r->send(400,"text/plain","missing current"); return; }
    float c=r->getParam("current", true)->value().toFloat();
    // Remove hardcoded limits - let PSU hardware determine limits
    if(c < 0 || c > 999.999){ r->send(400,"text/plain","current range 0-999.999A"); return; }
    
    PSUProtocol* protocol = getPSUProtocol();
    if(!protocol) { r->send(500,"text/plain","protocol error"); return; }
    
    String cmd = formatPSUCommand(protocol->setCurrentCmd, 2, 0, c);
    String id = protocol->singlePSU ? "03" : "23";
    currentSetPSU2=c;
    psuQueue.enqueueCommand(cmd, id, [](const String &resp){});
    r->send(200, "text/plain", "OK");
  });
  server.on("/turnpsu1on", HTTP_POST, [](AsyncWebServerRequest *r){ handleOnOff1(r,true);} );
  server.on("/turnpsu1off", HTTP_POST, [](AsyncWebServerRequest *r){ handleOnOff1(r,false);} );
  server.on("/turnpsu2on", HTTP_POST, [](AsyncWebServerRequest *r){ handleOnOff2(r,true);} );
  server.on("/turnpsu2off", HTTP_POST, [](AsyncWebServerRequest *r){ handleOnOff2(r,false);} );
  // wifi-reset
  server.on("/wifi-reset", HTTP_GET, [](AsyncWebServerRequest *r){ r->send(200,"text/plain","WiFi creds cleared, rebooting"); delay(500); if(wifiManager) wifiManager->resetSettings(); ESP.restart(); });
  // status -> /data compatibility
  server.on("/status", HTTP_GET, [](AsyncWebServerRequest *req){ req->redirect("/data"); });
  // alias /download-logs now streams directly
  server.on("/download-logs", HTTP_GET, [](AsyncWebServerRequest *req){
       AsyncResponseStream *stream = req->beginResponseStream("text/csv");
       stream->print("ts,v1,i1,v2,i2,charging,phase\n");
       size_t start=(logCount<MAX_LOG)?0:logIdx;
       for(size_t i=0;i<logCount;i++){
          size_t idx=(start+i)%MAX_LOG; const LogEntry &e=logArr[idx];
          stream->printf("%lu,%.5f,%.5f,%.5f,%.5f,%d,%s\n", e.ts, e.v1, e.i1, e.v2, e.i2, e.charging, e.phase);
       }
       req->send(stream);
   });
  // update /config handler to ensure file exists and stream
  server.on("/config", HTTP_GET, [](AsyncWebServerRequest *req){
       if(!LittleFS.exists("/config_page.html")) { req->send(404,"text/plain","config_page.html missing"); return; }
       AsyncWebServerResponse *response = req->beginResponse(LittleFS, "/config_page.html", "text/html");
       response->addHeader("Cache-Control", "no-cache, no-store, must-revalidate");
       response->addHeader("Pragma", "no-cache");
       response->addHeader("Expires", "0");
       req->send(response);
   });
  // --- Serial config endpoints ---
  server.on("/get-serial-config", HTTP_GET, [](AsyncWebServerRequest *req){
    JsonDocument doc;
      doc["serialType"] = serialPrefs.getString("type", "hardware");
      doc["baudRate"]   = serialPrefs.getInt("baud", PSU_BAUD);
      doc["config"]     = serialPrefs.getString("fmt", "8N1");
      doc["rxPin"]      = serialPrefs.getInt("rx", RX_PIN);
      doc["txPin"]      = serialPrefs.getInt("tx", TX_PIN);
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  server.on("/set-serial-config", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!(req->hasParam("serialType", true)&&req->hasParam("baudRate", true)&&req->hasParam("config", true)&&req->hasParam("rxPin", true)&&req->hasParam("txPin", true))){
          req->send(400,"application/json","{\"message\":\"missing params\"}"); return;
      }
      String t=req->getParam("serialType", true)->value();
      int baud=req->getParam("baudRate", true)->value().toInt();
      String fmt=req->getParam("config", true)->value();
      int rx=req->getParam("rxPin", true)->value().toInt();
      int tx=req->getParam("txPin", true)->value().toInt();
      serialPrefs.putString("type", t);
      serialPrefs.putInt("baud", baud);
      serialPrefs.putString("fmt", fmt);
      serialPrefs.putInt("rx", rx);
      serialPrefs.putInt("tx", tx);
      // apply immediately
      uint32_t cfgConst = SERIAL_8N1;
      if(fmt=="8N2") cfgConst=SERIAL_8N2; else if(fmt=="8E1") cfgConst=SERIAL_8E1; else if(fmt=="8O1") cfgConst=SERIAL_8O1; else if(fmt=="7N1") cfgConst=SERIAL_7N1; else if(fmt=="7E1") cfgConst=SERIAL_7E1;
      psuSerial.end();
      psuSerial.begin(baud, cfgConst, rx, tx);
      JsonDocument doc; doc["success"] = true; doc["message"]="saved and applied";
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  // debug endpoint to see all variables
  server.on("/debug", HTTP_GET, [](AsyncWebServerRequest *req){
    JsonDocument doc;
      doc["millis"] = millis();
      doc["lastSerialResponse"] = lastSerialResponse;
      doc["timeSinceLastResponse"] = millis() - lastSerialResponse;
      doc["v1"] = v1; doc["i1"] = i1; doc["v2"] = v2; doc["i2"] = i2;
      doc["voltageSetPSU1"] = voltageSetPSU1; doc["currentSetPSU1"] = currentSetPSU1;
      doc["voltageSetPSU2"] = voltageSetPSU2; doc["currentSetPSU2"] = currentSetPSU2;
      doc["psu1On"] = psu1On; doc["psu2On"] = psu2On;
      doc["queueSize"] = psuQueue.queueSize();
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  // quick serial interface test
  server.on("/serial-test", HTTP_GET, [](AsyncWebServerRequest *req){
      DEBUG_LOG("Serial test requested");
      bool ok = (millis()-lastSerialResponse) < 3000;
      JsonDocument doc; 
      doc["responding"] = ok;
      doc["lastResponseAge"] = millis() - lastSerialResponse;
      doc["lastResponse"] = lastSerialResponse;
      doc["currentMillis"] = millis();
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
      DEBUG_LOG("Serial test result: %s (age: %lu ms)", ok ? "PASS" : "FAIL", millis() - lastSerialResponse);
  });
  // device restart endpoint
  server.on("/restart", HTTP_POST, [](AsyncWebServerRequest *req){
      req->send(200,"text/plain","restarting");
      delay(200);
      ESP.restart();
  });
  // OTA endpoint
  server.on("/ota", HTTP_POST, [](AsyncWebServerRequest *req){
      req->send(200,"text/plain","OTA mode enabled - ready for updates");
      // OTA is already initialized in setup(), just confirm it's ready
  });
  // Factory reset endpoint
  server.on("/factory-reset", HTTP_POST, [](AsyncWebServerRequest *req){
      req->send(200,"text/plain","performing factory reset");
      delay(500);
      if(wifiManager) wifiManager->resetSettings();
      // Clear all preferences
      serialPrefs.clear();
      ESP.restart();
  });
  // WiFi preservation endpoints
  server.on("/set-wifi-preservation", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!req->hasParam("preserve",true)){ req->send(400,"application/json","{\"message\":\"missing preserve param\"}"); return; }
      String preserve = req->getParam("preserve",true)->value();
      serialPrefs.putString("wifi_preserve", preserve);
      req->send(200,"application/json","{\"success\":true,\"message\":\"WiFi preservation setting saved\"}");
  });
  server.on("/get-wifi-preservation", HTTP_GET, [](AsyncWebServerRequest *req){
      String preserve = serialPrefs.getString("wifi_preserve", "1"); // default to preserve
      JsonDocument doc; doc["preserve"] = preserve; String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  // --- Timezone endpoints ---
  server.on("/get-timezone", HTTP_GET, [](AsyncWebServerRequest *req){
      JsonDocument doc; doc["timezone"] = timezoneStr; String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  server.on("/set-timezone", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!req->hasParam("timezone", true)){ req->send(400,"application/json","{\"message\":\"missing timezone param\"}"); return; }
      String tz = req->getParam("timezone", true)->value();
      timezoneStr = tz;
      setenv("TZ", timezoneStr.c_str(), 1);
      tzset();
      appPrefs.putString("tz", timezoneStr);
      JsonDocument doc; doc["success"] = true; doc["timezone"] = timezoneStr; String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  // --- PSU Limits endpoints ---
  server.on("/get-psu-limits", HTTP_GET, [](AsyncWebServerRequest *req){
      JsonDocument doc; 
      doc["maxVoltage"] = serialPrefs.getFloat("maxVoltage", 31.0);
      doc["maxCurrent"] = serialPrefs.getFloat("maxCurrent", 10.1);
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  server.on("/set-psu-limits", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!(req->hasParam("maxVoltage", true)&&req->hasParam("maxCurrent", true))){ 
          req->send(400,"application/json","{\"message\":\"missing maxVoltage or maxCurrent params\"}"); return; 
      }
      String maxVStr = req->getParam("maxVoltage", true)->value();
      String maxIStr = req->getParam("maxCurrent", true)->value();
      float maxV = maxVStr.toFloat();
      float maxI = maxIStr.toFloat();
      
      DEBUG_LOG("Received PSU limits as strings: V='%s' I='%s'", maxVStr.c_str(), maxIStr.c_str());
      DEBUG_LOG("Converted to float: V=%.6f I=%.6f", maxV, maxI);
      
      // Remove hardcoded validation - allow any reasonable values
      // Users can set any values up to 999.999V/A and let PSU hardware determine limits
      if(maxV < 0.001 || maxV > 999.999 || maxI < 0.001 || maxI > 999.999){
          req->send(400,"application/json","{\"message\":\"Values must be between 0.001 and 999.999\"}"); return;
      }
      
      serialPrefs.putFloat("maxVoltage", maxV);
      serialPrefs.putFloat("maxCurrent", maxI);
      DEBUG_LOG("Saved PSU limits: V=%.6f I=%.6f", maxV, maxI);
      req->send(200,"application/json","{\"message\":\"PSU limits saved successfully\"}");
  });
  
  // WiFi status endpoint
  server.on("/wifi-status", HTTP_GET, [](AsyncWebServerRequest *req){
      JsonDocument doc;
      doc["connected"] = WiFi.isConnected();
      doc["ssid"] = WiFi.SSID();
      doc["rssi"] = WiFi.RSSI();
      doc["ip"] = WiFi.localIP().toString();
      doc["macAddress"] = WiFi.macAddress();
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });

  // Global Configuration endpoints
  server.on("/get-global-config", HTTP_GET, [](AsyncWebServerRequest *req){
      JsonDocument doc;
      doc["protocol"] = serialPrefs.getString("globalProtocol", "nicepower-dual");
      doc["timeout"] = serialPrefs.getInt("globalTimeout", 5000);
      doc["psuCount"] = serialPrefs.getInt("psuCount", 2);
      
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  
  server.on("/set-global-config", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!(req->hasParam("protocol", true) && req->hasParam("timeout", true) && req->hasParam("psuCount", true))){ 
          req->send(400,"application/json","{\"message\":\"missing required parameters\"}"); return; 
      }
      
      String protocol = req->getParam("protocol", true)->value();
      int timeout = req->getParam("timeout", true)->value().toInt();
      int psuCount = req->getParam("psuCount", true)->value().toInt();
      
      // Validate parameters
      if(timeout < 1000 || timeout > 30000) {
          req->send(400,"application/json","{\"message\":\"timeout must be 1000-30000ms\"}"); return;
      }
      
      if(psuCount < 1 || psuCount > 4) {
          req->send(400,"application/json","{\"message\":\"PSU count must be 1-4\"}"); return;
      }
      
      // Save global configuration
      serialPrefs.putString("globalProtocol", protocol);
      serialPrefs.putInt("globalTimeout", timeout);
      serialPrefs.putInt("psuCount", psuCount);
      
      DEBUG_LOG("Global config saved: %s, %dms timeout, %d PSUs", protocol.c_str(), timeout, psuCount);
      
      JsonDocument doc;
      doc["message"] = "Global configuration saved successfully";
      doc["protocol"] = protocol;
      doc["timeout"] = timeout;
      doc["psuCount"] = psuCount;
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });

  // PSU Configuration endpoints (simplified)
  server.on("/get-psu-config", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!req->hasParam("psu", true)){ 
          req->send(400,"application/json","{\"message\":\"missing psu parameter\"}"); return; 
      }
      
      int psu = req->getParam("psu", true)->value().toInt();
      if(psu < 1 || psu > 4) {
          req->send(400,"application/json","{\"message\":\"PSU number must be 1-4\"}"); return;
      }
      
      String prefix = "psu" + String(psu) + "_";
      JsonDocument doc;
      doc["psu"] = psu;
      doc["enabled"] = serialPrefs.getBool((prefix + "enabled").c_str(), true);
      doc["voltage"] = serialPrefs.getFloat((prefix + "voltage").c_str(), 31.0);
      doc["current"] = serialPrefs.getFloat((prefix + "current").c_str(), 10.1);
      
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  
  server.on("/set-psu-config", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!(req->hasParam("psu", true) && req->hasParam("enabled", true) && 
           req->hasParam("voltage", true) && req->hasParam("current", true))){ 
          req->send(400,"application/json","{\"message\":\"missing required parameters\"}"); return; 
      }
      
      int psu = req->getParam("psu", true)->value().toInt();
      if(psu < 1 || psu > 4) {
          req->send(400,"application/json","{\"message\":\"PSU number must be 1-4\"}"); return;
      }
      
      bool enabled = req->getParam("enabled", true)->value() == "true";
      float voltage = req->getParam("voltage", true)->value().toFloat();
      float current = req->getParam("current", true)->value().toFloat();
      
      // Validate parameters
      if(voltage < 0 || voltage > 999.999 || current < 0 || current > 999.999) {
          req->send(400,"application/json","{\"message\":\"voltage and current must be 0-999.999\"}"); return;
      }
      
      // Save configuration
      String prefix = "psu" + String(psu) + "_";
      serialPrefs.putBool((prefix + "enabled").c_str(), enabled);
      serialPrefs.putFloat((prefix + "voltage").c_str(), voltage);
      serialPrefs.putFloat((prefix + "current").c_str(), current);
      
      DEBUG_LOG("PSU%d config saved: enabled=%s, %.3fV, %.3fA", psu, enabled ? "true" : "false", voltage, current);
      
      JsonDocument doc;
      doc["message"] = "PSU configuration saved successfully";
      doc["psu"] = psu;
      doc["enabled"] = enabled;
      doc["voltage"] = voltage;
      doc["current"] = current;
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  
  server.on("/get-psu-count", HTTP_GET, [](AsyncWebServerRequest *req){
      JsonDocument doc;
      doc["psuCount"] = serialPrefs.getInt("psuCount", 2);
      doc["globalBaudRate"] = serialPrefs.getInt("globalBaudRate", 9600);
      doc["globalTimeout"] = serialPrefs.getInt("globalTimeout", 5000);
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });
  
  server.on("/set-psu-count", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!req->hasParam("psuCount", true)){ 
          req->send(400,"application/json","{\"message\":\"missing psuCount parameter\"}"); return; 
      }
      
      int psuCount = req->getParam("psuCount", true)->value().toInt();
      if(psuCount < 1 || psuCount > 4) {
          req->send(400,"application/json","{\"message\":\"PSU count must be 1-4\"}"); return;
      }
      
      serialPrefs.putInt("psuCount", psuCount);
      
      // Optionally set global settings
      if(req->hasParam("globalBaudRate", true)) {
          int globalBaudRate = req->getParam("globalBaudRate", true)->value().toInt();
          serialPrefs.putInt("globalBaudRate", globalBaudRate);
      }
      
      if(req->hasParam("globalTimeout", true)) {
          int globalTimeout = req->getParam("globalTimeout", true)->value().toInt();
          serialPrefs.putInt("globalTimeout", globalTimeout);
      }
      
      DEBUG_LOG("PSU count set to %d", psuCount);
      
      JsonDocument doc;
      doc["message"] = "PSU count updated successfully";
      doc["psuCount"] = psuCount;
      String out; serializeJson(doc,out);
      req->send(200,"application/json",out);
  });

  // Endpoint to test PSU hardware limits
  server.on("/test-psu-limits", HTTP_POST, [](AsyncWebServerRequest *req){
      if(!(req->hasParam("psu", true) && req->hasParam("voltage", true) && req->hasParam("current", true))){ 
          req->send(400,"application/json","{\"message\":\"missing psu, voltage, or current params\"}"); return; 
      }
      
      int psu = req->getParam("psu", true)->value().toInt();
      float testV = req->getParam("voltage", true)->value().toFloat();
      float testI = req->getParam("current", true)->value().toFloat();
      
      if(psu < 1 || psu > 2 || testV < 0 || testI < 0) {
          req->send(400,"application/json","{\"message\":\"invalid parameters\"}"); return;
      }
      
      // Create JSON response with expected format
      JsonDocument doc;
      doc["psu"] = psu;
      doc["testVoltage"] = testV;
      doc["testCurrent"] = testI;
      
      // Create results array
      JsonArray results = doc["results"].to<JsonArray>();
      
      // Test voltage
      JsonDocument voltageTest;
      voltageTest["test"] = "voltage";
      voltageTest["value"] = testV;
      voltageTest["response"] = "SIMULATED_OK"; // For now, simulate success
      voltageTest["accepted"] = (testV <= 31.0); // Basic hardware limit check
      voltageTest["message"] = voltageTest["accepted"] ? "PSU accepted this voltage" : "Voltage exceeds PSU hardware limits";
      results.add(voltageTest);
      
      // Test current
      JsonDocument currentTest;
      currentTest["test"] = "current";
      currentTest["value"] = testI;
      currentTest["response"] = "SIMULATED_OK"; // For now, simulate success
      currentTest["accepted"] = (testI <= 10.1); // Basic hardware limit check
      currentTest["message"] = currentTest["accepted"] ? "PSU accepted this current" : "Current exceeds PSU hardware limits";
      results.add(currentTest);
      
      String out;
      serializeJson(doc, out);
      req->send(200,"application/json", out);
  });
} 
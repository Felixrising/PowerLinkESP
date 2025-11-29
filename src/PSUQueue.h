#pragma once
#include <Arduino.h>
#include <map>
#include <queue>
#include <functional>

struct PSUCommand {
  String command;
  String responseID;
  std::function<void(const String&)> handler;
  unsigned long timestamp;
  bool responded;
  
  PSUCommand() : timestamp(0), responded(false) {}
  PSUCommand(const String& cmd, const String& id, std::function<void(const String&)> h) 
    : command(cmd), responseID(id), handler(h), timestamp(millis()), responded(false) {}
};

class PSUQueue {
private:
  std::queue<PSUCommand> commandQueue;
  std::map<String, PSUCommand> commandMap;
  unsigned long lastSendTime = 0;
  static const unsigned long SEND_INTERVAL = 300; // ms between commands
  static const unsigned long TIMEOUT_MS = 5000;   // 5 second timeout
  static const size_t        MAX_QUEUE_DEPTH = 10;

public:
  bool enqueueCommand(const String& command, const String& responseID, std::function<void(const String&)> handler) {
    if (commandQueue.size() >= MAX_QUEUE_DEPTH) {
      return false;
    }
    commandQueue.push(PSUCommand(command, responseID, handler));
    return true;
  }

  void processQueue(Stream& serial) {
    // Clean up timed out commands
    auto it = commandMap.begin();
    while (it != commandMap.end()) {
      if (millis() - it->second.timestamp > TIMEOUT_MS) {
        if (it->second.handler) {
          it->second.handler("TIMEOUT");
        }
        it = commandMap.erase(it);
      } else {
        ++it;
      }
    }

    // Send next command if enough time has passed
    if (!commandQueue.empty() && (millis() - lastSendTime) >= SEND_INTERVAL) {
      PSUCommand cmd = commandQueue.front();
      commandQueue.pop();
      
      serial.print(cmd.command);
      commandMap[cmd.responseID] = cmd;
      lastSendTime = millis();
    }
  }

  void handleResponse(const String& response) {
    if (response.length() < 3) return;
    String rid = response.substring(1, 3);
    auto it = commandMap.find(rid);
    if (it != commandMap.end()) {
      PSUCommand &cmd = it->second;
      if (cmd.handler) cmd.handler(response);
      cmd.responded = true;
      commandMap.erase(it);
    } else {
      Serial.println("Unknown response ID: " + rid);
    }
  }

  size_t queueSize() const {
    return commandQueue.size() + commandMap.size();
  }
};

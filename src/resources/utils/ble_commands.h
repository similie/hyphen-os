// ble_commands.h — parsing and building the JSON messages carried over
// Bluetooth. Depends only on ArduinoJson and String, so it is host-tested
// (test_ble). Message reference: docs/bluetooth.md.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

namespace hyphen {
namespace ble {

constexpr int kProtocolVersion = 1;

// Where a request is answered. The main loop can be busy for minutes while the
// modem hunts for signal, which is exactly when someone is standing there with
// a phone. Anything answerable from cached data is therefore served by the
// Bluetooth task; only requests that touch device state wait for the main loop.
enum class Route { UNKNOWN, BLUETOOTH_TASK, MAIN_LOOP };

struct Request {
  long id = 0;
  String op;
  String name;
  String arg;
  bool on = false;
  bool logs = false;
};

inline Route routeFor(const String &op) {
  if (op == "ping" || op == "info" || op == "status" || op == "last" ||
      op == "watch" || op == "bye") {
    return Route::BLUETOOTH_TASK;
  }
  if (op == "catalog" || op == "devices" || op == "get" || op == "call") {
    return Route::MAIN_LOOP;
  }
  return Route::UNKNOWN;
}

// Returns nullptr on success, otherwise a short error code for the reply.
inline const char *parseRequest(const char *json, size_t length, Request &out) {
  JsonDocument doc;
  if (deserializeJson(doc, json, length)) {
    return "bad_json";
  }
  out.id = doc["id"] | 0L;
  out.op = doc["op"] | "";
  out.name = doc["name"] | "";
  out.arg = doc["arg"] | "";
  out.on = doc["on"] | false;
  out.logs = doc["logs"] | false;
  if (routeFor(out.op) == Route::UNKNOWN) {
    return "unknown_op";
  }
  if ((out.op == "get" || out.op == "call") &&
      (out.name.length() == 0 || out.name.indexOf('/') >= 0)) {
    return "bad_name";  // '/' would corrupt the topic the library parses
  }
  return nullptr;
}

inline String errorReply(long id, const char *code) {
  JsonDocument doc;
  doc["id"] = id;
  doc["ok"] = false;
  doc["error"] = code;
  String out;
  serializeJson(doc, out);
  return out;
}

inline String pendingReply(long id) {
  JsonDocument doc;
  doc["id"] = id;
  doc["pending"] = true;
  String out;
  serializeJson(doc, out);
  return out;
}

// `dataJson` must already be valid JSON; it is embedded unchanged.
inline String okReply(long id, const String &dataJson) {
  String out = "{\"id\":" + String(id) + ",\"ok\":true";
  if (dataJson.length() > 0) {
    out += ",\"data\":" + dataJson;
  }
  out += "}";
  return out;
}

// A sensor payload as it was handed to the network, plus whether it was sent
// live (true) or went to the SD card (false).
inline String payloadEvent(const String &topic, const String &dataJson, bool sent) {
  return "{\"ev\":\"payload\",\"topic\":\"" + topic + "\",\"sent\":" +
         (sent ? "true" : "false") + ",\"data\":" + dataJson + "}";
}

inline String logEvent(const String &line) {
  JsonDocument doc;
  doc["ev"] = "log";
  doc["line"] = line;
  String out;
  serializeJson(doc, out);
  return out;
}

}  // namespace ble
}  // namespace hyphen

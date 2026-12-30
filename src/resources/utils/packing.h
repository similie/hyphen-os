// packing.h — a JSON message as MessagePack, which is about a fifth smaller (host-tested).
//
// The server turns it back into JSON as soon as it arrives. That needs version 2.0.2
// of the API of Hyphen Command Center.
#pragma once

#include <ArduinoJson.h>
#include <stdint.h>

#include <vector>

namespace hyphen {
namespace packing {

// Empty when it isn't a JSON object. Such a message goes out as it is.
inline std::vector<uint8_t> pack(const char *json) {
  JsonDocument doc;
  if (json == nullptr || deserializeJson(doc, json) || !doc.is<JsonObject>()) {
    return {};
  }
  std::vector<uint8_t> packed(measureMsgPack(doc));
  serializeMsgPack(doc, packed.data(), packed.size());
  return packed;
}

}  // namespace packing
}  // namespace hyphen

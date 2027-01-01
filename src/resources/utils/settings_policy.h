// settings_policy.h — which settings of a board can change over the air, and when new ones
// have proven to work (no Arduino, host-tested). system/settings-change.h does the rest.
#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace hyphen {
namespace settings {

namespace detail {

inline bool oneOf(const char *name, const char *const *names) {
  for (; *names != nullptr; names++) {
    if (strcmp(name, *names) == 0) {
      return true;
    }
  }
  return false;
}

// Some of these end up inside a command to the modem, in quotes.
inline bool plain(const char *value, size_t length) {
  for (size_t i = 0; i < length; i++) {
    if ((uint8_t)value[i] < 0x20 || value[i] == 0x7F || value[i] == '"') {
      return false;
    }
  }
  return true;
}

inline bool number(const char *value, size_t length, long most) {
  if (length == 0 || length > 5) {
    return false;
  }
  for (size_t i = 0; i < length; i++) {
    if (value[i] < '0' || value[i] > '9') {
      return false;
    }
  }
  return atol(value) <= most;
}

}  // namespace detail

// Why this can't be set, nullptr when it can.
//
// Never over the air: who the board is, its keys and its server, because then nobody could
// tell it to come back. And not the PIN of the SIM card: a wrong one is tried again and
// again, and after three times the card is locked, which no going back repairs.
inline const char *refusal(const char *name, const char *value, size_t length) {
  static const char *const WIFI_PASSWORDS[] = {"wifi_pass", "ap_pass", nullptr};
  static const char *const SWITCHES[] = {"ap", "wss_insecure", nullptr};
  static const char *const PORTS[] = {"cam_port", "wss_port", nullptr};
  static const char *const TEXTS[] = {"cam_host", "wss_host", "wss_path", nullptr};
  if (strlen(value) != length) {
    return "it holds a 0";
  }
  if (strcmp(name, "wifi_ssid") == 0) {
    return length >= 1 && length <= 32 ? nullptr : "a WiFi name has 1 to 32 characters";
  }
  if (detail::oneOf(name, WIFI_PASSWORDS)) {
    return length >= 8 && length <= 64 ? nullptr : "a WiFi password has 8 to 64 characters";
  }
  if (strcmp(name, "apn") == 0) {
    return length >= 1 && length <= 99 && detail::plain(value, length) ? nullptr : "not an APN";
  }
  if (strcmp(name, "connection") == 0) {
    return detail::number(value, length, 3) ? nullptr : "a connection is 0 to 3";
  }
  if (detail::oneOf(name, SWITCHES)) {
    return detail::number(value, length, 1) ? nullptr : "only 0 or 1";
  }
  if (detail::oneOf(name, PORTS)) {
    return detail::number(value, length, 65535) ? nullptr : "not a port";
  }
  if (detail::oneOf(name, TEXTS)) {
    return length <= 200 && detail::plain(value, length) ? nullptr : "not a text";
  }
  return "it can't change over the air";
}

struct Now {
  bool reachedServer;
  uint32_t uptime;
  // The change is about the WiFi, and where the board is connected at the moment.
  bool newWiFi;
  bool overWiFi;
  bool inNewWiFi;
  // The change is about the modem.
  bool newModem;
};

enum class Verdict { WAIT, KEEP, GO_BACK };
struct Judgement {
  Verdict verdict;
  const char *why;  // one word for the server, or empty
};

// A board knows more than one WiFi, so it may be online without the new one. Then the new
// one doesn't work. When it is online in another way altogether, nobody can tell, and the
// new values stay: they do no harm.
inline Judgement judge(const Now &now, uint32_t trialMs) {
  if (!now.reachedServer) {
    return now.uptime >= trialMs ? Judgement{Verdict::GO_BACK, "offline"} : Judgement{Verdict::WAIT, ""};
  }
  if (now.newWiFi && now.overWiFi && !now.inNewWiFi) {
    return {Verdict::GO_BACK, "wifi"};
  }
  const bool unused = now.overWiFi ? now.newModem : now.newWiFi;
  return {Verdict::KEEP, unused ? "unused" : ""};
}

}  // namespace settings
}  // namespace hyphen

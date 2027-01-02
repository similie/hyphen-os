// sensor_math.h — pure helpers for the sensor drivers (no Arduino,
// host-tested).
#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>

namespace hyphen {
namespace sensor {

// Middle value of an ascending array whose unused slots hold `noValue`.
// Returns `noValue` when nothing valid is stored.
inline int medianOfValid(const int *sorted, size_t n, int noValue) {
  size_t valid = 0;
  while (valid < n && sorted[valid] != noValue) {
    valid++;
  }
  return valid == 0 ? noValue : sorted[valid / 2];
}

// Adds up readings, skipping empty slots and jumps larger than `maxStep` from
// the last accepted one. Works in float: the old version cut every reading to
// two decimals first, which lost up to 40% of light rain (0.017 mm -> 0.01).
inline float sumOfValid(const float *v, size_t n, float noValue, float maxStep) {
  float sum = 0.0f;
  float last = 0.0f;
  bool any = false;
  for (size_t i = 0; i < n; i++) {
    if (v[i] == noValue || isnan(v[i]) || fabsf(v[i] - last) > maxStep) {
      continue;
    }
    last = v[i];
    sum += v[i];
    any = true;
  }
  return any ? sum : noValue;
}

// 12-bit two's-complement sample, left-justified in two bytes (LIS3DH).
inline int16_t signed12(uint8_t low, uint8_t high) {
  return static_cast<int16_t>(
             static_cast<uint16_t>((static_cast<uint16_t>(high) << 8) | low)) >>
         4;
}

inline float pulsesPerSecond(uint32_t pulses, uint32_t elapsedMs) {
  return elapsedMs == 0 ? 0.0f : pulses * 1000.0f / elapsedMs;
}

// Volume behind `pulses` counted during `elapsedMs`. The calibration is made for
// one-second steps: litres/minute = pulses/factor + offset, for each second WITH
// pulses. After a long block of the main loop the offset therefore counts for at
// most one second per pulse, not for the whole time.
inline float flowMillilitres(uint32_t pulses, uint32_t elapsedMs, float factor,
                             float offset) {
  if (pulses == 0 || factor == 0.0f) {
    return 0.0f;
  }
  const float seconds = elapsedMs / 1000.0f;
  const float flowing = pulses < seconds ? pulses : seconds;
  const float ml = (pulses / factor + offset * flowing) * 1000.0f / 60.0f;
  return ml > 0.0f ? ml : 0.0f;
}

// Is this a complete SDI-12 reply from the sensor we asked? The address must
// stand directly before the first value, and the line must have been finished.
// Characters before the address are tolerated: the ESP32 often picks up a stray
// one while the bus turns round, and the parser already skips them.
//   address  the sensor's address character, or 0 to skip that check
inline bool sdi12ReplyOk(const char *reply, char address) {
  if (reply == nullptr) {
    return false;
  }
  size_t i = 0;
  while (reply[i] != '\0' && reply[i] != '+' && reply[i] != '-') {
    i++;
  }
  if (reply[i] == '\0' || i == 0) {
    return false;
  }
  if (address != 0 && reply[i - 1] != address) {
    return false;
  }
  bool digit = false;
  for (; reply[i] != '\0'; i++) {
    if (reply[i] >= '0' && reply[i] <= '9') {
      digit = true;
    }
    if (reply[i] == '\r' || reply[i] == '\n') {
      return digit;
    }
  }
  return false;  // cut off before the line end
}

// How many values an SDI-12 reply has. Each starts with its sign.
inline size_t sdi12Values(const char *reply) {
  size_t values = 0;
  for (; reply != nullptr && *reply != '\0' && *reply != '\r' && *reply != '\n'; reply++) {
    if (*reply == '+' || *reply == '-') {
      values++;
    }
  }
  return values;
}

// A character that gets lost on the wire can take the start of a value with it. Such a
// reply still looks complete, but all values behind that place move up by one, and a
// temperature is taken for the humidity. So a reply counts when it has as many values as
// usual. When two in a row have another number, it is the sensor that is another one.
class ValueCount {
 public:
  // expected: for the first reply, when nothing is known about the sensor yet
  bool right(size_t count, size_t expected) {
    if (usual_ == 0) {
      usual_ = expected;
    }
    const bool twice = count == last_;
    last_ = count;
    if (count == 0 || (count != usual_ && !twice)) {
      return false;
    }
    usual_ = count;
    return true;
  }

 private:
  size_t usual_ = 0;
  size_t last_ = 0;
};

}  // namespace sensor
}  // namespace hyphen

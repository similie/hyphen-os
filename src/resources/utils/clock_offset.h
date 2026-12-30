// clock_offset.h — how far the clock is from UTC, in minutes (no Arduino, host-tested).
//
// Clocks are not always whole hours apart: India is +5:30, Nepal +5:45,
// Newfoundland -3:30.
#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

namespace hyphen {
namespace clock_offset {

constexpr int kEarliest = -12 * 60;
constexpr int kLatest = 14 * 60;  // Kiribati
constexpr int kInvalid = INT32_MIN;

inline bool valid(int minutes) {
  return minutes >= kEarliest && minutes <= kLatest && minutes % 15 == 0;
}

// Hours as they are typed: "9", "-3.5", "5.75" or "5:45". kInvalid for all else.
inline int parse(const char *text) {
  if (text == nullptr) {
    return kInvalid;
  }
  while (*text == ' ') {
    text++;
  }
  const bool west = *text == '-';
  if (*text == '-' || *text == '+') {
    text++;
  }
  if (*text < '0' || *text > '9') {
    return kInvalid;
  }
  char *rest = nullptr;
  const double hours = strtod(text, &rest);
  if (!(hours <= 14)) {
    return kInvalid;
  }
  double minutes = hours * 60;
  if (*rest == ':') {
    const char *after = rest + 1;
    const long extra = strtol(after, &rest, 10);
    if (rest != after + 2 || extra < 0 || extra > 59 || hours != floor(hours)) {
      return kInvalid;
    }
    minutes += extra;
  }
  while (*rest == ' ') {
    rest++;
  }
  if (*rest != '\0' || minutes != floor(minutes)) {
    return kInvalid;
  }
  const int signed_minutes = (int)(west ? -minutes : minutes);
  return valid(signed_minutes) ? signed_minutes : kInvalid;
}

// The saved settings have one int for this, and older firmware wrote hours into
// it. Whole hours stay hours, so both can read them. Anything else is saved in
// minutes: 15 is the smallest, and no clock is 15 hours away.
inline int toSaved(int minutes) {
  return minutes % 60 == 0 ? minutes / 60 : minutes;
}
inline int fromSaved(int saved) {
  const int minutes = abs(saved) <= 14 ? saved * 60 : saved;
  return valid(minutes) ? minutes : kInvalid;
}

// For the TZ variable, which counts the other way round: +5:30 is "UTC-05:30".
inline void posix(int minutes, char *out, size_t size) {
  snprintf(out, size, "UTC%c%02d:%02d", minutes > 0 ? '-' : '+',
           abs(minutes) / 60, abs(minutes) % 60);
}

}  // namespace clock_offset
}  // namespace hyphen

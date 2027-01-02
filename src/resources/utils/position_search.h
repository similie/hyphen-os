// position_search.h — when a place from GPS is good enough, and when to stop looking.
//
// Plain integers and floats, no Arduino, so it is tested on the host. The modem finds a
// first place with few satellites and gets better within seconds, so the search goes on a
// little after that. Under trees or next to a house it takes the best of what it heard.
//
// The number of satellites says more than hdop: indoors, with 5 to 15 of them, the modem
// called its place good while its altitude was up to 50 metres off. Outdoors it hears more than 20.
#pragma once

#include <stdint.h>

#include "timing.h"

namespace hyphen {
namespace position {

struct Place {
  float lat = 0;  // degrees, south is negative
  float lng = 0;  // degrees, west is negative
  float alt = 0;  // metres above the sea
  float hdop = 0; // how good it is, lower is better. 0 when the modem didn't say
  uint8_t satellites = 0;
  uint32_t at = 0; // seconds since 1970, from the satellites
};

static const uint32_t ASK_EVERY_MS = 3000;
// An older one is from before the modem lost the sky.
static const uint32_t FRESH_MS = 2 * ASK_EVERY_MS;
static const uint32_t SETTLE_MS = 10000;
static const float GOOD_HDOP = 1.5f;
static const uint8_t GOOD_SATELLITES = 16;
// Above this it is a guess, and no place on the map is better than a wrong one.
static const float WORST_HDOP = 10.0f;

class Search {
public:
  void start(uint32_t now, uint32_t mostMs) {
    running_ = true;
    found_ = false;
    started_ = now;
    most_ = mostMs;
    asked_ = now - ASK_EVERY_MS; // the first time at once
  }
  bool running() const { return running_; }
  bool found() const { return found_; }
  const Place &place() const { return best_; }

  // Whether it is time to ask the modem again.
  bool due(uint32_t now) {
    if (!running_ || !timing::timedOut(asked_, now, ASK_EVERY_MS)) {
      return false;
    }
    asked_ = now;
    return true;
  }

  // What the modem said, or nothing. Returns true once, when the search is over.
  bool heard(const Place *place, uint32_t ageMs, uint32_t now) {
    if (!running_) {
      return false;
    }
    if (place != nullptr && ageMs < FRESH_MS && ageMs <= timing::elapsed(started_, now) &&
        place->hdop > 0 && place->hdop <= WORST_HDOP) {
      if (!found_) {
        firstAt_ = now;
      }
      if (!found_ || better(*place)) {
        best_ = *place;
      }
      found_ = true;
    }
    const bool settled = found_ && best_.hdop <= GOOD_HDOP && best_.satellites >= GOOD_SATELLITES &&
                         timing::timedOut(firstAt_, now, SETTLE_MS);
    if (settled || timing::timedOut(started_, now, most_)) {
      running_ = false;
      return true;
    }
    return false;
  }

private:
  // Enough satellites first, then hdop. Of two that are as good the newer one.
  bool better(const Place &place) const {
    const bool now = place.satellites >= GOOD_SATELLITES, before = best_.satellites >= GOOD_SATELLITES;
    return now != before ? now : place.hdop <= best_.hdop;
  }
  bool running_ = false, found_ = false;
  uint32_t started_ = 0, most_ = 0, asked_ = 0, firstAt_ = 0;
  Place best_;
};

} // namespace position
} // namespace hyphen

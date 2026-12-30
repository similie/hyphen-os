// battery_policy.h — pure battery-gauge decisions (no Arduino, host-tested).
//
// Why this exists: the pack size used to be re-guessed from the voltage on every
// reading, with cut-offs at 6.3 V and 10.5 V. A 3-cell pack that had drained
// below 10.5 V was therefore re-labelled as a 2-cell pack, and the reported
// charge JUMPED UP (e.g. 10.2 V: 50% -> 81%). autoLowPowerMode() then saw a
// "healthy" battery and kept the radio on exactly when it needed to save power.
#pragma once

#include <math.h>
#include <stdint.h>

#include "aggregation.h"

namespace hyphen {
namespace battery {

// Below this the board could not be running from the pack, so the reading means
// "gauge missing or not answering", not "battery empty".
constexpr float kMinPlausiblePackV = 2.0f;

inline bool plausible(float packV) {
  return !isnan(packV) && packV >= kMinPlausiblePackV;
}

// The median of the samples that the gauge answered. NAN when most of them are
// missing: a chip that answers now and then is not to be trusted.
inline float voltageOf(const float *samples, uint8_t count) {
  float answers[8];
  uint8_t known = 0;
  for (uint8_t i = 0; i < count && known < 8; i++) {
    if (!isnan(samples[i])) {
      answers[known++] = samples[i];
    }
  }
  return known * 2 > count ? agg::median(answers, known) : NAN;
}

// Smallest cell count (1-3) that can explain this voltage. A pack is never far
// above cells * maxCellV, so the full-charge voltage is the reliable divider;
// 3% covers gauge tolerance.
inline uint8_t cellsForVoltage(float packV, float maxCellV) {
  for (uint8_t cells = 1; cells < 3; cells++) {
    if (packV <= maxCellV * 1.03f * cells) {
      return cells;
    }
  }
  return 3;
}

// Remembers the pack size. Cells are not removed from a running device, so the
// count may be corrected upwards (after `kConfirm` agreeing readings, so one
// spike cannot do it) but a falling voltage never lowers it.
class CellCounter {
 public:
  static constexpr uint8_t kConfirm = 3;

  // `fixedCells` 1-3 pins the count; 0 means detect.
  explicit CellCounter(uint8_t fixedCells = 0) : fixed_(fixedCells) {}

  uint8_t count() const { return fixed_ ? fixed_ : cells_; }

  // Start from the count stored on an earlier boot. Ignored when the pack is
  // below 2.5 V per cell for that count: no working pack gets there, so the
  // board has been moved to a smaller battery (or came off a bench supply).
  void remember(uint8_t cells, float packV) {
    if (cells >= 1 && cells <= 3 && plausible(packV) && packV >= cells * 2.5f) {
      cells_ = cells;
    }
  }

  uint8_t update(float packV, float maxCellV) {
    if (fixed_ || !plausible(packV)) {
      return count();
    }
    const uint8_t seen = cellsForVoltage(packV, maxCellV);
    if (cells_ == 0) {
      cells_ = seen;
    } else if (seen > cells_) {
      if (++higher_ >= kConfirm) {
        cells_ = seen;
        higher_ = 0;
      }
    } else {
      higher_ = 0;
    }
    return cells_;
  }

 private:
  uint8_t fixed_;
  uint8_t cells_ = 0;
  uint8_t higher_ = 0;
};

// Charge estimate, 0-100. `fullV` is the highest pack voltage seen on this
// device; the empty point moves down by however far that is from the theoretical
// full voltage. (Same formula as before, moved here so it can be tested.)
inline float percent(float packV, float fullV, uint8_t cells, float minCellV,
                     float maxCellV) {
  const float floorV = cells * minCellV - fabsf(cells * maxCellV - fullV);
  const float span = fullV - floorV;
  if (span <= 0) {
    return 0.0f;
  }
  const float pct = 100.0f - ((fullV - packV) / span) * 100.0f;
  if (pct < 0.0f) {
    return 0.0f;
  }
  return pct > 100.0f ? 100.0f : pct;
}

}  // namespace battery
}  // namespace hyphen

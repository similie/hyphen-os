// ota_policy.h — pure decisions around a firmware update (no Arduino,
// host-tested). OTAUpdate supplies the clock and acts on the answers.
#pragma once

#include <stdint.h>

#include "resources/utils/timing.h"

namespace hyphen {
namespace ota {

// While an update runs, the main loop does nothing but keep the watchdog happy,
// so a hung download used to stop all readings forever. Give up when no bytes
// have arrived for `noProgressMs`, or when the whole thing takes `totalMs`.
inline bool stalled(uint32_t started, uint32_t lastProgress, uint32_t now,
                    uint32_t noProgressMs, uint32_t totalMs) {
  return timing::timedOut(lastProgress, now, noProgressMs) ||
         timing::timedOut(started, now, totalMs);
}

enum class Trial { NOTHING, CONFIRM, ROLL_BACK };

// A freshly installed image is on trial until it has reached the server once.
// Until then any reset makes the bootloader return to the previous image; if it
// never gets online within `trialMs` it is rolled back on purpose.
inline Trial judge(bool onTrial, bool reachedServer, uint32_t uptime,
                   uint32_t trialMs) {
  if (!onTrial) {
    return Trial::NOTHING;
  }
  if (reachedServer) {
    return Trial::CONFIRM;
  }
  return uptime >= trialMs ? Trial::ROLL_BACK : Trial::NOTHING;
}

}  // namespace ota
}  // namespace hyphen

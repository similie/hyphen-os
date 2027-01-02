// ota_policy.h — pure decisions around a firmware update (no Arduino,
// host-tested). OTAUpdate supplies the clock and acts on the answers.
#pragma once

#include <stdint.h>

#include "resources/utils/answer_head.h"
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

// How long to wait before the next try, after the connection broke off for the n-th time in
// a row (from 1 on).
inline uint32_t waitBeforeTry(uint32_t failed) {
  static const uint32_t WAITS_MS[] = {5000, 15000, 30000};
  return failed >= 1 && failed <= 3 ? WAITS_MS[failed - 1] : 60000;
}

// What the answer of a server means for a board that has `received` of `size` bytes.
// `size` is 0 as long as nobody said it.
enum class Answer {
  WHOLE,       // the file from its first byte on, also when only the rest was asked for
  REST,        // exactly the rest
  START_OVER,  // not the rest of this file: ask for the whole one
  LATER,       // no answer, or the server is busy or restarting
  NEVER,       // asking again won't help
};

inline Answer judgeAnswer(const AnswerHead &head, uint32_t received, uint32_t size) {
  const int status = head.status();
  if (!head.complete() || status == 408 || status == 429 || status >= 500) {
    return Answer::LATER;
  }
  if (status == 200) {
    return Answer::WHOLE;
  }
  if (received > 0 && (status == 206 || status == 416)) {
    const bool rest = status == 206 && head.hasRange() && head.from() == received &&
                      head.total() == size && head.length() == size - received;
    return rest ? Answer::REST : Answer::START_OVER;
  }
  return Answer::NEVER;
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

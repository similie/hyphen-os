// ble_protocol.h — the parts of the Bluetooth link that are pure logic: framing,
// the hold-to-enable button, session timing, and the pairing code arithmetic.
// No Arduino or radio headers, so everything here is host-tested (test_ble).
// The wire format is documented in docs/bluetooth.md; keep the two in step.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <string>

#include "resources/utils/timing.h"

namespace hyphen {
namespace ble {

// ---------------------------------------------------------------- framing ---
// A message (UTF-8 JSON) is cut into frames that fit one BLE write or
// notification. Byte 0 of every frame is a header, the rest is message data:
//   bit 7  first frame of a message
//   bit 6  last frame of a message
//   bits 0-5  frame counter within the message, wrapping at 64
constexpr uint8_t kFirst = 0x80;
constexpr uint8_t kLast = 0x40;
constexpr uint8_t kSeqMask = 0x3F;

class Reassembler {
 public:
  enum class Result { NEED_MORE, COMPLETE, ERROR };

  explicit Reassembler(size_t maxMessage) : max_(maxMessage) {}

  void reset() {
    active_ = false;
    seq_ = 0;
    buffer_.clear();
  }

  // ERROR drops the partial message; the sender must start again with a
  // first frame. A new first frame always restarts, so a client that gave up
  // halfway cannot wedge the link.
  Result feed(const uint8_t *data, size_t length) {
    if (data == nullptr || length == 0) {
      reset();
      return Result::ERROR;
    }
    const uint8_t header = data[0];
    if (header & kFirst) {
      reset();
      active_ = true;
    }
    if (!active_ || (header & kSeqMask) != seq_ ||
        buffer_.size() + (length - 1) > max_) {
      reset();
      return Result::ERROR;
    }
    buffer_.append(reinterpret_cast<const char *>(data + 1), length - 1);
    seq_ = (seq_ + 1) & kSeqMask;
    if (header & kLast) {
      active_ = false;
      return Result::COMPLETE;
    }
    return Result::NEED_MORE;
  }

  const std::string &message() const { return buffer_; }

 private:
  size_t max_;
  bool active_ = false;
  uint8_t seq_ = 0;
  std::string buffer_;
};

class Fragmenter {
 public:
  // `frameSize` includes the header byte and must be at least 2.
  Fragmenter(const char *message, size_t length, size_t frameSize)
      : message_(message), length_(length), frame_(frameSize < 2 ? 2 : frameSize) {}

  // Writes the next frame to `out` (which must hold frameSize bytes) and
  // returns its length, or 0 when the message is finished.
  size_t next(uint8_t *out) {
    if (done_) {
      return 0;
    }
    size_t take = length_ - offset_;
    if (take > frame_ - 1) {
      take = frame_ - 1;
    }
    uint8_t header = seq_;
    if (offset_ == 0) {
      header |= kFirst;
    }
    if (offset_ + take == length_) {
      header |= kLast;
      done_ = true;
    }
    out[0] = header;
    memcpy(out + 1, message_ + offset_, take);
    offset_ += take;
    seq_ = (seq_ + 1) & kSeqMask;
    return take + 1;
  }

 private:
  const char *message_;
  size_t length_;
  size_t frame_;
  size_t offset_ = 0;
  uint8_t seq_ = 0;
  bool done_ = false;
};

// ----------------------------------------------------------------- button ---
// Reports one "held" event per press. The pin must first be seen released for
// `armMs`: GPIO 34 has no internal pull-up, so on a board without the button
// circuit it can sit low forever, and that must never switch Bluetooth on.
//
// Often it is a wire held by hand. A contact that slips for less than
// `kSettleMs` doesn't end a press, but one that slips again and again does: that
// is a pin with nothing connected to it.
class HoldButton {
 public:
  static constexpr uint32_t kSettleMs = 200;
  static constexpr uint8_t kMaxSlips = 3;

  HoldButton(uint32_t holdMs, uint32_t armMs) : holdMs_(holdMs), armMs_(armMs) {}

  bool update(bool low, uint32_t now) {
    if (!started_) {
      started_ = true;
      pressed_ = low_ = ignore_ = low;
      since_ = lowSince_ = now;
      return false;
    }
    if (low != low_) {
      low_ = low;
      lowSince_ = now;
      if (pressed_ && !low && ++slips_ > kMaxSlips) {
        ignore_ = true;
      }
    }
    if (low_ != pressed_ && timing::timedOut(lowSince_, now, kSettleMs)) {
      pressed_ = low_;
      heldMs_ = timing::elapsed(since_, lowSince_);
      since_ = lowSince_;
      fired_ = false;
      if (pressed_) {
        ignore_ = !armed_;
        armed_ = false;
        slips_ = 0;
      }
    }
    if (!pressed_) {
      if (!low_ && timing::timedOut(since_, now, armMs_)) {
        armed_ = true;
      }
      return false;
    }
    if (low_ && !ignore_ && !fired_ && timing::timedOut(since_, now, holdMs_)) {
      fired_ = true;
      return true;
    }
    return false;
  }

  bool pressed() const { return pressed_; }
  // The press doesn't count: no clean release before it, or a bad contact.
  bool ignored() const { return ignore_; }
  // How long the last press was, once it is over.
  uint32_t heldMs() const { return heldMs_; }

 private:
  uint32_t holdMs_;
  uint32_t armMs_;
  bool started_ = false;
  bool low_ = false;
  bool pressed_ = false;
  bool armed_ = false;
  bool ignore_ = false;
  bool fired_ = false;
  uint8_t slips_ = 0;
  uint32_t since_ = 0;
  uint32_t lowSince_ = 0;
  uint32_t heldMs_ = 0;
};

// ---------------------------------------------------------------- session ---
struct SessionLimits {
  uint32_t advertiseMs = 5UL * 60UL * 1000UL;  // no phone connects: switch off
  uint32_t pairMs = 60UL * 1000UL;   // connected but not paired: drop the phone
  uint32_t idleMs = 10UL * 60UL * 1000UL;  // paired but silent: switch off
  uint8_t maxPairingFailures = 3;  // then switch off; needs the button again
};

// Decides when the radio goes on and off. Bluetooth is only ever on inside a
// window opened by the button, and every state has a way out by timeout.
class Session {
 public:
  enum class State { OFF, ADVERTISING, CONNECTED, READY };
  enum class Action { NONE, DROP_PEER, CLOSE };

  explicit Session(SessionLimits limits = SessionLimits()) : limits_(limits) {}

  State state() const { return state_; }
  bool isOpen() const { return state_ != State::OFF; }
  bool isReady() const { return state_ == State::READY; }

  void open(uint32_t now) {
    failures_ = 0;
    windowStart_ = now;
    enter(State::ADVERTISING, now);
  }
  void close() { state_ = State::OFF; }

  void onConnected(uint32_t now) {
    if (state_ == State::ADVERTISING) {
      enter(State::CONNECTED, now);
    }
  }

  void onPaired(bool ok, uint32_t now) {
    if (state_ == State::OFF) {
      return;
    }
    if (!ok) {
      // Counted in any open state: the radio may report the disconnect before
      // the failed pairing, and that must not grant extra guesses.
      failures_++;
    } else if (state_ == State::CONNECTED) {
      failures_ = 0;
      enter(State::READY, now);
    }
  }

  void onDisconnected(uint32_t now) {
    if (state_ == State::OFF) {
      return;
    }
    if (state_ == State::READY) {
      windowStart_ = now;  // a trusted phone may come back for a full window
    }
    enter(State::ADVERTISING, now);
  }

  void onActivity(uint32_t now) {
    if (state_ == State::READY) {
      since_ = now;
    }
  }

  Action poll(uint32_t now) const {
    if (state_ == State::OFF) {
      return Action::NONE;
    }
    if (failures_ >= limits_.maxPairingFailures) {
      return Action::CLOSE;
    }
    if (state_ == State::READY) {
      return timing::timedOut(since_, now, limits_.idleMs) ? Action::CLOSE
                                                           : Action::NONE;
    }
    // Measured from the button press, not from the last connection, so a
    // stranger reconnecting in a loop cannot hold the window open.
    if (timing::timedOut(windowStart_, now, limits_.advertiseMs)) {
      return Action::CLOSE;
    }
    if (state_ == State::CONNECTED &&
        timing::timedOut(since_, now, limits_.pairMs)) {
      return Action::DROP_PEER;
    }
    return Action::NONE;
  }

 private:
  void enter(State s, uint32_t now) {
    state_ = s;
    since_ = now;
  }

  SessionLimits limits_;
  State state_ = State::OFF;
  uint32_t since_ = 0;
  uint32_t windowStart_ = 0;
  uint8_t failures_ = 0;
};

// ----------------------------------------------------------- pairing code ---
// The base64 body of the first PEM block, without header lines or white space,
// so the device and Command Center hash the same bytes whatever line endings or
// trailing newlines their copy of the key has. Empty if there is no PEM block.
inline std::string pemBody(const char *pem, size_t length) {
  const std::string text(pem == nullptr ? "" : pem, pem == nullptr ? 0 : length);
  const size_t begin = text.find("-----BEGIN ");
  if (begin == std::string::npos) {
    return "";
  }
  const size_t start = text.find("-----", begin + 11);
  if (start == std::string::npos) {
    return "";
  }
  const size_t end = text.find("-----END ", start + 5);
  if (end == std::string::npos) {
    return "";
  }
  std::string body;
  body.reserve(end - start);
  for (size_t i = start + 5; i < end; i++) {
    const char c = text[i];
    if (c != '\n' && c != '\r' && c != ' ' && c != '\t') {
      body += c;
    }
  }
  return body;
}

// Six digits from the first 8 bytes of an HMAC-SHA256 digest, big-endian.
inline uint32_t codeFromDigest(const uint8_t *digest) {
  uint64_t value = 0;
  for (int i = 0; i < 8; i++) {
    value = (value << 8) | digest[i];
  }
  return static_cast<uint32_t>(value % 1000000ULL);
}

}  // namespace ble
}  // namespace hyphen

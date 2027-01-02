// answer_head.h — reads the head of a web server's answer, character by character (no
// Arduino, host-tested). It stops exactly before the first byte of the content.
//
// The HTTP library waits for its headers without an end when the connection breaks off in
// the middle of them. Here whoever brings the characters decides how long to wait.
#pragma once

#include <stdint.h>
#include <string.h>

namespace hyphen {
namespace ota {

class AnswerHead {
 public:
  // More than this is no answer of a server that we know.
  static const uint32_t MOST = 8192;

  // False when nothing more belongs to it, or when it makes no sense.
  bool take(char c) {
    if (!reading()) {
      return false;
    }
    if (++taken_ > MOST) {
      state_ = State::BROKEN;
    } else if (c == '\n') {
      line_[length_of_line_] = '\0';
      endOfLine();
      length_of_line_ = 0;
    } else if (c != '\r' && length_of_line_ < sizeof(line_) - 1) {
      line_[length_of_line_++] = c;  // what is longer than this isn't for us
    }
    return reading();
  }

  bool reading() const { return state_ == State::FIRST_LINE || state_ == State::HEADERS; }
  bool complete() const { return state_ == State::COMPLETE; }
  int status() const { return status_; }
  // Bytes that follow, 0 when the server didn't say it.
  uint32_t length() const { return length_; }
  // "Content-Range: bytes 1000-2278111/2278112"
  bool hasRange() const { return range_; }
  uint32_t from() const { return from_; }
  uint32_t total() const { return total_; }

 private:
  enum class State { FIRST_LINE, HEADERS, COMPLETE, BROKEN };
  State state_ = State::FIRST_LINE;
  char line_[96];
  size_t length_of_line_ = 0;
  uint32_t taken_ = 0;
  int status_ = 0;
  uint32_t length_ = 0;
  bool range_ = false;
  uint32_t from_ = 0;
  uint32_t total_ = 0;

  // Reads a number and moves behind it.
  static bool number(const char *&text, uint32_t &to) {
    uint64_t value = 0;
    const char *start = text;
    for (; *text >= '0' && *text <= '9'; text++) {
      value = value * 10 + (uint64_t)(*text - '0');
      if (value > UINT32_MAX) {
        return false;
      }
    }
    to = (uint32_t)value;
    return text != start;
  }

  // The value when the line is the header `name`, which has to be in small letters.
  const char *valueOf(const char *name) const {
    const char *c = line_;
    for (; *name != '\0'; c++, name++) {
      const char small = *c >= 'A' && *c <= 'Z' ? (char)(*c - 'A' + 'a') : *c;
      if (small != *name) {
        return nullptr;
      }
    }
    if (*c++ != ':') {
      return nullptr;
    }
    while (*c == ' ' || *c == '\t') {
      c++;
    }
    return c;
  }

  void endOfLine() {
    if (state_ == State::FIRST_LINE) {
      // "HTTP/1.1 206 Partial Content"
      const char *at = strchr(line_, ' ');
      uint32_t status = 0;
      const bool good = strncmp(line_, "HTTP/", 5) == 0 && at != nullptr && number(++at, status) &&
                        (*at == ' ' || *at == '\0') && status >= 100 && status <= 599;
      status_ = (int)status;
      state_ = good ? State::HEADERS : State::BROKEN;
      return;
    }
    if (length_of_line_ == 0) {
      if (status_ >= 200) {
        state_ = State::COMPLETE;
        return;
      }
      // "100 Continue" and the like: the real answer comes after it
      length_ = 0;
      range_ = false;
      state_ = State::FIRST_LINE;
      return;
    }
    if (const char *value = valueOf("content-length")) {
      if (!number(value, length_) || *value != '\0') {
        length_ = 0;
      }
    } else if (const char *range = valueOf("content-range")) {
      uint32_t last = 0;
      range_ = strncmp(range, "bytes ", 6) == 0 && number(range += 6, from_) && *range == '-' &&
               number(++range, last) && *range == '/' && number(++range, total_) && *range == '\0' &&
               from_ <= last && last < total_;
    }
  }
};

}  // namespace ota
}  // namespace hyphen

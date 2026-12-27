// offline_store.h — pure decisions for the SD store-and-forward queue
// (no Arduino, host-tested). PayloadStore does the I/O and asks these.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace hyphen {
namespace store {

enum class ReadOutcome {
  RECORD,      // got a line, try to send it
  DRAINED,     // reached the real end of the file, safe to truncate
  READ_ERROR,  // nothing came back but the file has more: keep the file
  WRONG_FILE,  // position lies beyond the end: a different card was inserted
};

// What does one line read tell us? An empty result used to mean "end of file"
// and truncated the queue, so a single failed SD read erased every unsent
// record. Only truncate when the position really is at the end.
//   lineLength  characters returned (without the newline)
//   before/after  read position before and after the attempt
//   fileSize    0 when the size could not be read
inline ReadOutcome classifyRead(size_t lineLength, uint64_t before,
                                uint64_t after, uint64_t fileSize) {
  if (lineLength > 0 || after > before) {
    return ReadOutcome::RECORD;
  }
  if (fileSize > 0 && before > fileSize) {
    return ReadOutcome::WRONG_FILE;  // start again from 0, never truncate
  }
  if (fileSize > 0 && before == fileSize) {
    return ReadOutcome::DRAINED;
  }
  return ReadOutcome::READ_ERROR;
}

// A stored line is "topic|payload". Returns the separator index, or -1 when the
// line is damaged (torn write, blank line).
inline int separatorIndex(const char *line) {
  if (line == nullptr) {
    return -1;
  }
  for (int i = 0; line[i] != '\0'; i++) {
    if (line[i] == '|') {
      return (i > 0 && line[i + 1] != '\0') ? i : -1;
    }
  }
  return -1;
}

}  // namespace store
}  // namespace hyphen

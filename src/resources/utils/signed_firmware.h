// signed_firmware.h — what a signed firmware file says about itself, and when a download
// is over (no Arduino, host-tested). The signature itself is checked in
// system/ota/firmware-signature.cpp.
//
// One line of text is signed, with a single space between its parts:
//
//   hyphen-firmware-1 hyphen-os 0.2.0 t-pcie-sim7600 2278112 <sha256> <sha256>
//   |                 |         |     |              |       |        the parts list for USB
//   |                 |         |     |              |       the file
//   |                 |         |     |              bytes
//   |                 |         |     the kind of board it was built for
//   |                 |         version
//   |                 name of the software
//   kind of text, so that the key can't be made to sign one thing and mean another
//
// tools/firmware/firmware.py writes it.
#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace hyphen {
namespace ota {

struct SignedFile {
  char software[24];
  char version[24];
  char board[32];
  uint32_t size;
  uint8_t sha256[32];
};

namespace detail {

// Copies the next part and moves on. False when it is empty or too long, or when the
// text doesn't go on exactly as `last` says.
inline bool part(const char *&text, char *to, size_t room, bool last) {
  const char *space = strchr(text, ' ');
  const size_t length = space != nullptr ? (size_t)(space - text) : strlen(text);
  if (length == 0 || length >= room || last != (space == nullptr)) {
    return false;
  }
  memcpy(to, text, length);
  to[length] = '\0';
  text += last ? length : length + 1;
  return true;
}

inline int digit(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

inline bool checksum(const char *hex, uint8_t *to) {
  for (int i = 0; i < 32; i++) {
    const int high = digit(hex[2 * i]);
    const int low = high < 0 ? -1 : digit(hex[2 * i + 1]);
    if (low < 0) {
      return false;
    }
    to[i] = (uint8_t)(high << 4 | low);
  }
  return hex[64] == '\0';
}

}  // namespace detail

inline bool readSignedFile(const char *text, SignedFile &file) {
  char kind[24], size[11], hash[65], parts[65];
  uint8_t ignored[32];
  if (text == nullptr ||
      !detail::part(text, kind, sizeof(kind), false) ||
      strcmp(kind, "hyphen-firmware-1") != 0 ||
      !detail::part(text, file.software, sizeof(file.software), false) ||
      !detail::part(text, file.version, sizeof(file.version), false) ||
      !detail::part(text, file.board, sizeof(file.board), false) ||
      !detail::part(text, size, sizeof(size), false) ||
      !detail::part(text, hash, sizeof(hash), false) ||
      !detail::part(text, parts, sizeof(parts), true) ||
      !detail::checksum(hash, file.sha256) ||
      !detail::checksum(parts, ignored)) {
    return false;
  }
  for (const char *c = size; *c != '\0'; c++) {
    if (*c < '0' || *c > '9') {
      return false;
    }
  }
  const unsigned long long bytes = strtoull(size, nullptr, 10);
  file.size = (uint32_t)bytes;
  return bytes > 0 && bytes <= UINT32_MAX;
}

// Why a board doesn't take a file, or nullptr when it does.
inline const char *refuseUnsigned(bool signedOnly) {
  return signedOnly ? "This firmware only takes signed files" : nullptr;
}

inline const char *refuseSigned(const SignedFile &file, const char *software,
                                const char *board, bool hasOwnSettings) {
  if (strcmp(file.software, software) != 0) {
    return "The file is for other software";
  }
  if (strcmp(file.board, board) != 0) {
    return "The file is for another kind of board";
  }
  // A firmware for all boards has no id, broker or WiFi inside.
  return hasOwnSettings ? nullptr : "The settings of this board are not saved yet";
}

enum class Download { READ, WAIT, COMPLETE, LOST, SILENT };

// `connected` has to be asked before `waiting`. A server may close the connection right
// after its last byte; what came before that is still waiting here.
inline Download nextStep(uint32_t received, uint32_t size, bool connected,
                         int waiting, uint32_t silentMs, uint32_t maxSilentMs) {
  if (received >= size) {
    return Download::COMPLETE;
  }
  if (waiting > 0) {
    return Download::READ;
  }
  if (!connected) {
    return Download::LOST;
  }
  return silentMs > maxSilentMs ? Download::SILENT : Download::WAIT;
}

}  // namespace ota
}  // namespace hyphen

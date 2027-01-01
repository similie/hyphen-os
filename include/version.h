#ifndef BUILD_VERSION
#define BUILD_VERSION "0.1.10"
#endif

// The kind of board that a finished firmware is built for: which chip, modem and pins.
// A board only takes signed files for its own kind.
#ifndef HYPHEN_BOARD
#define HYPHEN_BOARD "t-pcie-sim7600"
#endif

// A finished firmware is the same file for every board (platformio.firmware.ini). Once it
// is on a board, only signed files go on it over the air. Over USB everything does.
#ifdef HYPHEN_FINISHED_FIRMWARE
#define HYPHEN_SIGNED_ONLY true
#else
#define HYPHEN_SIGNED_ONLY false
#endif

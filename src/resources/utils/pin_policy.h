// pin_policy.h — which GPIOs a remotely configured sensor may use on the LILYGO
// T-PCIE (ESP32-WROVER). Pure and host-tested.
//
// Pin numbers arrive from the cloud ("relay:26") and are stored, so one typo
// could switch the modem or the watchdog off on every boot, at a site nobody
// can reach remotely any more.
#pragma once

namespace hyphen {
namespace pins {

// Never usable: driving or even reconfiguring these crashes the chip or cuts
// the modem, the watchdog or the memory. Refused when adding AND at boot.
inline bool isForbidden(int pin) {
  if (pin < 0 || pin > 39) {
    return true;
  }
  switch (pin) {
    case 6: case 7: case 8: case 9: case 10: case 11:  // flash
    case 16: case 17:                                  // PSRAM
    case 20: case 24: case 28: case 29: case 30: case 31:  // not present
    case 4: case 25: case 26: case 27:                 // modem power and UART
    case 32:                                           // external watchdog
      return true;
    default:
      return false;
  }
}

// In use by another part of the board: boot mode, serial console, SD card and its
// detect switch, I2C, SDI-12, status LED, Bluetooth button. Refused for NEW devices only, so a
// unit already running this way keeps doing so.
inline bool isShared(int pin) {
  switch (pin) {
    case 0:  // also what a mistyped, non-numeric pin turns into
    case 1: case 3:
    case 5: case 18: case 19: case 23: case 12:
    case 21: case 22:
    case 15:
    case 14:
    case 34:
      return true;
    default:
      return false;
  }
}

// GPIO 34-39 have no output driver.
inline bool canOutput(int pin) { return pin < 34; }

inline bool allowed(int pin, bool needsOutput, bool addingNew) {
  if (isForbidden(pin) || (needsOutput && !canOutput(pin))) {
    return false;
  }
  return !(addingNew && isShared(pin));
}

}  // namespace pins
}  // namespace hyphen

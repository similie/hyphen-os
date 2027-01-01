#ifndef FIRMWARE_SIGNATURE_H
#define FIRMWARE_SIGNATURE_H

#include <Arduino.h>

// True when one of the keys in firmware-keys.h signed exactly this text.
bool isSignedFirmware(const String &text, const String &signatureBase64);

#endif

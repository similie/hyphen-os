#pragma once
#include <Arduino.h>
#include <mbedtls/pk.h>
#include <mbedtls/md.h>
#include <mbedtls/base64.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/sha256.h>
#include <mbedtls/error.h>

// The public certificates that web servers are checked against, inside the firmware
#ifdef HYPHEN_FINISHED_FIRMWARE
// built from what is in the repository, without src/certs
extern const uint8_t _binary_src_certs_isrgrootx1_pem_start[] asm("_binary_data_isrgrootx1_pem_start");
extern const uint8_t _binary_src_certs_isrgrootx1_pem_end[] asm("_binary_data_isrgrootx1_pem_end");
#else
extern const uint8_t _binary_src_certs_isrgrootx1_pem_start[] asm("_binary_src_certs_isrgrootx1_pem_start");
extern const uint8_t _binary_src_certs_isrgrootx1_pem_end[] asm("_binary_src_certs_isrgrootx1_pem_end");
#endif
class DeviceSecurity
{
public:
    // Signs a message using the private key of this board (PEM).
    static String makePayloadId(const String &deviceId);
    // Output is base64 signature.
    static bool signToBase64(const String &message, String &outSigB64);
    static const char *getCaCertificate();
    // Helper: SHA256(message) then sign.
    static bool signSha256ToBase64(const String &message, String &outSigB64);
    // Digest behind the Bluetooth pairing code. Command Center holds the same device
    // key, so it can work out the code too. Defined in docs/bluetooth.md.
    static bool bluetoothCodeDigest(const String &deviceId, const uint8_t *nonce, size_t nonceLen, uint8_t out[32]);
};
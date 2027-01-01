#include "system/firmware-signature.h"
#include "system/firmware-keys.h"
#include <mbedtls/base64.h>
#include <mbedtls/ecp.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>

#ifdef HYPHEN_FINISHED_FIRMWARE
static_assert(FIRMWARE_KEYS[0] != nullptr,
              "A finished firmware needs at least one key in firmware-keys.h, or it could never be updated over the air.");
#endif

static bool signedWith(const char *pem, const uint8_t *hash, const uint8_t *signature, size_t length)
{
    mbedtls_pk_context key;
    mbedtls_pk_init(&key);
    // the 0 at the end counts too
    const bool good = mbedtls_pk_parse_public_key(&key, (const unsigned char *)pem, strlen(pem) + 1) == 0 &&
                      mbedtls_pk_can_do(&key, MBEDTLS_PK_ECDSA) &&
                      mbedtls_pk_ec(key)->grp.id == MBEDTLS_ECP_DP_SECP256R1 &&
                      mbedtls_pk_verify(&key, MBEDTLS_MD_SHA256, hash, 32, signature, length) == 0;
    mbedtls_pk_free(&key);
    return good;
}

bool isSignedFirmware(const String &text, const String &signatureBase64)
{
    uint8_t hash[32];
    uint8_t signature[80]; // 72 bytes at most for this kind of key
    size_t length = 0;
    if (mbedtls_sha256_ret((const unsigned char *)text.c_str(), text.length(), hash, 0) != 0 ||
        mbedtls_base64_decode(signature, sizeof(signature), &length,
                              (const unsigned char *)signatureBase64.c_str(), signatureBase64.length()) != 0)
    {
        return false;
    }
    for (const char *const *pem = FIRMWARE_KEYS; *pem != nullptr; pem++)
    {
        if (signedWith(*pem, hash, signature, length))
        {
            return true;
        }
    }
    return false;
}

#include "system/firmware-writer.h"
#include "resources/utils/utils.h"
#include <Update.h>

static const char *const LOG_TAG = "FirmwareWriter";

FirmwareWriter::FirmwareWriter(const hyphen::ota::SignedFile *file) : signedFile(file)
{
    mbedtls_sha256_init(&sha);
}

FirmwareWriter::~FirmwareWriter()
{
    leave();
    mbedtls_sha256_free(&sha);
}

void FirmwareWriter::leave()
{
    if (Update.isRunning())
    {
        Update.abort();
    }
    total = 0;
    written = 0;
}

FirmwareWriter::Problem FirmwareWriter::begin(uint32_t size)
{
    leave();
    if (size == 0)
    {
        return {411, "Content Length Required"};
    }
    if (signedFile != nullptr && size != signedFile->size)
    {
        return {403, "The file has another size than the signed one"};
    }
    if (!Update.begin(size))
    {
        return {507, "Insufficient Storage"};
    }
    mbedtls_sha256_starts_ret(&sha, 0);
    total = size;
    return {};
}

FirmwareWriter::Problem FirmwareWriter::write(const uint8_t *data, size_t length)
{
    // Update takes no more than it was told
    if (Update.write(const_cast<uint8_t *>(data), length) != length)
    {
        Utils::log(LOG_TAG, Update.errorString());
        return {500, "Writing the file failed"};
    }
    mbedtls_sha256_update_ret(&sha, data, length);
    written += length;
    return {};
}

FirmwareWriter::Problem FirmwareWriter::finish()
{
    if (!complete())
    {
        return {500, "The file is not complete"};
    }
    uint8_t hash[32];
    mbedtls_sha256_finish_ret(&sha, hash);
    if (signedFile != nullptr && memcmp(hash, signedFile->sha256, sizeof(hash)) != 0)
    {
        return {500, "The file is not the signed one"};
    }
    if (!Update.end()) // it reads the whole file again and checks it
    {
        Utils::log(LOG_TAG, Update.errorString());
        return {500, "Update Failed"};
    }
    return {};
}

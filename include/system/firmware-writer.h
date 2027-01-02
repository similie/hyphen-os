#pragma once
#include <Arduino.h>
#include <mbedtls/sha256.h>
#include "resources/utils/signed_firmware.h"

// Puts a new firmware into the free slot, piece by piece and in order. It doesn't care where
// the pieces come from or how long the next one takes. The firmware that runs is never
// touched, and until finish() the chip can't start the new one.
class FirmwareWriter
{
public:
    // `file` is what was signed, or nullptr for a build of this board's own. It has to stay
    // where it is as long as this is used.
    explicit FirmwareWriter(const hyphen::ota::SignedFile *file);
    ~FirmwareWriter();
    FirmwareWriter(const FirmwareWriter &) = delete;
    FirmwareWriter &operator=(const FirmwareWriter &) = delete;

    struct Problem
    {
        int code;
        const char *text;
        Problem(int code = 0, const char *text = nullptr) : code(code), text(text) {}
        explicit operator bool() const { return text != nullptr; }
    };

    // From the first byte on, also when there was something before.
    Problem begin(uint32_t size);
    // What is there can't be used.
    void forget() { leave(); }
    Problem write(const uint8_t *data, size_t length);
    // Checks the whole file. Afterwards the chip starts it next, unless there is a problem.
    Problem finish();

    uint32_t size() const { return total; }
    uint32_t received() const { return written; }
    bool complete() const { return total > 0 && written == total; }
    int percent() const { return total > 0 ? (int)((uint64_t)written * 100 / total) : 0; }

private:
    const hyphen::ota::SignedFile *const signedFile;
    mbedtls_sha256_context sha;
    uint32_t total = 0;
    uint32_t written = 0;
    void leave();
};

#ifndef OTA_UPDATE_H
#define OTA_UPDATE_H

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoHttpClient.h>
#include <mbedtls/pk.h>
#include <mbedtls/base64.h>
#include <mbedtls/x509_crt.h>
#include "resources/utils/utils.h"
#include "Hyphen.h"
#include "system/device-security.h"
#include "system/firmware-writer.h"
#include "resources/utils/ota_policy.h"
#include "resources/utils/signed_firmware.h"
#include <freertos/semphr.h>
#include <functional>
#include <vector>
/**
 * @brief NEEDS TESTING. This class is used to update the firmware of the device
 *
 *
 *
 */
#define BUILD_ID_MAX_LEN 64

// An update that hangs for this long restarts the board. Waiting for the connection to
// come back is no hanging.
#ifndef HYPHEN_OTA_NO_PROGRESS_MS
#define HYPHEN_OTA_NO_PROGRESS_MS 300000UL // 5 min
#endif
// Give up on an update that takes this long altogether.
#ifndef HYPHEN_OTA_TOTAL_MS
#define HYPHEN_OTA_TOTAL_MS 3600000UL // 1 h
#endif
// A new image that has not reached the server by then is rolled back.
#ifndef HYPHEN_OTA_TRIAL_MS
#define HYPHEN_OTA_TRIAL_MS 3600000UL // 1 h
#endif
// extern const uint8_t _binary_src_certs_isrgrootx1_pem_start[] asm("_binary_src_certs_isrgrootx1_pem_start");
// extern const uint8_t _binary_src_certs_isrgrootx1_pem_end[] asm("_binary_src_certs_isrgrootx1_pem_end");
class OTACrypto
{
public:
    // What is inside {"payload" or "encrypted": "...", "signature": "..."} when it comes from
    // our server. The answer is what is wrong with it, or nullptr.
    const char *open(const String &message, String &payload)
    {
        JsonDocument outer;
        if (deserializeJson(outer, message))
        {
            return "Outer JSON parse failed";
        }
        if (outer["encrypted"].is<const char *>())
        {
            if (!decryptPayload(outer["encrypted"].as<String>(), payload))
            {
                return "Decryption failed";
            }
        }
        else if (outer["payload"].is<const char *>())
        {
            payload = outer["payload"].as<String>();
        }
        else
        {
            return "Missing payload/encrypted";
        }
        return verifySignature(payload, outer["signature"].as<String>()) ? nullptr : "Invalid signature";
    }

    // Verify signature: payloadJson is the JSON string you received, signatureBase64 is the base64 signature
    bool verifySignature(const String &payloadJson, const String &signatureBase64)
    {
        int ret;
        mbedtls_x509_crt cert;
        mbedtls_x509_crt_init(&cert);

        size_t certLength = 0;
        const char *pem = hyphen::own::Settings::get().text("cert", &certLength);
        // the 0 at the end counts too
        ret = mbedtls_x509_crt_parse(&cert, (const unsigned char *)pem, certLength + 1);
        if (ret != 0)
        {
            Serial.printf("❌ x509_crt_parse failed: -0x%04x\n", -ret);
            mbedtls_x509_crt_free(&cert);
            return false;
        }

        // Hash the payload
        unsigned char hash[32];
        ret = mbedtls_sha256_ret((const unsigned char *)payloadJson.c_str(),
                                 payloadJson.length(), hash, 0);
        if (ret != 0)
        {
            Serial.printf("❌ sha256_ret failed: -0x%04x\n", -ret);
            mbedtls_x509_crt_free(&cert);
            return false;
        }

        // Decode signature
        unsigned char sig_buf[512];
        size_t sig_len = 0;
        ret = mbedtls_base64_decode(sig_buf, sizeof(sig_buf), &sig_len,
                                    (const unsigned char *)signatureBase64.c_str(),
                                    signatureBase64.length());
        if (ret != 0)
        {
            Serial.printf("❌ base64_decode failed: -0x%04x\n", -ret);
            mbedtls_x509_crt_free(&cert);
            return false;
        }

        // Verify signature using public key inside the cert
        ret = mbedtls_pk_verify(&cert.pk, MBEDTLS_MD_SHA256,
                                hash, sizeof(hash),
                                sig_buf, sig_len);
        mbedtls_x509_crt_free(&cert);

        if (ret != 0)
        {
            Serial.printf("❌ signature verify failed: -0x%04x\n", -ret);
            return false;
        }

        return true;
    }

    // Decrypt payload: encryptedBase64 is the base64-encoded encrypted payload
    // This assumes you encrypted with the device's public key and here you decrypt with its private key.
    // If you are *not* encrypting the payload, you can skip using this function.
    bool decryptPayload(const String &encryptedBase64, String &outPayload)
    {
        int ret;
        mbedtls_pk_context pk;
        mbedtls_pk_init(&pk);

        size_t keyLength = 0;
        const char *pem = hyphen::own::Settings::get().text("key", &keyLength);
        ret = mbedtls_pk_parse_key(&pk, (const unsigned char *)pem, keyLength + 1, NULL, 0);
        if (ret != 0)
        {
            char buf[128];
            mbedtls_strerror(ret, buf, sizeof(buf));
            Serial.printf("❌ pk_parse_key failed: %s\n", buf);
            mbedtls_pk_free(&pk);
            return false;
        }

        // Decode the base64-encoded encrypted data
        size_t enc_len = 0;
        size_t max_buf = 512; // adjust if needed
        unsigned char enc_buf[512];
        ret = mbedtls_base64_decode(enc_buf, max_buf, &enc_len,
                                    (const unsigned char *)encryptedBase64.c_str(), encryptedBase64.length());
        if (ret != 0)
        {
            char buf[128];
            mbedtls_strerror(ret, buf, sizeof(buf));
            Serial.printf("❌ base64_decode (encrypted) failed: %s\n", buf);
            mbedtls_pk_free(&pk);
            return false;
        }

        // Prepare output buffer for decrypted
        unsigned char dec_buf[512];
        size_t dec_len = 0;

        // RSA decryption: using pk context
        ret = mbedtls_pk_decrypt(&pk, enc_buf, enc_len,
                                 dec_buf, &dec_len, sizeof(dec_buf),
                                 NULL, NULL);
        if (ret != 0)
        {
            char buf[128];
            mbedtls_strerror(ret, buf, sizeof(buf));
            Serial.printf("❌ pk_decrypt failed: %s\n", buf);
            mbedtls_pk_free(&pk);
            return false;
        }

        // Convert decrypted bytes into String
        outPayload = String((char *)dec_buf, dec_len);

        mbedtls_pk_free(&pk);
        return true;
    }
};

class OTAUpdate
{
public:
    // The main loop and the update's task take turns. Some sensors answer with timed pulses,
    // and the chip misses some of them while it writes to its flash or is busy decrypting.
    // Whoever has the turn has the modem as well, so neither waits long for the other.
    class Turn
    {
    public:
        explicit Turn(uint32_t waitMs = portMAX_DELAY)
            : got(xSemaphoreTake(mutex(), waitMs == portMAX_DELAY ? portMAX_DELAY : pdMS_TO_TICKS(waitMs)) == pdTRUE) {}
        ~Turn()
        {
            if (got)
                xSemaphoreGive(mutex());
        }
        Turn(const Turn &) = delete;
        Turn &operator=(const Turn &) = delete;
        explicit operator bool() const { return got; }

    private:
        const bool got;
        static SemaphoreHandle_t mutex()
        {
            static SemaphoreHandle_t m = xSemaphoreCreateMutex();
            return m;
        }
    };

    OTAUpdate();
    void setup();
    void loop();
    Ticker tick;
    // Also for devices that would use the same connection as the download.
    static bool updating() { return otaRunning; }
    // The connection broke off, and the update will try again. It uses nothing meanwhile.
    bool waiting() const { return otaRunning && otaWaiting; }
    bool isAllowedHost(const char *host);
    // True when a running update hangs. The main loop then restarts the device;
    // the old image is still the active one.
    bool stalled();
    // Running a new image that has not reached the server yet. Every restart now
    // returns to the previous image, so optional ones have to wait.
    bool trialRunning() const { return onTrial; }
    // The main loop's part while an update runs, instead of loop().
    void whileUpdating() { sendMessages(); }

private:
    // What the server orders. `isSigned` is for a finished firmware: the order then says
    // which file it is, signed with one of the keys in firmware-keys.h.
    struct Order
    {
        String host;
        String url;
        String token;
        String build;
        uint16_t port = 80;
        bool isSigned = false;
        hyphen::ota::SignedFile file = {};
    };
    // The update runs in a task of its own, with a connection of its own. The one to the
    // server belongs to the main loop, so the task hands its messages to it.
    std::vector<String> messages;
    SemaphoreHandle_t messagesLock;
    void say(const String &message);
    void sayLatest(const char *status, const String &more);
    void sayProgress(int percent);
    void sayWaiting(int percent, const char *why);
    void sayFailed(int code, const char *error);
    bool sendMessages();
    bool waitFor(std::function<bool()> done, uint32_t timeoutMs);
    bool readOrder(Order &order);
    bool checkFile(JsonDocument &doc, Order &order);
    enum class Fetched
    {
        ALL,
        BROKE_OFF, // it can go on later
        FAILED,
    };
    // One update, over as many connections as it needs
    struct Job
    {
        const Order &order;
        FirmwareWriter file;
        FirmwareWriter::Problem problem; // the last one
        uint32_t arrived = 0;            // bytes over the last connection
        uint8_t startedOver = 0;         // from the first byte, though there was something
        explicit Job(const Order &order) : order(order), file(order.isSigned ? &order.file : nullptr) {}
    };
    void download(const Order &order);
    bool getAll(Job &job);
    Fetched fetch(Job &job);
    bool ask(Client &client, const Order &order, uint32_t from, hyphen::ota::AnswerHead &head);
    Fetched receive(Client &client, Job &job);
    bool waitForConnection(uint32_t atLeastMs);
    bool tookTooLong() const { return millis() - otaStartedMs >= HYPHEN_OTA_TOTAL_MS; }
    void finish(const Order &order);
    static volatile bool otaRunning;
    volatile bool otaWaiting = false;
    volatile uint32_t otaStartedMs = 0;
    volatile uint32_t otaProgressMs = 0;
    bool trialChecked = false; // image state read since boot
    bool onTrial = false;      // running a new image that is not confirmed yet
    void judgeNewImage();
    bool settingsSaved = false; // tried once since boot
    void saveSettings();
    void reportLastUpdate();
    // Where a build was written. Carries the build ID as well, because an older
    // release in between leaves this record behind when it updates.
    struct WrittenBuild
    {
        char build[BUILD_ID_MAX_LEN];
        uint32_t address;
    };
    const char *PARTITION_KEY = "last_build_part"; // NVS keys: 15 characters max
    uint8_t failedStarts = 0;
    const uint8_t MAX_FAILED_STARTS = 5;
    void startOtaTask();
    const char *PERSISTENCE_KEY = "last_build_id";
    String UTILS_LOG_TAG = "OTAUpdate";
    bool persistenceInitialized = false;
    OTACrypto crypto;
    String receivedPayload = "";
    // String getCaCertificate(bool);
    // const char *getCaCertificate();
    volatile bool updateReady = false;
    void parseDetailsAndSendUpdate();
    static void runUpdateCallback(OTAUpdate *);
    // SecureClient sslClient
    const String mqttTopic = String(hyphen::own::text("topics")) + "Config/OTA/" + Hyphen.deviceID();
    const String ackTopic = String(hyphen::own::text("topics")) + "Config/OTA/ack/" + Hyphen.deviceID();
    int onUpdateMessage(String);
    Client &getClient(uint16_t);
    unsigned long lastAttempt = 0;
    const unsigned long retryInterval = 30000; // 30s safety delay
};

#endif
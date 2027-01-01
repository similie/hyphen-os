#include "system/ota.h"
#include "resources/utils/ota_policy.h"
#include "system/firmware-signature.h"
#include "version.h"
#include <esp_ota_ops.h>

static const char *const SOFTWARE = "hyphen-os";

// How long the main loop may take to let go of the connection: sending a reading and
// waiting for its receipt takes 20 s at most, and the modem can be slow on top of it.
static const uint32_t LINE_WAIT_MS = 60000;
static const uint32_t SEND_WAIT_MS = 5000;
static const uint32_t SILENT_MS = 30000;
static const size_t MAX_MESSAGES = 8;

OTAUpdate::OTAUpdate()
{
    messagesLock = xSemaphoreCreateMutex();
}

void OTAUpdate::setup()
{
    Hyphen.function("otaUpdate", &OTAUpdate::onUpdateMessage, this);
}

// See ota_policy.h. The core would normally approve every image at boot;
// verifyRollbackLater() in main.cpp hands the decision to us.
void OTAUpdate::judgeNewImage()
{
    if (!trialChecked)
    {
        trialChecked = true;
        esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
        onTrial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
                  state == ESP_OTA_IMG_PENDING_VERIFY;
        if (onTrial)
        {
            Utils::log(UTILS_LOG_TAG, "New firmware on trial until it reaches the server");
        }
    }

    switch (hyphen::ota::judge(onTrial, onTrial && Hyphen.ready(), millis(), HYPHEN_OTA_TRIAL_MS))
    {
    case hyphen::ota::Trial::CONFIRM:
        esp_ota_mark_app_valid_cancel_rollback();
        onTrial = false;
        Utils::log(UTILS_LOG_TAG, "New firmware reached the server and is now permanent");
        break;
    case hyphen::ota::Trial::ROLL_BACK:
        Utils::log(UTILS_LOG_TAG, "New firmware never got online, returning to the previous one");
        onTrial = false;                                 // only reached if the call below fails
        esp_ota_mark_app_invalid_rollback_and_reboot(); // does not return on success
        break;
    case hyphen::ota::Trial::NOTHING:
        break;
    }
}

// The values of this board are kept outside the firmware as well, so that a firmware for
// all boards can take over. A new image has to prove itself first: the one it would be
// rolled back to may depend on what is there.
void OTAUpdate::saveSettings()
{
    if (settingsSaved || !trialChecked || onTrial)
    {
        return;
    }
    settingsSaved = true;
    hyphen::own::Settings::get().keep();
}

// After an update the first connection reports how it went. The build ID alone
// can't tell: after a rollback the OLD firmware finds it and used to report
// "complete". So the partition that was written is stored as well.
void OTAUpdate::reportLastUpdate()
{
    char buildBuffer[BUILD_ID_MAX_LEN] = {0};
    if (!Persist.get(PERSISTENCE_KEY, buildBuffer) || buildBuffer[0] == '\0')
    {
        return;
    }
    WrittenBuild written = {};
    const esp_partition_t *running = esp_ota_get_running_partition();
    const bool rolledBack = Persist.get(PARTITION_KEY, written) && running != nullptr &&
                            strncmp(written.build, buildBuffer, BUILD_ID_MAX_LEN) == 0 &&
                            written.address != running->address;
    Utils::log(UTILS_LOG_TAG, StringFormat("🔄 Last build ID: %s%s\n", buildBuffer, rolledBack ? " was rolled back" : " applied"));
    if (rolledBack)
    {
        Hyphen.publish(ackTopic, "{\"status\":\"failed\",\"code\":500,\"error\":\"Rolled back\",\"build\":\"" + String(buildBuffer) + "\"}");
    }
    else
    {
        Hyphen.publish(ackTopic, "{\"status\":\"complete\",\"build\":\"" + String(buildBuffer) + "\"}");
    }
    char empty[BUILD_ID_MAX_LEN] = {0};
    Persist.put(PERSISTENCE_KEY, empty);
}

bool OTAUpdate::stalled()
{
    return otaRunning && hyphen::ota::stalled(otaStartedMs, otaProgressMs, millis(),
                                              HYPHEN_OTA_NO_PROGRESS_MS, HYPHEN_OTA_TOTAL_MS);
}

void OTAUpdate::loop()
{
    judgeNewImage();
    saveSettings();

    sendMessages();
    if (!persistenceInitialized && Hyphen.ready())
    {
        persistenceInitialized = true;
        reportLastUpdate();
    }
    if (!updateReady)
        return;

    // avoid hammering in case of repeat failures
    if (millis() - lastAttempt < retryInterval)
        return;
    // Bluetooth leaves too little memory for the update task, so it goes first.
    if (Blue.isOpen())
    {
        Blue.close();
        return;
    }
    lastAttempt = millis();
    startOtaTask();
}

int OTAUpdate::onUpdateMessage(String payload)
{
    receivedPayload = payload;
    tick.once(3, &OTAUpdate::runUpdateCallback, this); // short delay
    return 1;
}

void OTAUpdate::runUpdateCallback(OTAUpdate *instance)
{
    instance->updateReady = true;
}

// String OTAUpdate::getCaCertificate(bool v)
// {
//     size_t ca_len = _binary_src_certs_isrgrootx1_pem_end - _binary_src_certs_isrgrootx1_pem_start;
//     String caContent((const char *)_binary_src_certs_isrgrootx1_pem_start, ca_len);
//     return caContent;
// }

// // ota.cpp
// const char *OTAUpdate::getCaCertificate()
// {
//     static char *s_ca = nullptr;
//     if (!s_ca)
//     {
//         size_t ca_len = _binary_src_certs_isrgrootx1_pem_end - _binary_src_certs_isrgrootx1_pem_start;
//         s_ca = (char *)malloc(ca_len + 1);
//         memcpy(s_ca, _binary_src_certs_isrgrootx1_pem_start, ca_len);
//         s_ca[ca_len] = '\0'; // ensure PEM is NUL-terminated
//     }
//     return s_ca;
// }

Client &OTAUpdate::getClient(uint16_t port)
{
    if (port == 443)
    {
        SecureClient &c = Hyphen.hyConnect().newSecureClient();
        c.setCACert(DeviceSecurity::getCaCertificate());
        return c;
    }
    return Hyphen.hyConnect().newClient();
}

//////////////////////////////
/// Talking to the server
//////////////////////////////
void OTAUpdate::say(const String &message)
{
    xSemaphoreTake(messagesLock, portMAX_DELAY);
    if (messages.size() >= MAX_MESSAGES)
    {
        messages.erase(messages.begin());
    }
    messages.push_back(message);
    xSemaphoreGive(messagesLock);
}

// Only the newest one matters.
void OTAUpdate::sayProgress(int percent)
{
    static const char *const START = "{\"status\":\"progress\"";
    xSemaphoreTake(messagesLock, portMAX_DELAY);
    if (!messages.empty() && messages.back().startsWith(START))
    {
        messages.pop_back();
    }
    xSemaphoreGive(messagesLock);
    say(String(START) + ", \"progress\":" + String(percent) + "}");
}

void OTAUpdate::sayFailed(int code, const char *error)
{
    Utils::log(UTILS_LOG_TAG, StringFormat("❌ Update failed: %s", error));
    say("{\"status\":\"failed\",\"code\":" + String(code) + ",\"error\":\"" + error + "\"}");
}

// For the main loop only. True when nothing is left.
bool OTAUpdate::sendMessages()
{
    for (;;)
    {
        xSemaphoreTake(messagesLock, portMAX_DELAY);
        const bool any = !messages.empty();
        const String message = any ? messages.front() : String();
        xSemaphoreGive(messagesLock);
        if (!any)
        {
            return true;
        }
        if (!Hyphen.connected())
        {
            return false; // they wait
        }
        Hyphen.publish(ackTopic, message);
        xSemaphoreTake(messagesLock, portMAX_DELAY);
        if (!messages.empty() && messages.front() == message)
        {
            messages.erase(messages.begin());
        }
        xSemaphoreGive(messagesLock);
    }
}

void OTAUpdate::whileUpdating()
{
    if (line == Line::UPDATE)
    {
        return;
    }
    const bool sent = sendMessages();
    if (line == Line::ASKED_FOR && (sent || !Hyphen.connected()))
    {
        line = Line::UPDATE;
    }
}

bool OTAUpdate::waitFor(std::function<bool()> done, uint32_t timeoutMs)
{
    const uint32_t started = millis();
    while (!done())
    {
        if (millis() - started >= timeoutMs)
        {
            return false;
        }
        coreDelay(10);
    }
    return true;
}

bool OTAUpdate::takeLine()
{
    line = Line::ASKED_FOR;
    if (waitFor([this]()
                { return line == Line::UPDATE; },
                LINE_WAIT_MS))
    {
        return true;
    }
    line = Line::MAIN_LOOP;
    return false;
}

//////////////////////////////
/// The order
//////////////////////////////
void OTAUpdate::parseDetailsAndSendUpdate()
{
    updateReady = false;
    Order order;
    const bool good = readOrder(order);
    receivedPayload = ""; // it holds the key for the download
    if (good)
    {
        download(order);
    }
}

bool OTAUpdate::readOrder(Order &order)
{
    // 1) Outer JSON: contains signature + payload/encrypted
    JsonDocument outerDoc;
    if (deserializeJson(outerDoc, receivedPayload))
    {
        sayFailed(500, "Outer JSON parse failed");
        return false;
    }
    const String signature = outerDoc["signature"].as<String>();
    String payloadJson = "";
    if (outerDoc["encrypted"].is<const char *>())
    {
        if (!crypto.decryptPayload(outerDoc["encrypted"].as<String>(), payloadJson))
        {
            sayFailed(500, "Decryption failed");
            return false;
        }
    }
    else if (outerDoc["payload"].is<const char *>())
    {
        payloadJson = outerDoc["payload"].as<String>();
    }
    else
    {
        sayFailed(500, "Missing payload/encrypted");
        return false;
    }

    // 2) Is the order from our server?
    if (!crypto.verifySignature(payloadJson, signature))
    {
        sayFailed(500, "Invalid signature");
        return false;
    }

    // 3) Parse inner payload
    JsonDocument doc;
    if (deserializeJson(doc, payloadJson))
    {
        sayFailed(500, "Inner JSON parse failed");
        return false;
    }
    order.host = doc["host"] | "";
    order.url = doc["url"] | "";
    order.token = doc["token"] | "";
    order.build = doc["build"] | "";
    order.port = uint16_t(doc["port"] | 80U);

    // 4) Validate fields
    if (order.host.isEmpty() || order.url.isEmpty())
    {
        sayFailed(500, "Missing host or url");
        return false;
    }
    if (!isAllowedHost(order.host.c_str()))
    {
        sayFailed(500, "Host not allowed");
        return false;
    }
    if (String(doc["device"] | "") != Hyphen.deviceID())
    {
        sayFailed(500, "DeviceId mismatch");
        return false;
    }

    // 5) Is it a file we take?
    if (!checkFile(doc, order))
    {
        return false;
    }
    // Optionally: check timestamp freshness and nonce uniqueness here
    Utils::log(UTILS_LOG_TAG, StringFormat("OTA from %s:%u %s (build %s)%s%s\n", order.host.c_str(), order.port,
                                           order.url.c_str(), order.build.c_str(),
                                           order.isSigned ? " signed, version " : "",
                                           order.isSigned ? order.file.version : ""));
    return true;
}

// Before anything is downloaded. Whoever has our server can send an order, but can't sign
// a firmware.
bool OTAUpdate::checkFile(JsonDocument &doc, Order &order)
{
    const char *refused = nullptr;
    const String text = doc["file"] | "";
    if (text.isEmpty())
    {
        refused = hyphen::ota::refuseUnsigned(HYPHEN_SIGNED_ONLY);
    }
    else if (!isSignedFirmware(text, doc["fileSignature"] | ""))
    {
        refused = "The signature of the file is wrong";
    }
    else if (!hyphen::ota::readSignedFile(text.c_str(), order.file))
    {
        refused = "The signed text can't be read";
    }
    else
    {
        refused = hyphen::ota::refuseSigned(order.file, SOFTWARE, HYPHEN_BOARD,
                                            hyphen::own::Settings::get().kept());
        order.isSigned = true;
    }
    if (refused != nullptr)
    {
        sayFailed(403, refused);
    }
    return refused == nullptr;
}

//////////////////////////////
/// The download
//////////////////////////////
void OTAUpdate::download(const Order &order)
{
    say("{\"status\":\"started\"}");
    otaStartedMs = millis();
    otaProgressMs = otaStartedMs;
    line = Line::MAIN_LOOP;
    otaRunning = true;

    // Over WiFi the main loop goes on talking to the server. The modem has to choose.
    const bool keepsConnection = maintainConnection();
    if (!keepsConnection)
    {
        if (!takeLine())
        {
            sayFailed(503, "The connection is busy");
            otaRunning = false;
            return;
        }
        Hyphen.hyConnect().pause();
    }

    Client &client = getClient(order.port);
    HttpClient http(client, order.host, order.port);
    Serial.println("Connecting to firmware host...");
    http.beginRequest();
    http.get(order.url);
    if (!order.token.isEmpty())
    {
        http.sendHeader("Authentication", "Bearer " + order.token);
    }
    http.sendHeader("Accept", "application/octet-stream");
    http.endRequest();

    int code = 500;
    const char *error = nullptr;
    const int status = http.responseStatusCode();
    const long size = status == 200 ? http.contentLength() : 0;
    if (status != 200)
    {
        Utils::log(UTILS_LOG_TAG, StringFormat("OTA HTTP %d", status));
        code = 404;
        error = "Host Not found";
    }
    else if (size <= 0)
    {
        code = 411;
        error = "Content Length Required";
    }
    else if (order.isSigned && (uint32_t)size != order.file.size)
    {
        code = 403;
        error = "The file has another size than the signed one";
    }
    else if (!Update.begin(size))
    {
        code = 507;
        error = "Insufficient Storage";
    }
    else
    {
        error = receive(client, size, order);
    }
    http.stop();
    if (client.connected())
    {
        client.stop();
    }
    if (error == nullptr)
    {
        return finish(order);
    }

    if (Update.isRunning())
    {
        Update.abort();
    }
    if (!keepsConnection)
    {
        Hyphen.hyConnect().resume();
        line = Line::MAIN_LOOP;
    }
    sayFailed(code, error);
    otaRunning = false;
}

// Writes the file into the free slot while it arrives. Returns what went wrong, or nullptr
// when the new firmware is complete, is the right one and will be started next.
const char *OTAUpdate::receive(Client &client, uint32_t size, const Order &order)
{
    using hyphen::ota::Download;
    Utils::log(UTILS_LOG_TAG, StringFormat("⬇️ Starting OTA (%u bytes)\n", (unsigned)size));
    const size_t BUFF_SIZE = 2920;
    uint8_t buff[BUFF_SIZE];
    uint32_t received = 0;
    uint32_t lastProgress = 0;
    uint32_t lastRead = millis();
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts_ret(&sha, 0);

    Download next;
    do
    {
        // An update that makes progress keeps the board alive. One that hangs stops
        // here, and if even that fails the hardware watchdog resets the board.
        Watchdog.heartbeat();
        const bool connected = client.connected();
        const int waiting = client.available();
        next = hyphen::ota::nextStep(received, size, connected, waiting, millis() - lastRead, SILENT_MS);
        if (next == Download::WAIT)
        {
            coreDelay(1);
            continue;
        }
        if (next != Download::READ)
        {
            break;
        }
        const size_t want = std::min({(size_t)waiting, BUFF_SIZE, (size_t)(size - received)});
        const size_t length = client.readBytes(buff, want);
        if (length == 0)
        {
            coreDelay(1);
            continue;
        }
        if (Update.write(buff, length) != length)
        {
            break; // Update knows what was wrong, see below
        }
        mbedtls_sha256_update_ret(&sha, buff, length);
        received += length;
        lastRead = millis();
        otaProgressMs = lastRead;
        if (received - lastProgress >= (64 * 1024))
        {
            lastProgress = received;
            Utils::log(UTILS_LOG_TAG, StringFormat("… %u/%u bytes\n", (unsigned)received, (unsigned)size));
            if (line == Line::MAIN_LOOP)
            {
                sayProgress((uint64_t)received * 100 / size);
            }
        }
    } while (true);

    uint8_t hash[32];
    mbedtls_sha256_finish_ret(&sha, hash);
    mbedtls_sha256_free(&sha);
    Utils::log(UTILS_LOG_TAG, StringFormat("⬇️ OTA download over, %u/%u bytes", (unsigned)received, (unsigned)size));
    if (next == Download::LOST)
    {
        return "The connection was lost during the download";
    }
    if (next == Download::SILENT)
    {
        return "No data for 30 seconds";
    }
    if (Update.hasError())
    {
        Utils::log(UTILS_LOG_TAG, Update.errorString());
        return "Writing the file failed";
    }
    // Until Update.end() the chip can't start the new file.
    if (order.isSigned && memcmp(hash, order.file.sha256, sizeof(hash)) != 0)
    {
        return "The file is not the signed one";
    }
    if (!Update.end())
    {
        Utils::log(UTILS_LOG_TAG, Update.errorString());
        return "Update Failed";
    }
    return nullptr;
}

// The new firmware is in place.
void OTAUpdate::finish(const Order &order)
{
    Utils::log(UTILS_LOG_TAG, "✅ OTA successful, rebooting...");
    char buildBuffer[BUILD_ID_MAX_LEN] = {0};
    strncpy(buildBuffer, order.build.isEmpty() ? "unknown" : order.build.c_str(), BUILD_ID_MAX_LEN - 1);
    Persist.put(PERSISTENCE_KEY, buildBuffer);
    const esp_partition_t *next = esp_ota_get_boot_partition();
    if (next != nullptr)
    {
        WrittenBuild written = {};
        memcpy(written.build, buildBuffer, BUILD_ID_MAX_LEN);
        written.address = next->address;
        Persist.put(PARTITION_KEY, written);
    }
    if (line == Line::MAIN_LOOP)
    {
        say("{\"status\":\"rebooting\"}");
        waitFor([this]()
                {
                    xSemaphoreTake(messagesLock, portMAX_DELAY);
                    const bool sent = messages.empty();
                    xSemaphoreGive(messagesLock);
                    return sent; },
                SEND_WAIT_MS);
    }
    coreDelay(1000);
    Hyphen.reset();
}

void OTAUpdate::startOtaTask()
{
    updateReady = false; // we are consuming this trigger now

    const BaseType_t created = xTaskCreatePinnedToCore(
        [](void *param)
        {
            OTAUpdate *self = static_cast<OTAUpdate *>(param);
            self->parseDetailsAndSendUpdate();
            vTaskDelete(NULL); // kill task when done
        },
        "OTA_UPDATE_TASK",
        24576, // <-- 16 KB stack for TLS handshake (safe)
        this,
        4, // priority (low)
        NULL,
        1 // APP CPU core
    );
    if (created == pdPASS)
    {
        failedStarts = 0;
        return;
    }
    // Used to be ignored: the update was gone without a word.
    if (++failedStarts < MAX_FAILED_STARTS)
    {
        Utils::log(UTILS_LOG_TAG, "Not enough memory to start the update, trying again");
        updateReady = true;
        return;
    }
    failedStarts = 0;
    sayFailed(500, "Not enough memory");
}

bool OTAUpdate::isAllowedHost(const char *host)
{
    if (!host || !*host)
        return false;

    // Always allow localhost explicitly
    if (strcmp(host, "localhost") == 0 ||
        strcmp(host, "127.0.0.1") == 0 ||
        strcmp(host, "0.0.0.0") == 0)
        return true;

#ifdef OTA_ALLOWED_HOSTS
    // Example: "hyphen-api.similie.com,api.mycompany.com"
    const char *allowed = OTA_ALLOWED_HOSTS;
    const char *start = allowed;

    while (*start)
    {
        // Find the next comma or end
        const char *end = strchr(start, ',');
        size_t len = end ? (size_t)(end - start) : strlen(start);

        // Compare the host with this entry (case-sensitive or insensitive)
        if (strncmp(host, start, len) == 0 && host[len] == '\0')
        {
            return true; // MATCH ✅
        }

        // Move to the next entry
        if (!end)
            break;
        start = end + 1;
        while (*start == ' ' || *start == '\t')
            start++; // skip whitespace
    }

    // Not found → reject
    return false;
#else
    // If not defined → allow all
    return true;
#endif
}

bool OTAUpdate::maintainConnection()
{
    return otaRunning && Hyphen.hyConnect().getConnectionClass() == ConnectionClass::WIFI;
}

bool OTAUpdate::updating()
{
    return otaRunning;
}

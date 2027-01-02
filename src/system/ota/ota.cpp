#include "system/ota.h"
#include "system/firmware-signature.h"
#include "version.h"
#include <esp_ota_ops.h>

static const char *const SOFTWARE = "hyphen-os";

static const uint32_t SEND_WAIT_MS = 5000;
// Longest time for the encrypted greeting. Nothing is measured meanwhile, and after that it
// tries again. Slow networks need most of it.
static const unsigned long HANDSHAKE_S = 60;
static const uint32_t SILENT_MS = 30000;
// The update's task comes before the main loop, and would take the next turn as well if it
// didn't wait for a moment.
static const uint32_t BETWEEN_TURNS_MS = 2;
// Longest time for a reading that is on its way when the board is about to restart
static const uint32_t LAST_TURN_MS = 30000;
static const size_t MAX_MESSAGES = 8;
// A connection that brought this much before it broke off is worth a new try soon.
static const uint32_t WORTH_IT = 16 * 1024;
// How often in a row it may fail as long as not one byte of the file has arrived
static const uint32_t MAX_WITHOUT_ANYTHING = 5;
// How often the file may start from its first byte again, because the server can't send
// the rest. Somebody pays for the bytes.
static const uint8_t MAX_STARTED_OVER = 3;

volatile bool OTAUpdate::otaRunning = false;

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
                                              // it gives up by itself before that
                                              HYPHEN_OTA_NO_PROGRESS_MS, HYPHEN_OTA_TOTAL_MS + HYPHEN_OTA_NO_PROGRESS_MS);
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
        c.setHandshakeTimeout(HANDSHAKE_S);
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

// For those where only the newest one matters.
void OTAUpdate::sayLatest(const char *status, const String &more)
{
    const String start = String("{\"status\":\"") + status + "\"";
    xSemaphoreTake(messagesLock, portMAX_DELAY);
    if (!messages.empty() && messages.back().startsWith(start))
    {
        messages.pop_back();
    }
    xSemaphoreGive(messagesLock);
    say(start + more + "}");
}

void OTAUpdate::sayProgress(int percent)
{
    sayLatest("progress", ", \"progress\":" + String(percent));
}

void OTAUpdate::sayWaiting(int percent, const char *why)
{
    sayLatest("waiting", ", \"progress\":" + String(percent) + ",\"error\":\"" + why + "\"");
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

//////////////////////////////
/// The order
//////////////////////////////
void OTAUpdate::parseDetailsAndSendUpdate()
{
    updateReady = false;
    Order order;
    bool good;
    {
        Turn turn;
        good = readOrder(order);
        receivedPayload = ""; // it holds the key for the download
    }
    if (good)
    {
        download(order);
    }
}

bool OTAUpdate::readOrder(Order &order)
{
    if (hyphen::own::Settings::get().onTrial())
    {
        // Two things on trial at once: nobody could tell which one is at fault.
        sayFailed(503, "New settings are being tried");
        return false;
    }

    // 1) Is the order from our server?
    String payloadJson;
    if (const char *problem = crypto.open(receivedPayload, payloadJson))
    {
        sayFailed(500, problem);
        return false;
    }

    // 2) Parse inner payload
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
    otaRunning = true;

    FirmwareWriter::Problem problem;
    bool all;
    {
        Job job(order);
        all = getAll(job);
        if (all)
        {
            Turn turn; // it reads the whole file again
            job.problem = job.file.finish();
        }
        problem = job.problem;
    }
    if (all && !problem)
    {
        return finish(order);
    }
    if (problem)
    {
        sayFailed(problem.code, problem.text);
    }
    otaRunning = false;
}

// Fetches the file in as many parts as the connection makes of it. False when it is given
// up, with the problem, or without one when a newer order came meanwhile.
bool OTAUpdate::getAll(Job &job)
{
    uint32_t failed = 0; // tries in a row
    bool anything = false;
    for (;;)
    {
        job.arrived = 0;
        const Fetched fetched = fetch(job);
        if (fetched != Fetched::BROKE_OFF)
        {
            return fetched == Fetched::ALL;
        }
        anything = anything || job.arrived > 0;
        failed = job.arrived >= WORTH_IT ? 1 : failed + 1;
        if (!anything && failed >= MAX_WITHOUT_ANYTHING)
        {
            return false; // the address is wrong, rather than the connection bad
        }
        const uint32_t pause = hyphen::ota::waitBeforeTry(failed);
        Utils::log(UTILS_LOG_TAG, StringFormat("%s, %u/%u bytes so far. Trying again in %u s", job.problem.text,
                                               (unsigned)job.file.received(), (unsigned)job.file.size(),
                                               (unsigned)(pause / 1000)));
        sayWaiting(job.file.percent(), job.problem.text);
        if (waitForConnection(pause))
        {
            continue;
        }
        if (updateReady)
        {
            Utils::log(UTILS_LOG_TAG, "A newer order came, this one is dropped");
            job.problem = {};
        }
        else
        {
            job.problem = {504, "The update took too long"};
        }
        return false;
    }
}

// False when waiting is no use any more.
bool OTAUpdate::waitForConnection(uint32_t atLeastMs)
{
    const uint32_t started = millis();
    bool there = false;
    otaWaiting = true;
    while (!there && !updateReady && !tookTooLong())
    {
        coreDelay(250);
        otaProgressMs = millis();
        if (otaProgressMs - started >= atLeastMs)
        {
            Turn turn;
            // Without the server the download can't work either, and each try takes the
            // turn away from the readings.
            there = Hyphen.connected();
        }
    }
    otaWaiting = false;
    return there;
}

// One connection: the whole file, or the rest of it.
OTAUpdate::Fetched OTAUpdate::fetch(Job &job)
{
    using hyphen::ota::Answer;
    FirmwareWriter &file = job.file;
    Client *client;
    {
        Turn turn;
        client = &getClient(job.order.port); // after a break it may be another one
    }
    hyphen::ota::AnswerHead head;
    Fetched fetched = Fetched::BROKE_OFF;
    job.problem = {504, "The server can't be reached"};
    if (ask(*client, job.order, file.received(), head))
    {
        const int status = head.status();
        Utils::log(UTILS_LOG_TAG, StringFormat("The server answered %d, %u bytes", status, (unsigned)head.length()));
        switch (hyphen::ota::judgeAnswer(head, file.received(), file.size()))
        {
        case Answer::WHOLE:
            if (file.received() > 0 && ++job.startedOver > MAX_STARTED_OVER)
            {
                job.problem = {500, "The server can't send the rest of the file"};
                fetched = Fetched::FAILED;
                break;
            }
            job.problem = file.begin(head.length());
            fetched = job.problem ? Fetched::FAILED : receive(*client, job);
            break;
        case Answer::REST:
            sayProgress(file.percent());
            fetched = receive(*client, job);
            break;
        case Answer::START_OVER:
            job.problem = {500, "The server can't send the rest of the file"};
            file.forget();
            if (++job.startedOver > MAX_STARTED_OVER)
            {
                fetched = Fetched::FAILED;
            }
            break;
        case Answer::LATER:
            job.problem = head.complete() ? FirmwareWriter::Problem(status, "The server is busy")
                                          : FirmwareWriter::Problem(504, "The server didn't answer");
            break;
        case Answer::NEVER:
            job.problem = {status, status == 401 || status == 403 ? "The key for the download is not valid any more"
                                                                  : "The server doesn't have the file"};
            fetched = Fetched::FAILED;
            break;
        }
    }
    Turn turn;
    client->stop();
    return fetched;
}

// Sends the request and reads the head of the answer. False when nobody could be reached.
bool OTAUpdate::ask(Client &client, const Order &order, uint32_t from, hyphen::ota::AnswerHead &head)
{
    {
        Turn turn;
        Serial.println("Connecting to firmware host...");
        HttpClient http(client, order.host, order.port);
        http.beginRequest();
        if (http.get(order.url) != HTTP_SUCCESS)
        {
            return false;
        }
        if (!order.token.isEmpty())
        {
            http.sendHeader("Authentication", "Bearer " + order.token);
        }
        http.sendHeader("Accept", "application/octet-stream");
        if (from > 0)
        {
            http.sendHeader("Range", "bytes=" + String(from) + "-");
        }
        http.endRequest();
    }
    uint32_t lastRead = millis();
    while (head.reading())
    {
        coreDelay(BETWEEN_TURNS_MS);
        Turn turn;
        const bool connected = client.connected();
        int waiting = client.available();
        if (waiting <= 0)
        {
            if (!connected || millis() - lastRead > SILENT_MS)
            {
                break;
            }
            continue;
        }
        lastRead = millis();
        for (; waiting > 0 && head.reading(); waiting--)
        {
            const int c = client.read();
            if (c < 0)
            {
                break;
            }
            head.take((char)c);
        }
    }
    return true;
}

// Writes what arrives until the file is complete or the connection breaks off.
OTAUpdate::Fetched OTAUpdate::receive(Client &client, Job &job)
{
    using hyphen::ota::Download;
    FirmwareWriter &file = job.file;
    const unsigned size = file.size();
    Utils::log(UTILS_LOG_TAG, StringFormat("⬇️ Receiving from %u on, %u bytes altogether\n", (unsigned)file.received(), size));
    const size_t BUFF_SIZE = 2920;
    uint8_t buff[BUFF_SIZE];
    uint32_t lastProgress = file.received();
    uint32_t lastRead = millis();
    for (;;)
    {
        coreDelay(BETWEEN_TURNS_MS);
        Turn turn;
        // An update that makes progress keeps the board alive. One that hangs stops
        // here, and if even that fails the hardware watchdog resets the board.
        Watchdog.heartbeat();
        const bool connected = client.connected();
        const int waiting = client.available();
        switch (hyphen::ota::nextStep(file.received(), size, connected, waiting, millis() - lastRead, SILENT_MS))
        {
        case Download::WAIT:
            continue;
        case Download::COMPLETE:
            Utils::log(UTILS_LOG_TAG, StringFormat("⬇️ All %u bytes are here", size));
            job.problem = {};
            return Fetched::ALL;
        case Download::LOST:
            job.problem = {504, "The connection was lost during the download"};
            return Fetched::BROKE_OFF;
        case Download::SILENT:
            job.problem = {504, "No data for 30 seconds"};
            return Fetched::BROKE_OFF;
        case Download::READ:
            break;
        }
        if (tookTooLong())
        {
            job.problem = {504, "The update took too long"};
            return Fetched::BROKE_OFF;
        }
        const size_t want = std::min({(size_t)waiting, BUFF_SIZE, (size_t)(size - file.received())});
        const size_t length = client.readBytes(buff, want);
        if (length == 0)
        {
            continue;
        }
        job.problem = file.write(buff, length);
        if (job.problem)
        {
            return Fetched::FAILED;
        }
        job.arrived += length;
        lastRead = millis();
        otaProgressMs = lastRead;
        if (file.received() - lastProgress >= (64 * 1024))
        {
            lastProgress = file.received();
            Utils::log(UTILS_LOG_TAG, StringFormat("… %u/%u bytes\n", (unsigned)lastProgress, size));
            sayProgress(file.percent());
        }
    }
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
    say("{\"status\":\"rebooting\"}");
    waitFor([this]()
            {
                xSemaphoreTake(messagesLock, portMAX_DELAY);
                const bool sent = messages.empty();
                xSemaphoreGive(messagesLock);
                return sent; },
            SEND_WAIT_MS);
    coreDelay(1000);
    Turn turn(LAST_TURN_MS);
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


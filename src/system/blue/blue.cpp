#include "system/blue.h"

#include <esp_heap_caps.h>
#include <esp_system.h>

#include "Hyphen.h"
#include "ble-link.h"
#include "resources/utils/ble_commands.h"
#include "system/boot_info.h"
#include "system/device-security.h"
#include "version.h"

using hyphen::ble::Session;

static const uint32_t STATUS_INTERVAL_MS = 5000;
static const uint32_t SIGNAL_INTERVAL_MS = 15000;

BluetoothManager::BluetoothManager()
{
    // Global object: runs before the core has set anything up, so nothing here.
}

void BluetoothManager::init(HyphenClass *hyphen)
{
    if (_buttonTimer != nullptr)
    {
        return;
    }
    _hyphen = hyphen;
    _hyphen->function("forgetPhones", &BluetoothManager::forgetPhones, this);
    BleLink::releaseClassic();
    _cacheLock = xSemaphoreCreateMutex();
    _outgoing = xQueueCreate(12, sizeof(String *));
    _requests = xQueueCreate(4, sizeof(MainRequest *));
    pinMode(HYPHEN_BLE_BUTTON_PIN, INPUT);

    // A timer instead of an interrupt or the main loop: it ignores contact bounce
    // and keeps working while the main loop is stuck on the network.
    esp_timer_create_args_t timer = {};
    timer.callback = &BluetoothManager::pollButton;
    timer.arg = this;
    timer.name = "ble_button";
    if (_cacheLock == nullptr || _outgoing == nullptr || _requests == nullptr ||
        esp_timer_create(&timer, &_buttonTimer) != ESP_OK ||
        esp_timer_start_periodic(_buttonTimer, 50 * 1000) != ESP_OK)
    {
        Serial.println("[BLE] button not available");
    }
}

void BluetoothManager::pollButton(void *self)
{
    auto *blue = static_cast<BluetoothManager *>(self);
    hyphen::ble::HoldButton &button = blue->_button;
    const bool before = button.pressed();
    const bool held = button.update(digitalRead(HYPHEN_BLE_BUTTON_PIN) == LOW, millis());
    if (button.pressed() != before && !button.ignored())
    {
        if (button.pressed())
        {
            Serial.printf("[BLE] button pressed, hold it for %u seconds\n", (unsigned)(HYPHEN_BLE_HOLD_MS / 1000));
        }
        else if (button.heldMs() < HYPHEN_BLE_HOLD_MS)
        {
            Serial.printf("[BLE] button let go after %u ms, too early\n", (unsigned)button.heldMs());
        }
    }
    if (!held)
    {
        return;
    }
    if (blue->_open)
    {
        blue->_closeRequested = true;
    }
    else
    {
        blue->openWindow();
    }
}

void BluetoothManager::close()
{
    if (_open)
    {
        _closeRequested = true;
    }
}

int BluetoothManager::forgetPhones(String read)
{
    if (!_open)
    {
        return BleLink::forgetSavedPhones() ? 1 : 0;
    }
    // The Bluetooth task does it, a moment later: this may have come over Bluetooth,
    // and then the answer has to get out first.
    const uint32_t at = millis() + 1500;
    _forgetAt = at == 0 ? 1 : at;
    return 1;
}

void BluetoothManager::openWindow()
{
    const size_t freeHeap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (freeHeap < HYPHEN_BLE_MIN_FREE_HEAP)
    {
        Serial.printf("[BLE] not started: %u bytes free, %u needed\n", (unsigned)freeHeap, (unsigned)HYPHEN_BLE_MIN_FREE_HEAP);
        return;
    }
    _closeRequested = false;
    _open = true;
    if (xTaskCreatePinnedToCore(taskEntry, "HyphenBLE", 8192, this, 1, &_task, 0) != pdPASS)
    {
        Serial.println("[BLE] not started: no memory for the task");
        _open = false;
    }
}

void BluetoothManager::taskEntry(void *self)
{
    auto *blue = static_cast<BluetoothManager *>(self);
    blue->run();
    blue->_task = nullptr;
    blue->_open = false; // last: from here on the button may start a new task
    vTaskDelete(nullptr);
}

uint32_t BluetoothManager::pairingCode(const uint8_t *nonce, size_t length)
{
#ifdef HYPHEN_BLE_FIXED_CODE
    return HYPHEN_BLE_FIXED_CODE;
#else
    uint8_t digest[32];
    if (!DeviceSecurity::bluetoothCodeDigest(_hyphen->deviceID(), nonce, length, digest))
    {
        return UINT32_MAX;
    }
    return hyphen::ble::codeFromDigest(digest);
#endif
}

// Makes the device connectable with a new nonce and code. Done for every
// connection: whoever records a complete pairing can work out the code used in it.
bool BluetoothManager::offerPairing()
{
    // 0xFFFF = "no company", then the nonce the app needs to work out the code
    uint8_t manufacturer[10] = {0xFF, 0xFF};
    esp_fill_random(manufacturer + 2, 8);
    const uint32_t code = pairingCode(manufacturer + 2, 8);
    if (code > 999999)
    {
        Serial.println("[BLE] no device key, pairing is not possible");
        return false;
    }
    if (!_link->offer(manufacturer, sizeof(manufacturer), code))
    {
        Serial.println("[BLE] radio did not accept the new code");
        return false;
    }
#if HYPHEN_BLE_PRINT_CODE
    Serial.printf("[BLE] pairing code %06u\n", (unsigned)code);
#endif
    return true;
}

// The Bluetooth task. Exists only while a window is open.
void BluetoothManager::run()
{
    const size_t heapBefore = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    drainQueues(); // leftovers of the last window

    const String id = _hyphen->deviceID();
    const String name = "Hyphen " + id.substring(id.length() > 6 ? id.length() - 6 : 0);

    QueueHandle_t events = xQueueCreate(8, sizeof(LinkEvent));
    BleLink link;
    if (events == nullptr || !link.start(name.c_str(), events))
    {
        Serial.println("[BLE] could not start the radio");
        if (events != nullptr)
        {
            vQueueDelete(events);
        }
        return;
    }
    _link = &link;
    const size_t block = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    Serial.printf("[BLE] started, internal memory %u -> %u bytes, largest piece %u\n", (unsigned)heapBefore,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)block);
    if (block < HYPHEN_BLE_MIN_FREE_BLOCK)
    {
        Serial.printf("[BLE] closing: %u bytes in one piece needed\n", (unsigned)HYPHEN_BLE_MIN_FREE_BLOCK);
        _closeRequested = true;
    }
    else if (offerPairing())
    {
        _session.open(millis());
        _incoming.reset();
        Serial.printf("[BLE] open as \"%s\"\n", name.c_str());
    }
    else
    {
        _closeRequested = true;
    }

    LinkEvent event;
    uint32_t memoryCheckMs = millis();
    size_t tightest = block; // printed at the end, to set the limits by
    while (!_closeRequested)
    {
        if (millis() - memoryCheckMs > 2000)
        {
            memoryCheckMs = millis();
            const size_t left = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
            tightest = left < tightest ? left : tightest;
            if (left < HYPHEN_BLE_MIN_FREE_BLOCK / 2)
            {
                Serial.println("[BLE] closing: the network needs the memory");
                break;
            }
        }
        if (xQueueReceive(events, &event, pdMS_TO_TICKS(50)) == pdTRUE)
        {
            const uint32_t now = millis();
            switch (event.type)
            {
            case LinkEvent::CONNECTED:
                Serial.println("[BLE] phone connected, waiting for the code");
                _session.onConnected(now);
                break;
            case LinkEvent::DISCONNECTED:
                Serial.println("[BLE] phone disconnected");
                _ready = _watchPayloads = _watchLogs = false;
                _incoming.reset();
                drainQueues();
                _session.onDisconnected(now);
                if (!offerPairing())
                {
                    _closeRequested = true;
                }
                break;
            case LinkEvent::PAIRED:
                Serial.println(event.data[0] ? "[BLE] paired, this phone is remembered" : "[BLE] known phone, no code needed");
                _session.onPaired(true, now);
                _ready = _session.isReady();
                break;
            case LinkEvent::PAIRING_FAILED:
                Serial.println("[BLE] wrong code or pairing cancelled");
                _session.onPaired(false, now);
                link.dropPeer();
                break;
            case LinkEvent::FRAME:
                if (!_ready)
                {
                    break;
                }
                switch (_incoming.feed(event.data, event.length))
                {
                case hyphen::ble::Reassembler::Result::COMPLETE:
                    _session.onActivity(now);
                    handleMessage(_incoming.message());
                    break;
                case hyphen::ble::Reassembler::Result::ERROR:
                    queueReply(hyphen::ble::errorReply(0, "bad_frame"));
                    break;
                case hyphen::ble::Reassembler::Result::NEED_MORE:
                    break;
                }
                break;
            }
        }

        String *message = nullptr;
        while (_ready && xQueueReceive(_outgoing, &message, 0) == pdTRUE)
        {
            sendMessage(*message);
            delete message;
        }

        if (_forgetAt != 0 && (int32_t)(millis() - _forgetAt) >= 0)
        {
            _forgetAt = 0;
            Serial.println("[BLE] forgetting all phones");
            link.forgetPhones();
        }

        const Session::Action action = _session.poll(millis());
        if (action == Session::Action::CLOSE)
        {
            break;
        }
        if (action == Session::Action::DROP_PEER)
        {
            link.dropPeer();
            vTaskDelay(pdMS_TO_TICKS(200)); // let the disconnect arrive
        }
    }

    _ready = _watchPayloads = _watchLogs = false;
    _session.close();
    _link = nullptr;
    link.stop();
    if (_forgetAt != 0) // closed in between
    {
        _forgetAt = 0;
        BleLink::forgetSavedPhones();
    }
    vQueueDelete(events);
    drainQueues();
    Serial.printf("[BLE] closed, internal memory %u bytes, tightest moment %u in one piece\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)tightest);
}

void BluetoothManager::sendMessage(const String &message)
{
    uint8_t frame[LinkEvent::MAX_FRAME];
    hyphen::ble::Fragmenter frames(message.c_str(), message.length(), _link->frameSize());
    while (size_t length = frames.next(frame))
    {
        if (!_link->send(frame, length))
        {
            return; // the phone sees an unfinished message and drops it
        }
    }
}

void BluetoothManager::handleMessage(const std::string &message)
{
    hyphen::ble::Request request;
    const char *error = hyphen::ble::parseRequest(message.c_str(), message.length(), request);
    if (error != nullptr)
    {
        return queueReply(hyphen::ble::errorReply(request.id, error));
    }
    if (hyphen::ble::routeFor(request.op) == hyphen::ble::Route::BLUETOOTH_TASK)
    {
        return answer(request.id, request.op, request.on, request.logs);
    }

    // Tell the phone first: the answer must not overtake "pending".
    auto *item = new MainRequest{request.id, request.op, request.name, request.arg};
    queueReply(hyphen::ble::pendingReply(request.id));
    if (xQueueSend(_requests, &item, 0) != pdTRUE)
    {
        delete item;
        queueReply(hyphen::ble::errorReply(request.id, "busy"));
    }
}

// Requests answered from memory, also while the main loop waits for the modem.
void BluetoothManager::answer(long id, const String &op, bool on, bool logs)
{
    String data;
    if (op == "info")
    {
        data = infoJson();
    }
    else if (op == "status")
    {
        data = statusJson();
    }
    else if (op == "last")
    {
        data = lastJson();
    }
    else if (op == "watch")
    {
        _watchPayloads = on;
        _watchLogs = on && logs;
    }
    else if (op == "bye")
    {
        _closeRequested = true;
        return sendMessage(hyphen::ble::okReply(id, ""));
    }
    queueReply(hyphen::ble::okReply(id, data));
}

String BluetoothManager::infoJson()
{
    JsonDocument doc;
    doc["id"] = _hyphen->deviceID();
    doc["version"] = BUILD_VERSION;
    doc["protocol"] = hyphen::ble::kProtocolVersion;
    doc["reset"] = hyphen::boot::resetReasonStr();
    doc["boots"] = hyphen::boot::bootCount();
    doc["phones"] = _link != nullptr ? _link->phones() : 0; // remembered ones
    String out;
    serializeJson(doc, out);
    return out;
}

String BluetoothManager::statusJson()
{
    // loop_age_ms growing = the main loop is busy (usually with the modem) and
    // everything after status_age_ms is that old.
    String out = "{\"uptime_s\":" + String(millis() / 1000) +
                 ",\"heap\":" + String((unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) +
                 ",\"loop_age_ms\":" + String((unsigned)Watchdog.heartbeatAge());
    xSemaphoreTake(_cacheLock, portMAX_DELAY);
    if (_status.length() > 0)
    {
        out += ",\"status_age_ms\":" + String((unsigned)(millis() - _statusMs)) + "," + _status;
    }
    xSemaphoreGive(_cacheLock);
    return out + "}";
}

String BluetoothManager::lastJson()
{
    String out;
    xSemaphoreTake(_cacheLock, portMAX_DELAY);
    if (_lastPayload.length() > 0)
    {
        out = "{\"topic\":\"" + _lastTopic + "\",\"sent\":" + (_lastSent ? "true" : "false") +
              ",\"age_s\":" + String((unsigned)((millis() - _lastMs) / 1000)) + ",\"data\":" + _lastPayload + "}";
    }
    xSemaphoreGive(_cacheLock);
    return out;
}

// ------------------------------------------------------- called on the main loop

void BluetoothManager::loop()
{
    if (!_open)
    {
        return;
    }
    if (_statusMs == 0 || millis() - _statusMs > STATUS_INTERVAL_MS)
    {
        refreshStatus();
    }
    MainRequest *request = nullptr;
    if (xQueueReceive(_requests, &request, 0) == pdTRUE)
    {
        execute(*request);
        delete request;
    }
}

void BluetoothManager::execute(const MainRequest &request)
{
    WatchdogClass::Busy busy(Watchdog); // a function may use the modem
    SubscriptionManager &registry = _hyphen->hyConnect().getSubscriptionManager();
    // The library takes the name from an MQTT topic: ".../<name>/<call id>"
    const String topic = "ble/" + request.name + "/ble";
    String data;
    if (request.op == "catalog")
    {
        data = registry.buildRegistryPayload();
    }
    else if (request.op == "devices")
    {
        data = _devices ? _devices() : "[]";
    }
    else if (request.op == "get")
    {
        data = registry.runVariable(topic.c_str(), "");
    }
    else if (request.op == "call")
    {
        Serial.printf("[BLE] call %s\n", request.name.c_str());
        data = registry.runFunction(topic.c_str(), request.arg.c_str());
    }
    queueReply(data.length() > 0 ? hyphen::ble::okReply(request.id, data)
                                 : hyphen::ble::errorReply(request.id, "not_found"));
}

void BluetoothManager::refreshStatus()
{
    static uint32_t signalMs = 0;
    static int signal = -1;

    JsonDocument doc;
    const bool connected = _hyphen->connected();
    const ConnectionClass type = _hyphen->hyConnect().getConnectionClass();
    // Asks the modem, so only while the connection is up: during a reconnect the
    // other core is talking to it on the same serial port.
    if (connected && type == ConnectionClass::CELLULAR && (signalMs == 0 || millis() - signalMs > SIGNAL_INTERVAL_MS))
    {
        signalMs = millis();
        signal = static_cast<Cellular &>(_hyphen->hyConnect().getConnectionManager().getConnection(ConnectionClass::CELLULAR)).getSignalQuality();
    }
    doc["online"] = connected;
    doc["network"] = type == ConnectionClass::CELLULAR ? "cellular" : type == ConnectionClass::WIFI ? "wifi"
                                                                                                    : "none";
    if (connected && type == ConnectionClass::CELLULAR)
    {
        doc["signal"] = signal; // 0-31, 99 = unknown
    }
    doc["attempts"] = _hyphen->connectionAttempts();
    doc["radio_off"] = _radioOff;
    doc["stored"] = _storedRecords;
    doc["sd"] = Storage.ready();
    doc["time"] = (unsigned long)(Time.hasTime() ? Time.now() : 0);
    const float volts = FuelGauge.getVCell();
    const float charge = FuelGauge.getNormalizedSoC();
    const bool battery = hyphen::battery::plausible(volts) && !isnan(charge);
    doc["battery_ok"] = battery;
    if (battery)
    {
        doc["battery_v"] = volts;
        doc["battery_pct"] = (int)lroundf(charge);
    }
    const float solar = FuelGauge.getSolarVCell();
    if (!isnan(solar))
    {
        doc["solar_v"] = solar;
    }
    String json;
    serializeJson(doc, json);

    xSemaphoreTake(_cacheLock, portMAX_DELAY);
    _status = json.substring(1, json.length() - 1);
    _statusMs = millis();
    xSemaphoreGive(_cacheLock);
}

void BluetoothManager::setRecords(int stored, bool radioOff)
{
    _storedRecords = stored;
    _radioOff = radioOff;
}

void BluetoothManager::payload(const String &topic, const String &json, bool sent)
{
    if (_cacheLock == nullptr)
    {
        return;
    }
    xSemaphoreTake(_cacheLock, portMAX_DELAY);
    _lastTopic = topic;
    _lastPayload = json;
    _lastSent = sent;
    _lastMs = millis();
    xSemaphoreGive(_cacheLock);
    if (_watchPayloads)
    {
        queueEvent(hyphen::ble::payloadEvent(topic, json, sent));
    }
}

void BluetoothManager::log(const String &line)
{
    if (_watchLogs)
    {
        queueEvent(hyphen::ble::logEvent(line));
    }
}

// ------------------------------------------------------------------- queues

void BluetoothManager::queueReply(const String &message)
{
    if (!_ready)
    {
        return;
    }
    // The Bluetooth task empties this queue itself, so it must not wait here.
    const TickType_t wait = xTaskGetCurrentTaskHandle() == _task ? 0 : pdMS_TO_TICKS(1000);
    auto *item = new String(message);
    if (xQueueSend(_outgoing, &item, wait) != pdTRUE)
    {
        delete item;
    }
}

// Payloads and log lines are extras: dropped when the phone can't keep up, and the
// last places stay free for replies.
void BluetoothManager::queueEvent(const String &message)
{
    if (!_ready || uxQueueSpacesAvailable(_outgoing) <= 4)
    {
        return;
    }
    auto *item = new String(message);
    if (xQueueSend(_outgoing, &item, 0) != pdTRUE)
    {
        delete item;
    }
}

void BluetoothManager::drainQueues()
{
    String *message = nullptr;
    while (xQueueReceive(_outgoing, &message, 0) == pdTRUE)
    {
        delete message;
    }
    MainRequest *request = nullptr;
    while (xQueueReceive(_requests, &request, 0) == pdTRUE)
    {
        delete request;
    }
}

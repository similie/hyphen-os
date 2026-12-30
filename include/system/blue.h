#ifndef BLUETOOTHMANAGER_H
#define BLUETOOTHMANAGER_H
// Bluetooth access for the Hyphen mobile app: hold the button, pair with a one-time
// code, then watch payloads and change settings on site, with or without network.
// Protocol, pairing and setup are described in docs/bluetooth.md.
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_timer.h>
#include <functional>

#include "resources/utils/ble_protocol.h"

class HyphenClass;
class BleLink;

// B_SW on the breakout board. Input-only pin, pulled up on the board, pressed = LOW.
#ifndef HYPHEN_BLE_BUTTON_PIN
#define HYPHEN_BLE_BUTTON_PIN 34
#endif
#ifndef HYPHEN_BLE_HOLD_MS
#define HYPHEN_BLE_HOLD_MS 3000
#endif
// Bluetooth takes about 90 KB of internal memory while it runs (measured). Below this much
// free memory Bluetooth refuses to start, so that it never takes the network down.
// The console prints the real figures at every start; adjust it to those.
#ifndef HYPHEN_BLE_MIN_FREE_HEAP
#define HYPHEN_BLE_MIN_FREE_HEAP 100000
#endif
// Largest free piece of memory that must remain while Bluetooth runs. A reconnect
// needs 8 KB in one piece and the library doesn't notice when it fails to get it.
// Checked at the start; the window also closes when half of this is reached. A board
// on WiFi with a weather station has 30 KB in one piece left after the start.
#ifndef HYPHEN_BLE_MIN_FREE_BLOCK
#define HYPHEN_BLE_MIN_FREE_BLOCK 24576
#endif
// Print the pairing code on the USB console (for the bench). Follows HYPHEN_DEBUG.
#ifndef HYPHEN_BLE_PRINT_CODE
#ifdef HYPHEN_DEBUG
#define HYPHEN_BLE_PRINT_CODE HYPHEN_DEBUG
#else
#define HYPHEN_BLE_PRINT_CODE 1
#endif
#endif
// -D HYPHEN_BLE_FIXED_CODE=123456 pairs with the same code every time. Bench only.

class BluetoothManager
{
public:
    BluetoothManager();

    // Starts watching the button. Bluetooth itself stays off and uses no memory.
    void init(HyphenClass *hyphen);
    // Call from the main loop: answers the requests that touch device state.
    void loop();

    bool isOpen() const { return _open; }
    void close(); // e.g. before a firmware update, which needs the memory

    // Every payload handed to the network, delivered or not.
    void payload(const String &topic, const String &json, bool sent);
    bool wantsLogs() const { return _watchLogs; }
    void log(const String &line);

    // Facts only the device manager knows. `devices` returns a JSON array.
    void setRecords(int stored, bool radioOff);
    void provideDevices(std::function<String()> devices) { _devices = devices; }

private:
    struct MainRequest
    {
        long id;
        String op;
        String name;
        String arg;
    };

    // Cloud function: every phone needs the code again.
    int forgetPhones(String read);

    static void pollButton(void *self);
    static void taskEntry(void *self);
    void openWindow();
    void run();
    void handleMessage(const std::string &message);
    void answer(long id, const String &op, bool on, bool logs);
    void execute(const MainRequest &request);
    void refreshStatus();
    String statusJson();
    String infoJson();
    String lastJson();
    void queueReply(const String &message);
    void queueEvent(const String &message);
    void sendMessage(const String &message);
    void drainQueues();
    uint32_t pairingCode(const uint8_t *nonce, size_t length);
    bool offerPairing();

    HyphenClass *_hyphen = nullptr;
    esp_timer_handle_t _buttonTimer = nullptr;
    hyphen::ble::HoldButton _button{HYPHEN_BLE_HOLD_MS, 1000};
    TaskHandle_t _task = nullptr;
    BleLink *_link = nullptr;
    hyphen::ble::Session _session;
    hyphen::ble::Reassembler _incoming{2048};

    volatile bool _open = false;  // window open, stack running
    volatile bool _ready = false; // a phone is paired
    volatile bool _closeRequested = false;
    volatile uint32_t _forgetAt = 0; // 0 = nothing to forget
    volatile bool _watchPayloads = false;
    volatile bool _watchLogs = false;

    QueueHandle_t _outgoing = nullptr; // String*, to the phone
    QueueHandle_t _requests = nullptr; // MainRequest*, to the main loop

    // Shared between the main loop (writes) and the Bluetooth task (reads).
    SemaphoreHandle_t _cacheLock = nullptr;
    String _status; // JSON members without the braces
    uint32_t _statusMs = 0;
    String _lastTopic;
    String _lastPayload;
    bool _lastSent = false;
    uint32_t _lastMs = 0;

    volatile int _storedRecords = 0;
    volatile bool _radioOff = false;
    std::function<String()> _devices;
};

#endif // BLUETOOTHMANAGER_H

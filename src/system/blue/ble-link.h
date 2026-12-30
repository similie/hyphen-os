// ble-link.h — the radio side of the Bluetooth connection, and the only file pair
// that touches the Bluetooth stack (ESP-IDF Bluedroid). Everything above it works
// with frames and events, so the stack can be exchanged without changing the rest.
//
// The Arduino BLEDevice wrapper is not used on purpose: it leaks its server and
// characteristics on every restart, and Bluetooth is started and stopped on demand.
#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <esp_bt_main.h>
#include <esp_gap_ble_api.h>
#include <esp_gatts_api.h>

struct LinkEvent
{
    enum Type : uint8_t
    {
        CONNECTED,
        DISCONNECTED,
        PAIRED, // data[0] is 1 when it was asked for the code, 0 when it was known
        PAIRING_FAILED,
        FRAME,
    };
    static const size_t MAX_FRAME = 244; // fits the 247-byte MTU phones agree to
    Type type;
    uint16_t length;
    uint8_t data[MAX_FRAME];
};

class BleLink
{
public:
    // Gives the memory reserved for classic Bluetooth back to the heap. Once per
    // boot, before the first start(); classic Bluetooth can't be used after it.
    static void releaseClassic();

    // Starts the stack. `events` receives LinkEvent items from the Bluetooth task.
    // Blocks for up to a few seconds; false if it did not come up.
    bool start(const char *name, QueueHandle_t events);
    // Sets the code for the next connection, puts `manufacturerData` into the scan
    // response and advertises. Call again after every disconnect.
    bool offer(const uint8_t *manufacturerData, size_t manufacturerLength, uint32_t passkey);
    // Drops the phone and frees all memory the stack used.
    void stop();
    void dropPeer();
    // One frame as a notification. Waits while the radio's buffer is full.
    bool send(const uint8_t *frame, size_t length);
    size_t frameSize() const;

    // A phone that paired with the code once is remembered in flash, and comes back
    // without a code. At most this many; another one takes the place of one of them.
    static const int MAX_PHONES = 10;
    int phones() const;
    // Also drops the phone that is connected, if any.
    void forgetPhones();
    // The same while Bluetooth is off.
    static bool forgetSavedPhones();

private:
    static BleLink *_active;
    static void onGatts(esp_gatts_cb_event_t event, esp_gatt_if_t gattsIf, esp_ble_gatts_cb_param_t *param);
    static void onGap(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
    void gatts(esp_gatts_cb_event_t event, esp_gatt_if_t gattsIf, esp_ble_gatts_cb_param_t *param);
    void gap(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
    void post(LinkEvent::Type type, const uint8_t *data = nullptr, size_t length = 0);
    bool startStack();
    bool waitFor(volatile bool &flag, uint32_t timeoutMs);
    void trust();
    bool configureSecurity(uint32_t passkey);

    enum Attribute
    {
        SERVICE,
        RX_DECLARATION,
        RX_VALUE,
        TX_DECLARATION,
        TX_VALUE,
        TX_SUBSCRIBE,
        ATTRIBUTE_COUNT,
    };
    uint16_t _handles[ATTRIBUTE_COUNT] = {0};
    QueueHandle_t _events = nullptr;
    String _name;
    uint8_t _advert[31];
    size_t _advertLength = 0;
    uint8_t _scanResponse[31];
    size_t _scanResponseLength = 0;
    esp_gatt_if_t _gattsIf = ESP_GATT_IF_NONE;
    esp_bd_addr_t _peer = {0};
    volatile uint16_t _connection = 0;
    volatile uint16_t _mtu = 23;
    volatile bool _connected = false;
    volatile bool _subscribed = false;
    volatile bool _trusted = false;
    volatile bool _askedForCode = false;
    volatile bool _serviceReady = false;
    volatile bool _advertReady = false;
    volatile bool _scanResponseReady = false;
    volatile bool _failed = false;
};

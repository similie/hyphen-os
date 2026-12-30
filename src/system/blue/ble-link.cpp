#include "ble-link.h"
#include <esp_bt.h>
#include <esp_heap_caps.h>
#include <esp_gatt_common_api.h>
#include <nvs.h>
#include <vector>

// The Arduino core asks this at boot. Its own answer is "no" unless the Arduino
// Bluetooth library is linked, and it then gives away the controller's memory for
// good: Bluetooth could never start. Don't remove this.
extern "C" bool btInUse()
{
    return true;
}

BleLink *BleLink::_active = nullptr;

// 0b66ce74-8b25-4738-bd70-74ba043a632b and the two next to it, lowest byte first.
// The app scans for the first one. Listed in docs/bluetooth.md.
#define HYPHEN_BLE_UUID(first) \
    {0x2b, 0x63, 0x3a, 0x04, 0xba, 0x74, 0x70, 0xbd, 0x38, 0x47, 0x25, 0x8b, first, 0xce, 0x66, 0x0b}
static uint8_t SERVICE_UUID[16] = HYPHEN_BLE_UUID(0x74);
static uint8_t RX_UUID[16] = HYPHEN_BLE_UUID(0x75); // phone -> device
static uint8_t TX_UUID[16] = HYPHEN_BLE_UUID(0x76); // device -> phone

static uint16_t PRIMARY_SERVICE = ESP_GATT_UUID_PRI_SERVICE;
static uint16_t CHARACTERISTIC = ESP_GATT_UUID_CHAR_DECLARE;
static uint16_t SUBSCRIBE = ESP_GATT_UUID_CHAR_CLIENT_CONFIG;
static uint8_t RX_PROPERTIES = ESP_GATT_CHAR_PROP_BIT_WRITE;
static uint8_t TX_PROPERTIES = ESP_GATT_CHAR_PROP_BIT_NOTIFY;
static uint8_t RX_INITIAL[1] = {0};
static uint8_t TX_INITIAL[1] = {0};
static uint8_t SUBSCRIBE_INITIAL[2] = {0, 0};

// Everything that carries data needs an encrypted link that was paired with the
// code. The stack itself enforces it, before our code sees a byte.
static const esp_gatt_perm_t WRITE_PAIRED = ESP_GATT_PERM_WRITE_ENC_MITM;
static const esp_gatt_perm_t READ_PAIRED = ESP_GATT_PERM_READ_ENC_MITM;

static const esp_gatts_attr_db_t ATTRIBUTES[] = {
    {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_16, (uint8_t *)&PRIMARY_SERVICE, ESP_GATT_PERM_READ, sizeof(SERVICE_UUID), sizeof(SERVICE_UUID), SERVICE_UUID}},
    {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_16, (uint8_t *)&CHARACTERISTIC, ESP_GATT_PERM_READ, 1, 1, &RX_PROPERTIES}},
    {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_128, RX_UUID, WRITE_PAIRED, LinkEvent::MAX_FRAME, 1, RX_INITIAL}},
    {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_16, (uint8_t *)&CHARACTERISTIC, ESP_GATT_PERM_READ, 1, 1, &TX_PROPERTIES}},
    {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_128, TX_UUID, READ_PAIRED, LinkEvent::MAX_FRAME, 1, TX_INITIAL}},
    {{ESP_GATT_AUTO_RSP}, {ESP_UUID_LEN_16, (uint8_t *)&SUBSCRIBE, (esp_gatt_perm_t)(READ_PAIRED | WRITE_PAIRED), 2, 2, SUBSCRIBE_INITIAL}},
};

static size_t addField(uint8_t *packet, size_t at, uint8_t type, const void *data, size_t length)
{
    if (at + 2 + length > 31)
    {
        return at; // does not fit, leave it out
    }
    packet[at] = length + 1;
    packet[at + 1] = type;
    memcpy(packet + at + 2, data, length);
    return at + 2 + length;
}

void BleLink::releaseClassic()
{
    esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
}

// While Bluetooth is on, pieces from this size go to the external memory. The stack
// asks for many between this and the usual 4 KB, and the internal memory is scarce.
static const size_t EXTERNAL_FROM = 512;

bool BleLink::startStack()
{
    heap_caps_malloc_extmem_enable(EXTERNAL_FROM);
    const size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE)
    {
        esp_bt_controller_config_t config = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
        config.mode = ESP_BT_MODE_BLE;
        if (esp_bt_controller_init(&config) != ESP_OK)
        {
            return false;
        }
    }
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED &&
        esp_bt_controller_enable(ESP_BT_MODE_BLE) != ESP_OK)
    {
        return false;
    }
    const size_t radio = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_UNINITIALIZED && esp_bluedroid_init() != ESP_OK)
    {
        return false;
    }
    const bool up = esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_ENABLED || esp_bluedroid_enable() == ESP_OK;
    Serial.printf("[BLE] internal memory: %u free, the radio took %d, the stack %d\n", (unsigned)before,
                  (int)(before - radio), (int)(radio - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    return up;
}

bool BleLink::configureSecurity(uint32_t passkey)
{
    // Secure Connections with a code, nothing else accepted. A phone that did this
    // once is remembered. Every window still needs the button.
    esp_ble_auth_req_t auth = ESP_LE_AUTH_REQ_SC_MITM_BOND;
    esp_ble_io_cap_t display = ESP_IO_CAP_OUT; // "we show a code, the phone types it"
    uint8_t keySize = 16;
    uint8_t keys = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
    uint8_t strict = ESP_BLE_ONLY_ACCEPT_SPECIFIED_AUTH_ENABLE;
    uint8_t noOutOfBand = ESP_BLE_OOB_DISABLE;
    return esp_ble_gap_set_security_param(ESP_BLE_SM_SET_STATIC_PASSKEY, &passkey, sizeof(passkey)) == ESP_OK &&
           esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth, sizeof(auth)) == ESP_OK &&
           esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE, &display, sizeof(display)) == ESP_OK &&
           esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE, &keySize, sizeof(keySize)) == ESP_OK &&
           esp_ble_gap_set_security_param(ESP_BLE_SM_MIN_KEY_SIZE, &keySize, sizeof(keySize)) == ESP_OK &&
           esp_ble_gap_set_security_param(ESP_BLE_SM_ONLY_ACCEPT_SPECIFIED_SEC_AUTH, &strict, sizeof(strict)) == ESP_OK &&
           esp_ble_gap_set_security_param(ESP_BLE_SM_OOB_SUPPORT, &noOutOfBand, sizeof(noOutOfBand)) == ESP_OK &&
           esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY, &keys, sizeof(keys)) == ESP_OK &&
           esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY, &keys, sizeof(keys)) == ESP_OK;
}

bool BleLink::waitFor(volatile bool &flag, uint32_t timeoutMs)
{
    const uint32_t started = millis();
    while (!flag)
    {
        if (_failed || millis() - started > timeoutMs)
        {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

bool BleLink::start(const char *name, QueueHandle_t events)
{
    _name = name;
    _events = events;
    _gattsIf = ESP_GATT_IF_NONE;
    _connected = _subscribed = _serviceReady = _advertReady = _scanResponseReady = _failed = false;
    _mtu = 23;

    const uint8_t flags = ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT;
    _advertLength = addField(_advert, 0, ESP_BLE_AD_TYPE_FLAG, &flags, 1);
    _advertLength = addField(_advert, _advertLength, ESP_BLE_AD_TYPE_128SRV_CMPL, SERVICE_UUID, sizeof(SERVICE_UUID));

    _active = this;
    if (!startStack() ||
        esp_ble_gap_register_callback(&BleLink::onGap) != ESP_OK ||
        esp_ble_gatts_register_callback(&BleLink::onGatts) != ESP_OK ||
        esp_ble_gatt_set_local_mtu(LinkEvent::MAX_FRAME + 3) != ESP_OK ||
        esp_ble_gatts_app_register(0) != ESP_OK)
    {
        stop();
        return false;
    }

    // the rest happens in the callbacks
    if (!waitFor(_advertReady, 5000) || !waitFor(_serviceReady, 5000))
    {
        stop();
        return false;
    }
    return true;
}

int BleLink::phones() const
{
    const int count = esp_ble_get_bond_device_num();
    return count > 0 ? count : 0;
}

static std::vector<esp_ble_bond_dev_t> remembered()
{
    int count = esp_ble_get_bond_device_num();
    std::vector<esp_ble_bond_dev_t> list(count > 0 ? count : 0);
    if (list.empty() || esp_ble_get_bond_device_list(&count, list.data()) != ESP_OK)
    {
        list.clear();
        return list;
    }
    list.resize(count);
    return list;
}

// The stack does it in its own task, so this waits until the list is shorter.
static bool forgetOne()
{
    const auto before = remembered();
    if (before.empty() || esp_ble_remove_bond_device(const_cast<uint8_t *>(before.front().bd_addr)) != ESP_OK)
    {
        return false;
    }
    const uint32_t started = millis();
    while (esp_ble_get_bond_device_num() >= (int)before.size())
    {
        if (millis() - started > 2000)
        {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

void BleLink::forgetPhones()
{
    while (forgetOne())
    {
    }
    dropPeer();
}

bool BleLink::forgetSavedPhones()
{
    // Where Bluedroid keeps them (CONFIG_FILE_PATH in its btc_config.c).
    nvs_handle_t saved;
    if (nvs_open("bt_config.conf", NVS_READWRITE, &saved) != ESP_OK)
    {
        return false;
    }
    const bool done = nvs_erase_all(saved) == ESP_OK && nvs_commit(saved) == ESP_OK;
    nvs_close(saved);
    return done;
}

bool BleLink::offer(const uint8_t *manufacturerData, size_t manufacturerLength, uint32_t passkey)
{
    _scanResponseLength = addField(_scanResponse, 0, ESP_BLE_AD_TYPE_NAME_CMPL, _name.c_str(), _name.length());
    _scanResponseLength = addField(_scanResponse, _scanResponseLength, ESP_BLE_AD_MANUFACTURER_SPECIFIC_TYPE, manufacturerData, manufacturerLength);
    _scanResponseReady = false;
    while (phones() >= MAX_PHONES && forgetOne())
    {
    }
    if (!configureSecurity(passkey) ||
        esp_ble_gap_config_scan_rsp_data_raw(_scanResponse, _scanResponseLength) != ESP_OK ||
        !waitFor(_scanResponseReady, 2000))
    {
        return false;
    }

    esp_ble_adv_params_t params = {};
    params.adv_int_min = 0x20;
    params.adv_int_max = 0x40;
    params.adv_type = ADV_TYPE_IND;
    params.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
    params.channel_map = ADV_CHNL_ALL;
    params.adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;
    return esp_ble_gap_start_advertising(&params) == ESP_OK;
}

void BleLink::stop()
{
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_ENABLED)
    {
        esp_ble_gap_stop_advertising();
        dropPeer();
        const uint32_t started = millis();
        while (_connected && millis() - started < 1000)
        {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (_gattsIf != ESP_GATT_IF_NONE)
        {
            esp_ble_gatts_app_unregister(_gattsIf);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        esp_bluedroid_disable();
    }
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_INITIALIZED)
    {
        esp_bluedroid_deinit();
    }
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED)
    {
        esp_bt_controller_disable();
    }
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED)
    {
        esp_bt_controller_deinit();
    }
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    _active = nullptr;
    _events = nullptr;
    _connected = false;
    _subscribed = false;
}

void BleLink::dropPeer()
{
    if (_connected)
    {
        esp_ble_gap_disconnect(_peer);
    }
}

size_t BleLink::frameSize() const
{
    const size_t usable = _mtu > 3 ? _mtu - 3 : 20;
    return usable > LinkEvent::MAX_FRAME ? LinkEvent::MAX_FRAME : usable;
}

bool BleLink::send(const uint8_t *frame, size_t length)
{
    const uint32_t started = millis();
    while (_connected && _subscribed)
    {
        if (esp_ble_get_cur_sendable_packets_num(_connection) > 0)
        {
            return esp_ble_gatts_send_indicate(_gattsIf, _connection, _handles[TX_VALUE], length,
                                               const_cast<uint8_t *>(frame), false) == ESP_OK;
        }
        if (millis() - started > 2000)
        {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}

void BleLink::post(LinkEvent::Type type, const uint8_t *data, size_t length)
{
    if (_events == nullptr || length > LinkEvent::MAX_FRAME)
    {
        return;
    }
    LinkEvent event;
    event.type = type;
    event.length = length;
    if (length > 0)
    {
        memcpy(event.data, data, length);
    }
    // A lost frame shows up as a gap in the frame counter and is reported to the
    // phone. State changes must not get lost, so those wait for space.
    xQueueSend(_events, &event, type == LinkEvent::FRAME ? 0 : pdMS_TO_TICKS(500));
}

// Once for each connection.
void BleLink::trust()
{
    if (!_trusted)
    {
        _trusted = true;
        const uint8_t asked = _askedForCode ? 1 : 0;
        post(LinkEvent::PAIRED, &asked, 1);
    }
}

void BleLink::onGatts(esp_gatts_cb_event_t event, esp_gatt_if_t gattsIf, esp_ble_gatts_cb_param_t *param)
{
    if (_active != nullptr)
    {
        _active->gatts(event, gattsIf, param);
    }
}

void BleLink::onGap(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
    if (_active != nullptr)
    {
        _active->gap(event, param);
    }
}

void BleLink::gatts(esp_gatts_cb_event_t event, esp_gatt_if_t gattsIf, esp_ble_gatts_cb_param_t *param)
{
    switch (event)
    {
    case ESP_GATTS_REG_EVT:
        if (param->reg.status != ESP_GATT_OK)
        {
            _failed = true;
            break;
        }
        _gattsIf = gattsIf;
        esp_ble_gap_set_device_name(_name.c_str());
        esp_ble_gap_config_adv_data_raw(_advert, _advertLength);
        esp_ble_gatts_create_attr_tab(ATTRIBUTES, gattsIf, ATTRIBUTE_COUNT, 0);
        break;
    case ESP_GATTS_CREAT_ATTR_TAB_EVT:
        if (param->add_attr_tab.status != ESP_GATT_OK || param->add_attr_tab.num_handle != ATTRIBUTE_COUNT)
        {
            _failed = true;
            break;
        }
        memcpy(_handles, param->add_attr_tab.handles, sizeof(_handles));
        esp_ble_gatts_start_service(_handles[SERVICE]);
        break;
    case ESP_GATTS_START_EVT:
        _serviceReady = param->start.status == ESP_GATT_OK;
        _failed = _failed || !_serviceReady;
        break;
    case ESP_GATTS_CONNECT_EVT:
        memcpy(_peer, param->connect.remote_bda, sizeof(_peer));
        _connection = param->connect.conn_id;
        _mtu = 23;
        _subscribed = _trusted = _askedForCode = false;
        _connected = true;
        post(LinkEvent::CONNECTED);
        // ask for the code right away instead of at the first access
        esp_ble_set_encryption(param->connect.remote_bda, ESP_BLE_SEC_ENCRYPT_MITM);
        break;
    case ESP_GATTS_DISCONNECT_EVT:
        _connected = false;
        _subscribed = false;
        post(LinkEvent::DISCONNECTED);
        break;
    case ESP_GATTS_MTU_EVT:
        _mtu = param->mtu.mtu;
        break;
    case ESP_GATTS_WRITE_EVT:
        if (param->write.is_prep)
        {
            break; // a frame must fit one write, see docs/bluetooth.md
        }
        // The stack only lets a write through from a phone that paired with the code,
        // now or before. For a known phone this may be all that we hear about it.
        trust();
        if (param->write.handle == _handles[TX_SUBSCRIBE] && param->write.len == 2)
        {
            _subscribed = (param->write.value[0] & 0x01) != 0;
        }
        else if (param->write.handle == _handles[RX_VALUE])
        {
            // A known phone may expect us to remember that it listens.
            _subscribed = true;
            post(LinkEvent::FRAME, param->write.value, param->write.len);
        }
        break;
    default:
        break;
    }
}

void BleLink::gap(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
    switch (event)
    {
    case ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT:
        _advertReady = param->adv_data_raw_cmpl.status == ESP_BT_STATUS_SUCCESS;
        _failed = _failed || !_advertReady;
        break;
    case ESP_GAP_BLE_SCAN_RSP_DATA_RAW_SET_COMPLETE_EVT:
        _scanResponseReady = param->scan_rsp_data_raw_cmpl.status == ESP_BT_STATUS_SUCCESS;
        _failed = _failed || !_scanResponseReady;
        break;
    case ESP_GAP_BLE_PASSKEY_NOTIF_EVT:
        _askedForCode = true;
        break;
    case ESP_GAP_BLE_SEC_REQ_EVT:
        esp_ble_gap_security_rsp(param->ble_security.ble_req.bd_addr, true);
        break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT:
    {
        const auto &result = param->ble_security.auth_cmpl;
        if (!result.success)
        {
            Serial.printf("[BLE] pairing failed, reason 0x%02x\n", result.fail_reason);
            post(LinkEvent::PAIRING_FAILED);
        }
        else if ((result.auth_mode & ESP_LE_AUTH_REQ_MITM) != 0)
        {
            trust();
        }
        // Otherwise the first write decides, see there.
        break;
    }
    default:
        break;
    }
}

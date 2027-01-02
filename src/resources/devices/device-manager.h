#include "Hyphen.h"
#include "string.h"
#include <stdint.h>
#include "resources/bootstrap/bootstrap.h"
#include "resources/processors/LocalProcessor.h"
#include "resources/utils/utils.h"
// #include "resources/utils/store.h"
#include "resources/utils/configurator.h"
#include "resources/heartbeat/heartbeat.h"
#include "device.h"
#include "system/ota.h"
#include "system/settings-change.h"
#include "system/device-security.h"

#define ONE 1
#define TWO 2
#define THREE 3
#define FOUR 4
#define FIVE 5
#define SIX 6
#define SEVEN 7

#define ONE_I 0
#define TWO_I 1
#define THREE_I 2
#define FOUR_I 3
#define FIVE_I 4
#define SIX_I 5
#define SEVEN_I 6

#ifndef device_manager_h
#define device_manager_h
#define BUFF_SIZE 300
// #define SEND_HOLD_BUFFER_SIZE 512

#define DEVICE_FAILED_TO_INSTANTIATE 0
#define DEVICES_ALREADY_INSTANTIATED -1
#define DEVICES_AT_MAX -2
#define DEVICES_VIOLATES_RULES -3
#define DEVICES_RESTART_PENDING -4 // a device was just removed, try again after the restart

#ifndef AUTO_LOW_POWER_MODE_INTERVAL
#define AUTO_LOW_POWER_MODE_INTERVAL 20
#endif

const size_t DEVICE_COUNT = 5;
const size_t DEVICE_AGGR_COUNT = SEVEN;
// Ticker     _keepAliveTicker;
class DeviceManager
{
private:
    // PayloadStore storage;
    OTAUpdate ota;
    SettingsChange settingsChange;
    PositionFinder position;
    // New firmware or new settings have to reach the server first. A restart would undo them.
    bool onTrial() const { return ota.trialRunning() || settingsChange.running(); }
    bool publishBusy = false;
    bool readBusy = false;
    bool rebootEvent = false;
    // Restart a while after devices were removed; see removeDevice()
    bool cleanupPending = false;
    uint32_t cleanupRequestedMs = 0;
    const uint32_t CLEANUP_DELAY_MS = 15000;
    void scheduleCleanupReboot();
    uint8_t offlineReadErrors = 0;
    const uint8_t MAX_OFFLINE_READ_ERRORS = 20;
    int lowPowerMode = 0;
    bool lowPowerModeSet = false;
    bool powerSaveMode = false;
    int storedRecords = 0;
    const unsigned int CONNECTION_MAX_ATTEMPT_THRESHOLD = 20;
    const unsigned int CONNECTION_MIN_ATTEMPT_THRESHOLD = 10;
    const int LOW_POWER_MODE_CHECK_INTERVAL = 15; // minutes
    void offlineModeCheck();
    void radioUp();
    void radioDown(int);
    void autoLowPowerMode();
    void toggleRadio(int);
    void process();
    const uint8_t VOLTAGE_CHECK = 3; // seconds
    float solarPower();
    float batteryPower();
    int publisherThreadTask = 4096;
    TaskHandle_t taskHandle = nullptr;
    const char *AI_DEVICE_LIST_EVENT = "Hy/Get/Devices";
    unsigned int read_count = 0;
    uint8_t attempt_count = 0;
    Configurator config;
    void strapDevices();
    void runOfflineCheck();
    void maintenanceCallback();
    int applyDevice(Device *device, String deviceString, bool startup);
    bool compressPublish(String, String);
    // this value is the payload values size. We capture the other
    // values at initialization from the selected devices
    Bootstrap boots;
    LocalProcessor *processor;
    bool FRESH_START = false;
    const size_t deviceCount = ONE;
    size_t deviceAggregateCounts[ONE] = {0};
    Utils utils;
    HeartBeat *blood;
    unsigned int ROTATION = 0;
    uint8_t paramsCount = 0;
    const uint8_t POP_COUNT_VALUE = 5;
    void resetDeviceIndex(size_t index);
    void storePayload(String payload, String topic);
    void nullifyPayload(const char *key);
    void shuffleLoad(String payloadString);
    void placePayload(String payload);
    void popOfflineCollection();
    void confirmationExpiredCheck();
    void read();
    void publish();
    void publisher();
    void manageManualModel();
    void heartbeat();
    void processTimers();
    void measure();
    void packagePayload(JsonDocument &writer);
    String devicesString[MAX_DEVICES];
    Device *devices[DEVICE_COUNT][DEVICE_AGGR_COUNT];
    String getTopic(bool maintenance);
    String payloadWriter(uint8_t &maintenanceCount);
    bool checkMaintenance(uint8_t maintenanceCount);
    void copyDevicesFromIndex(int index);
    void loopCallback(Device *device);
    void setParamsCountCallback(Device *device);
    void restoreDefaultsCallback(Device *device);
    void initCallback(Device *device);
    void clearArrayCallback(Device *device);
    void setReadCallback(Device *device);
    void buildSendInterval(int interval);
    int restoreDefaults(String read);
    void processRestoreDefaults();
    int rebootRequest(String f);
    bool isNotPublishing();
    bool isNotReading();
    bool isStrapped();
    void setCloudFunctions();
    // for device configuration
    void clearDeviceString();
    bool publishDeviceList();
    size_t countDeviceType(String deviceName);
    bool violatesDeviceRules(String value);
    int addDevice(String value);
    int removeDevice(String value);
    int showDevices(String value);
    int clearAllDevices(String value);
    int setWifi(String value);
    int setMessagePack(String value);
    bool messagePack = false;
    int changeSettings(String value);
    int setApn(String value);
    int getPosition(String value);
    int setSimPin(String value);
    bool recommendReboot(unsigned int);
    bool recommendRadioSilence(unsigned int);
    void recommendMaintenance();
    void setParamsCount();
    bool waitForTrue(bool (DeviceManager::*func)(), DeviceManager *binding, unsigned long time);
    void iterateDevices(void (DeviceManager::*iter)(Device *d), DeviceManager *binding);

public:
    ~DeviceManager();
    DeviceManager(LocalProcessor *processor, bool debug);
    void init();
    int setSendInterval(String read);
    void clearArray();
    void setReadCount(unsigned int read_count);
    void loop();
    bool recommendedMaintence(uint8_t);
};

#endif
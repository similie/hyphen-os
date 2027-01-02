#include "device-manager.h"
#include "resources/utils/timing.h"
/**
 * ~DeviceManager
 *
 * Default deconstructor
 */
DeviceManager::~DeviceManager()
{
}

/**
 * DeviceManager
 *
 * Default constructor. Add your devices to the devices multi-dimensional
 * array. Generally we will only need one device array established. But there
 * are options for more. The limit is 7 devices applied to a given box.
 *
 * @param Processor * processor - the process for sending data
 */
DeviceManager::DeviceManager(LocalProcessor *processor, bool debug)
{
    // To clear Persistance. Comment this line
    // once flashed you should re-flash to avoid data loss
    // FRESH_START = true;
    if (FRESH_START)
    {
        Persist.clear();
    }

    this->blood = new HeartBeat(Hyphen.deviceID());
    // end devices
    // set storage when we have a memory card reader
    // instantiate the processor
    this->processor = processor;
    // turn on or off system logging
    Utils::setDebug(debug);

    /**
     * Our primary method of device configuration is via the particle
     * cloud using the addDevice function. However, we can also configure
     * our devices directly in the constructor by setting the deviceAggregateCounts array.
     * Normally you will leave the first dimension at ONE_I.`
     * Between the curly braces {NUM}, Set the number of devices you need to initialize.
     * The max is by default set to 7. If you want to collect multiple datasets, then set
     * another dimension. This behavior is not support through cloud configuration
     * (only a single dataset is available), but it can be set here manually.
     */
    // deviceAggregateCounts[ONE_I] = {ONE};
    // deviceAggregateCounts[ONE_I] = {FIVE}; //{FOUR}; // set the number of devices here
    // // deviceAggregateCounts[TWO_I] = {ONE};
    // // the numerical N_I values a indexes from 0, 1, 2 ... n
    // // unless others datasets are needed. Most values will only needs the
    // // ONE_I for the first dimension.
    // this->devices[ONE_I][ONE_I] = new VideoCapture(&boots);

    // // all weather
    // deviceAggregateCounts[ONE_I] = {TWO};
    // this->devices[ONE_I][ONE_I] = new AllWeather(&boots, ONE_I);
    // // battery
    // this->devices[ONE_I][TWO_I] = new Battery();
    // this->devices[ONE_I][TWO_I] = new AllWeather(&boots, ONE_I);
}

//////////////////////////////
/// Public Functions
//////////////////////////////
bool DeviceManager::recommendReboot(unsigned int attempts)
{
    Utils::log("Connection Attempts For Radio Reboot", String(attempts));
    return attempts >= CONNECTION_MAX_ATTEMPT_THRESHOLD;
}

bool DeviceManager::recommendRadioSilence(unsigned int attempts)
{
    Utils::log("Connection Attempts For Radio Silence", String(attempts));
    return attempts >= CONNECTION_MIN_ATTEMPT_THRESHOLD && attempts < CONNECTION_MAX_ATTEMPT_THRESHOLD;
}
void DeviceManager::recommendMaintenance()
{
    if (onTrial() || ota.updating())
    {
        // A new image has one hour to get online, new settings half of it. Switching the radio off, or
        // restarting, would send a good one back just because coverage is poor. And it would end a download.
        return;
    }
    unsigned int attempts = Hyphen.connectionAttempts();
    if (recommendRadioSilence(attempts))
    {
        // storedRecords is left alone: zeroing it here meant that everything
        // stored during the outage stayed on the card until the next reboot.
        Utils::log("Entering Low Power Mode for Radio Silence", String(LOW_POWER_MODE_CHECK_INTERVAL));
        powerSaveMode = true;
        return radioDown(LOW_POWER_MODE_CHECK_INTERVAL);
    }
    // last ditch effort to reboot the system, knowing the records could see
    // at time drift of a few ms
    if (recommendReboot(attempts))
    {
        if (!Time.isSynced())
        {
            Utils::log("Time not synced, skipping reboot", "recommendMaintenance");
            // there's too much time drift if we haven't synced, resetting connection attempts
            return Hyphen.resetConnectionAttempts();
        }

        Hyphen.reset();
    }
}

/**
 * @public
 *
 * setSendInverval
 *
 * Cloud function for setting the send interval
 * @return void
 */
int DeviceManager::setSendInterval(String read)
{
    int val = (int)atoi(read.c_str());
    // we dont let allows less than one or greater than 15
    if (val < 1 || val > 15)
    {
        return 0;
    }
    Utils::log("CLOUD_REQUESTED_INTERVAL_CHANGE", "setting payload delivery for every " + String(val) + " minutes");
    buildSendInterval(val);
    return val;
}

/**
 * @public
 *
 * init
 *
 * Init function called at the device setup
 * @return void
 */
void DeviceManager::init()
{
    // apply delay to see the devices bootstrapping
    // in the serial console

    // First: HyphenConnect only takes so many functions, and without this one a
    // device could never be updated again.
    ota.setup();
    Hyphen.function("changeSettings", &DeviceManager::changeSettings, this);
    Blue.init(&Hyphen);
    Blue.provideDevices([this]()
                        {
        JsonDocument doc;
        JsonArray list = doc.to<JsonArray>();
        for (size_t i = 0; i < deviceAggregateCounts[ONE_I] && i < MAX_DEVICES; i++)
        {
            list.add(devicesString[i]);
        }
        String out;
        serializeJson(doc, out);
        return out; });
    // Storage.init();

    // Bounded connect retry with backoff. The previous code did `return init();`
    // on failure — unbounded recursion that grew the stack on every attempt and
    // eventually crashed a device with no radio, producing a reboot loop. Retry a
    // fixed number of times, then proceed offline: sensors still initialize and
    // buffer their readings, and loop()/the processor keep trying to (re)connect.
    // During init() the watchdog runs in automatic() (Ticker) mode, so the backoff
    // delays below do not starve the hardware watchdog.
    const uint8_t MAX_NET_ATTEMPTS = 5;
    for (uint8_t netAttempt = 1; !processor->init(); netAttempt++)
    {
        Serial.println("Failed to connect to the network");
        processor->disconnect();
        if (netAttempt >= MAX_NET_ATTEMPTS)
        {
            Utils::log("NETWORK_INIT", "proceeding offline after max attempts");
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(1000UL * netAttempt)); // linear backoff
    }

    Storage.init();
    Serial.println("BootStrapping");
    boots.init();
    Log.noticeln("ITERATING DEVICES");
    vTaskDelay(pdMS_TO_TICKS(2000));
    waitForTrue(&DeviceManager::isStrapped, this, 10000);
    // // if there are already default devices, let's process
    // // their init before we run the dynamic configuration
    iterateDevices(&DeviceManager::initCallback, this);
    Log.noticeln("Strapping DEVICES");
    // delay(2000);
    strapDevices();
    Log.noticeln("Setting Counts");
    // delay(2000);
    setParamsCount();
    Log.noticeln("Setting Cloud Functions");
    // delay(2000);
    setCloudFunctions();
    Log.noticeln("Clearing Array");
    // delay(2000);
    clearArray();
    // need a new way to do this
    storedRecords = Utils::storage.countEntries();
    // vTaskDelay(pdMS_TO_TICKS(2000));
    // Serial.println("Stored Records: " + String(storedRecords));
}

/**
 * @public
 *
 * setReadCount
 *
 * Sets the read count
 * @param unsigned int read_count
 * @return void
 */
void DeviceManager::setReadCount(unsigned int read_count)
{
    this->read_count = read_count;
}

/**
 * @public
 *
 * recommendedMaintence
 *
 * Is maintenance mode recommended based on the timestamps
 * and the number of failed parameters? Device has neither connected
 * to the cloud nor has sensor connected.
 * @return bool - true if we should go to maintenance mode
 */
bool DeviceManager::recommendedMaintence(uint8_t damageCount)
{
    if (!Time.hasTime())
    {
        return true;
    }
    uint8_t doubleCount = damageCount * 2;
    return doubleCount >= this->paramsCount;
}

/**
 * @public
 *
 * isNotPublishing
 *
 * It is not currently in publish mode
 * @return bool - true if a publish event can proceed
 */
bool DeviceManager::isNotPublishing()
{
    return !publishBusy;
}

/**
 * @public
 *
 * isNotReading
 *
 * It is not currently in read mode
 * @return bool - true if a read event can proceed
 */
bool DeviceManager::isNotReading()
{
    return !readBusy;
}

/**
 * @public
 *
 * clearArray
 *
 * Sends api request to clear devices storage arrays
 * @return void
 */
void DeviceManager::clearArray()
{
    iterateDevices(&DeviceManager::clearArrayCallback, this);
}

/**
 * @public
 *
 * loop
 *
 * runs off the main loop
 * @return void
 */
void DeviceManager::loop()
{
    if (ota.stalled()) // asked before the turn, because it may hang in the middle of its own
    {
        // The new image is not active yet, so this returns to the old one.
        Utils::log("OTA_STALLED", "update made no progress, restarting");
        Utils::reboot();
    }
    OTAUpdate::Turn turn(1000);
    if (!turn)
    {
        return; // the update is connecting, which can take a minute
    }
    if (ota.updating())
    {
        Blue.close(); // the update needs the memory
        ota.whileUpdating();
        processor->loop();
        measure(); // all the rest waits: it restarts the board, or needs the modem or the memory
        if (rebootEvent && ota.waiting())
        {
            process(); // somebody asked for it, and waiting can take long
        }
        return;
    }

    ota.loop();
    settingsChange.loop();
    if (settingsChange.hasNews())
    {
        boots.setHeartbeatTimer(true); // it says how the change went
    }
    position.loop();
    if (position.hasNews())
    {
        boots.setHeartbeatTimer(true); // it says where the board is
    }
    process();
    processor->loop();
    measure();
    processTimers();
    Blue.setRecords(storedRecords, lowPowerModeSet);
    Blue.loop();
}

//////////////////////////////
/// Private Functions
//////////////////////////////
/**
 * @public
 *
 * setParamsCount
 *
 * Counts the number of params that the system is collecting from
 * all of the initialized devices
 * @return void
 */
void DeviceManager::setParamsCount()
{
    paramsCount = 0; // this runs again for every added device
    iterateDevices(&DeviceManager::setParamsCountCallback, this);
}

/**
 * @private
 *
 * process
 *
 * This waits until there is a request
 * to reboot the system
 *
 * @return void
 */
void DeviceManager::process()
{
    if (cleanupPending && !onTrial() && hyphen::timing::timedOut(cleanupRequestedMs, millis(), CLEANUP_DELAY_MS))
    {
        rebootEvent = true;
    }
    if (!rebootEvent)
    {
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
    Utils::reboot();
}

/**
 * @private
 *
 * measure
 *
 * Reads the devices and sends what they say when it is time. Goes on during an update.
 *
 * @return void
 */
void DeviceManager::measure()
{
    boots.timers();
    if (boots.readTimerFun())
    {
        boots.setReadTimer(false);
        read();
    }

    if (boots.publishTimerFunc())
    {
        boots.setPublishTimer(false);
        publish();
    }
    iterateDevices(&DeviceManager::loopCallback, this);
}

/**
 * @private
 *
 * processTimers
 *
 * Checks the timers to see if they are ready for the various events
 *
 * @return void
 */
void DeviceManager::processTimers()
{
    // One that comes due without a connection waits for it, instead of being skipped.
    if (processor->hasHeartbeat() && boots.heartbeatTimerFunc() && processor->isConnected())
    {
        boots.setHeartbeatTimer(false);
        heartbeat();
    }

    if (boots.printMemoryFunc())
    {
        boots.printMem();
    }

    if (boots.checkOfflineReady())
    {
        runOfflineCheck();
    }
#ifdef HYPHEN_THREADED
    if (boots.isTimerUpdateReady())
    {
        boots.timeCheckPoll();
    }
#endif
}

void DeviceManager::runOfflineCheck()
{
    boots.resetOfflineCheck();
    // Serial.printf("Checking offline data %d %d \n");
    // it's not a perfect world, so we allow it to be negative
    // if we didn't account for the correct number of records
    if (lowPowerModeSet || storedRecords <= 0 || !isNotPublishing() || !processor->ready())
    {
        return;
    }
    Utils::log("Popping offline data", "number of records=" + String(storedRecords));
    popOfflineCollection();
}

/**
 * @private
 *
 * rebootRequest
 *
 * Cloud function that calls a reboot request
 * @param String read
 */
int DeviceManager::rebootRequest(String read)
{
    Utils::log("REBOOT_EVENT_REQUESTED", "Shutting down");
    rebootEvent = true;
    return 1;
}

/**
 * @private
 *
 * restoreDefaults
 *
 * Cloud function for resetting defaults
 *
 * @param String read
 *
 * @return void
 */
int DeviceManager::restoreDefaults(String read)
{
    Utils::log("RESTORING_DEVICE_DEFAULTS", read);
    this->processRestoreDefaults();
    return 1;
}

/**
 * @private
 *
 * restoreDefaults
 *
 * Calls the devices to restore their default values
 * should there be a request
 * @return void
 */
void DeviceManager::processRestoreDefaults()
{
    boots.restoreDefaults();
    iterateDevices(&DeviceManager::restoreDefaultsCallback, this);
}

/**
 * @private
 *
 * storePayload
 *
 * A payload need to be stored to a given memory card
 * @return void
 */
void DeviceManager::storePayload(String payload, String topic)
{
    const int added = Utils::storage.push(topic, payload);
    if (added >= 0)
    {
        storedRecords += added;
        return Utils::log("STORED_PAYLOAD", String(storedRecords));
    }
    Utils::log("ERROR_STORING_PAYLOAD", payload);
}

/**
 * @private
 *
 * heartbeat
 *
 * Publishes a heartbeach payload
 * @return void
 */
void DeviceManager::heartbeat()
{
    if (!processor->isConnected())
    {
        return;
    }
    String artery = blood->pump(position);
    Utils::log("SENDING_HEARTBEAT", artery);
    processor->compressPublish(processor->getHeartbeatTopic(), Utils::storage.sanitize(artery.c_str()));
}

/**
 * @private
 *
 * read
 *
 * API call to the devices to ask for a reading
 * @return void
 */
void DeviceManager::read()
{
    waitForTrue(&DeviceManager::isNotPublishing, this, 10000);
    readBusy = true;
    iterateDevices(&DeviceManager::setReadCallback, this);
    read_count++;
    if (read_count >= MAX_SEND_TIME)
    {
        setReadCount(0);
    }
    readBusy = false;
    Utils::log("READ_EVENT", "READCOUNT=" + String(read_count));
}

/**
 * @private
 *
 * read
 *
 * Wrapper to setup devices for publishing
 * @return void
 */
void DeviceManager::publish()
{
    // checkBootThreshold();
    if (!Time.hasTime())
    {
        Utils::log("Waiting for time sync", String(attempt_count));
        read_count = 0;
        return;
    }

    // Persist the synced clock periodically so a power loss / brownout can restore
    // a recent timestamp on next boot. Self-rate-limited; only writes authoritative
    // (cloud/NTP-synced) time.
    Time.storeTimeToPersist();

    waitForTrue(&DeviceManager::isNotReading, this, 10000);
    Utils::log("PUBLICATION_EVENT", "EVENT=" + processor->getPublishTopic(false));
    // waitFor(DeviceManager::isNotReading, 10000);
    publisher();
    read_count = 0;
}

/**
 * @private
 *
 * popOfflineCollection
 *
 * Asks the storage to pop off data stored while offline
 * @return void
 */
void DeviceManager::popOfflineCollection()
{
    switch (Utils::storage.popOneOffline())
    {
    case PayloadStore::Pop::SENT:
    case PayloadStore::Pop::DISCARDED:
        offlineReadErrors = 0;
        storedRecords--;
        break;
    case PayloadStore::Pop::KEPT:
        offlineReadErrors = 0;
        break;
    case PayloadStore::Pop::EMPTY:
        offlineReadErrors = 0;
        storedRecords = 0; // a wrong count would keep low-power mode from sleeping
        break;
    case PayloadStore::Pop::READ_ERROR:
        if (++offlineReadErrors >= MAX_OFFLINE_READ_ERRORS)
        {
            // Stop trying so that low-power mode can work again. The records stay
            // on the card and are counted again at the next boot.
            Utils::log("OFFLINE_STORE_UNREADABLE", "giving up until the next boot");
            offlineReadErrors = 0;
            storedRecords = 0;
        }
        break;
    }
}

/**
 * @private
 *
 * packagePayload
 *
 * Places the payload details in the header
 *
 * @param JSONBufferWriter *writer
 *
 * @return void
 */
void DeviceManager::packagePayload(JsonDocument &writer)
{
    writer["device"] = Hyphen.deviceID();
    writer["target"] = this->ROTATION;
    writer["date"] = Time.format(TIME_FORMAT_ISO8601_FULL);
    writer["__id"] = DeviceSecurity::makePayloadId(Hyphen.deviceID());
}

/**
 * @private
 *
 * getTopic
 *
 * Returns the publication topic based on maintenance count
 *
 * @param uint8_t maintenanceCount
 *
 * @return bool
 */
bool DeviceManager::checkMaintenance(uint8_t maintenanceCount)
{
    bool recommended = recommendedMaintence(maintenanceCount);
    bool inMaintenance = boots.hasMaintenance();
    bool maintenance = recommended || inMaintenance;
    return maintenance;
}

/**
 * @private
 *
 * getTopic
 *
 * Returns the publication topic based on maintenance count
 *
 * @param uint8_t maintenanceCount
 *
 * @return String
 */
String DeviceManager::getTopic(bool maintenance)
{
    return processor->getPublishTopic(maintenance);
}

/**
 * @private
 *
 * payloadWriter
 *
 * Wraps the json buffer into a string
 *
 * @return String
 */
String DeviceManager::payloadWriter(uint8_t &maintenanceCount)
{

    // size_t bufferSize = getBufferSize();
    JsonDocument doc;
    packagePayload(doc);
    String payloadId = doc["__id"] | "";
    for (size_t i = 0; i < this->deviceCount; i++)
    {
        String name = "payload" + (i > 0 ? "-" + String(i) : "");
        JsonObject payload = doc[name].to<JsonObject>();
        // payload.begin();
        size_t size = this->deviceAggregateCounts[i];
        for (size_t j = 0; j < size; j++)
        {
            this->devices[i][j]->publish(payload, attempt_count, payloadId);
            maintenanceCount += this->devices[i][j]->maintenanceCount();
        }
        // payload.end();
    }
    String output;
    serializeJson(doc, output);
    Utils::log("MAINTENANCE_COUNT", StringFormat("%s", String(maintenanceCount)));
    return output;
}

void DeviceManager::toggleRadio(int lowPowerMode)
{
    if (lowPowerMode == 0)
    {
        return;
    }

    if (lowPowerModeSet && boots.lowPowerCheck())
    {
        Utils::log("LOW_POWER_MODE", "radioUp");
        radioUp();
    }
    else if (processor->ready() && !lowPowerModeSet && storedRecords <= 0 && lowPowerMode > 0)
    {
        Utils::log("LOW_POWER_MODE", "radioDown");
        storedRecords = 0;
        radioDown(lowPowerMode);
    }
}

float DeviceManager::solarPower()
{
    return FuelGauge.getSolarVCell();
}
float DeviceManager::batteryPower()
{
    return FuelGauge.getNormalizedSoC();
}

void DeviceManager::autoLowPowerMode()
{
    /*
     * Check power conditions to see if we can turn off the radio
     */
    int powerDownTimeInMinutes = lowPowerModeSet ? -1 : 0;
    float solarV = solarPower();
    Utils::log("AUTO_LOW_POWER_MODE", "solarV=" + String(solarV));
    // 2) if strong solar or battery, stay always on
    if (solarV >= 17.0f)
    {
        return toggleRadio(powerDownTimeInMinutes);
    }

    if (!FuelGauge.batteryPresent())
    {
        // No answer from the gauge reads as 0%, which used to switch the radio off
        // for an hour at a time on a perfectly healthy battery.
        Utils::log("AUTO_LOW_POWER_MODE", "no battery gauge, staying online");
        return toggleRadio(powerDownTimeInMinutes);
    }

    float batteryPct = batteryPower();
    Utils::log("AUTO_LOW_POWER_MODE", "batteryPct=" + String(batteryPct));

    if (batteryPct > 80.0f)
    {
        return toggleRadio(powerDownTimeInMinutes);
    }

    if (batteryPct <= 80.0f && batteryPct > 60.0f)
        powerDownTimeInMinutes = 5;
    else if (batteryPct <= 60.0f && batteryPct > 40.0f)
        powerDownTimeInMinutes = 10;
    else if (batteryPct <= 40.0f && batteryPct > 20.0f)
        powerDownTimeInMinutes = 15;
    else if (batteryPct <= 20.0f && batteryPct > 10.0f)
        powerDownTimeInMinutes = 20;
    else if (batteryPct <= 10.0f && batteryPct > 0.0f)
        powerDownTimeInMinutes = 25;
    else if (batteryPct <= 0.0f)
        powerDownTimeInMinutes = 60; // if battery is dead, we can turn off the radio for 60 minutes

    Utils::log("AUTO_LOW_POWER_MODE", "powerDownTimeInMinutes=" + String(powerDownTimeInMinutes));
    // 4) toggle the radio off for that many minutes
    toggleRadio(powerDownTimeInMinutes);
}

void DeviceManager::offlineModeCheck()
{
    if (ota.updating())
    {
        return; // the radio has to stay on
    }
    int lowPowerMode = boots.getLowPowerModeTime();
    Utils::log("LOW_POWER_MODE", "TIME=" + String(lowPowerMode) + ", records=" + String(storedRecords) + ", powerSave=" + String(powerSaveMode) + ", offlineCheck=" + String(boots.lowPowerCheck()));
    // if we are in power save mode generally due to connectivity issues, check to see if we can exit
    if (powerSaveMode && boots.lowPowerCheck())
    {
        Utils::log("Exiting Low Power Mode", "radioUp");
        return radioUp();
    }

    if (lowPowerMode == 0)
    {
        return;
    }
    else if (lowPowerMode == -1)
    {
        // this is an auto mode
        return autoLowPowerMode();
    }

    // here we check to see if the device is ready to turn off the radio
    toggleRadio(lowPowerMode);
}

/**
 * @private
 *
 * publisher
 *
 * Gathers all data and sends to the processor the returned content
 * @return void
 */
void DeviceManager::publisher()
{
    // storage.bridgeSpi();
    publishBusy = true;
    // attempt_count = 0;
    uint8_t maintenanceCount = 0;
    String result = payloadWriter(maintenanceCount);
    bool maintenance = checkMaintenance(maintenanceCount);
    String topic = getTopic(maintenance);
    bool success = false;
    Utils::log("LOW POWER MODE", String(lowPowerModeSet));

    if (!lowPowerModeSet)
    {
        success = processor->deliver(topic, Utils::storage.sanitize(result));
        Utils::log("PUBLISHING STATUS", String(success));
    }

    if (success)
    {
        // End-to-end progress: refresh the watchdog's productivity backstop so a
        // healthy device is never power-cycled by it.
        Watchdog.productive();
    }
    Blue.payload(topic, result, success);

    // Stored whether or not it is flagged as maintenance: with one broken sensor
    // the flag used to throw away the good sensors' readings while offline, and
    // skipped the radio recovery below.
    if (success == false || lowPowerModeSet)
    {
        Utils::log("SENDING PAYLOAD FAILED. Storing", result);
        storePayload(result, topic);
        if (!lowPowerModeSet)
        {
            recommendMaintenance();
        }
    }
    clearArray();
    ROTATION++;
    offlineModeCheck();
    publishBusy = false;
}

/**
 * @private
 *
 * buildSendInterval
 *
 * Called from a cloud function for setting up the timing mechanism
 * @return void
 */
void DeviceManager::buildSendInterval(int interval)
{
    setReadCount(0);
    clearArray();
    boots.buildSendInterval(interval);
}

/**
 * @private
 *
 * loopCallback
 *
 * Calls the device loop function during the iteration loop
 *
 * @return void
 *
 */
void DeviceManager::loopCallback(Device *device)
{
    device->loop();
}

/**
 * @private
 *
 * setParamsCountCallback
 *
 * Calls the device paramCount function during the iteration loop
 *
 * @return void
 *
 */
void DeviceManager::setParamsCountCallback(Device *device)
{
    uint8_t count = device->paramCount();
    this->paramsCount += count;
}

/**
 * @private
 *
 * restoreDefaultsCallback
 *
 * Calls the device restoreDefaults function during the iteration loop
 *
 * @return void
 *
 */
void DeviceManager::restoreDefaultsCallback(Device *device)
{
    device->restoreDefaults();
}

/**
 * @private
 *
 * initCallback
 *
 * Calls the device init function during the iteration loop
 *
 * @return void
 *
 */
void DeviceManager::initCallback(Device *device)
{
    device->init();
}

/**
 * @private
 *
 * clearArrayCallback
 *
 * Calls the device clear function during the iteration loop
 *
 * @return void
 *
 */
void DeviceManager::clearArrayCallback(Device *device)
{
    device->clear();
}

/**
 * @private
 *
 * setReadCallback
 *
 * Calls the device read function during the iteration loop
 *
 * @return void
 *
 */
void DeviceManager::setReadCallback(Device *device)
{
    device->read();
}

/**
 * @private
 *
 * isStrapped
 *
 * Checkts to see if bootstrap is finished bootstrapping
 *
 * @return void
 *
 */
bool DeviceManager::isStrapped()
{
    return this->boots.isStrapped();
}

/**
 * @private
 *
 * iterateDevices
 *
 * Iterates through all the devices and calls the supplied callback
 *
 * @return void
 *
 */
void DeviceManager::iterateDevices(void (DeviceManager::*iter)(Device *d), DeviceManager *binding)
{
    for (size_t i = 0; i < this->deviceCount; i++)
    {
        size_t size = this->deviceAggregateCounts[i];
        for (size_t j = 0; j < size; j++)
        {
            (binding->*iter)(this->devices[i][j]);
        }
    }
}

/**
 * @private
 *
 * waitForTrue
 *
 * Similie to particle's waitFor function but want it working with
 * member functions.
 *
 * @param bool() function - the function that needs to been called
 * @param unsigned long time - to wait for
 *
 * @return bool
 *
 */
bool DeviceManager::waitForTrue(bool (DeviceManager::*func)(), DeviceManager *binding, unsigned long time)
{
    // Rollover-safe, non-busy poll. The previous check `(millis() - time) < then`
    // underflowed in unsigned math and returned immediately during the first
    // `time` ms after boot (exactly when init() uses it) and around the ~49.7-day
    // millis() rollover. See src/resources/utils/timing.h + test_timing.
    const uint32_t start = millis();
    while (!hyphen::timing::timedOut(start, millis(), (uint32_t)time))
    {
        if ((binding->*func)())
        {
            return true;
        }
        coreDelay(1); // yield so the watchdog/IDLE task and other cores breathe
    }
    return (binding->*func)(); // final check at the deadline
}

/**
 * @private
 *
 * setCloudFunctions
 *
 * sets the cloud functions from particle
 *
 * @return void
 *
 */
void DeviceManager::setCloudFunctions()
{
    Hyphen.function("setPublicationInterval", &DeviceManager::setSendInterval, this);
    Hyphen.function("restoreDefaults", &DeviceManager::restoreDefaults, this);
    Hyphen.function("reboot", &DeviceManager::rebootRequest, this);
    Hyphen.function("addDevice", &DeviceManager::addDevice, this);
    Hyphen.function("removeDevice", &DeviceManager::removeDevice, this);
    Hyphen.function("showDevices", &DeviceManager::showDevices, this);
    Hyphen.function("clearAllDevices", &DeviceManager::clearAllDevices, this);
    Hyphen.function("setApn", &DeviceManager::setApn, this);
    Hyphen.function("getPosition", &DeviceManager::getPosition, this);
    Hyphen.function("setSimPin", &DeviceManager::setSimPin, this);
    Hyphen.function("setWifi", &DeviceManager::setWifi, this);
    messagePack = Hyphen.packs();
    Hyphen.function("setMessagePack", &DeviceManager::setMessagePack, this);
    Hyphen.variable("messagePack", &messagePack);
}

// 1 sends MessagePack, 0 sends JSON. The server needs version 2.0.2 of the API.
int DeviceManager::setMessagePack(String value)
{
    value.trim();
    if ((value != "0" && value != "1") || !Hyphen.pack(value == "1"))
    {
        return -1;
    }
    messagePack = value == "1";
    return 1;
}

int DeviceManager::setWifi(String value)
{
    int separatorIndex = value.indexOf('|');
    String ssid = "";
    String password = "";
    if (separatorIndex != -1)
    {
        ssid = value.substring(0, separatorIndex);
        password = value.substring(separatorIndex + 1);
    }
    else
    {
        return 0;
    }
    // The library casts whatever connection it finds to WiFi, which corrupts memory
    // on a cellular-only build. -1 = this build has no WiFi.
    ConnectionManager &connections = Hyphen.hyConnect().getConnectionManager();
    if (connections.getConnection(ConnectionClass::WIFI).getClass() != ConnectionClass::WIFI)
    {
        Utils::log("SET_WIFI", "this firmware was built without WiFi");
        return -1;
    }
    return connections.addWifiNetwork(ssid.c_str(), password.c_str());
}
// WiFi, APN and so on. The board tries them and goes back by itself when they don't work,
// see system/settings-change.h.
int DeviceManager::changeSettings(String value)
{
    return settingsChange.onOrder(value, ota.updating() || ota.trialRunning());
}
// The APN alone, for the app: a board with a wrong one is offline, so nobody can reach it
// any other way. The answers are those of changeSettings.
int DeviceManager::setApn(String value)
{
    return settingsChange.onValue("apn", value, ota.updating() || ota.trialRunning());
}
// Looks for the place of the board and sends it with the next heartbeat.
int DeviceManager::getPosition(String)
{
    return position.start(ota.updating());
}
int DeviceManager::setSimPin(String value)
{
    ConnectionManager &connections = Hyphen.hyConnect().getConnectionManager();
    if (connections.getConnection(ConnectionClass::CELLULAR).getClass() != ConnectionClass::CELLULAR)
    {
        Utils::log("SET_SIM_PIN", "this firmware was built without cellular");
        return -1;
    }
    WatchdogClass::Busy busy(Watchdog); // restarts the modem
    return Hyphen.hyConnect().getConnectionManager().updateSimPin(value.c_str());
}

/**
 * @private
 *
 * clearDeviceString
 *
 * Clears the device  string array
 *
 * @return size_t
 *
 */
void DeviceManager::clearDeviceString()
{
    for (uint8_t i = 0; i < MAX_DEVICES; i++)
    {
        devicesString[i] = "";
    }
}

void DeviceManager::radioUp()
{
    if (!lowPowerModeSet)
    {
        return;
    }
    powerSaveMode = false;
    lowPowerModeSet = false;
    boots.resetPowerCheck();
    WatchdogClass::Busy busy(Watchdog);
    Hyphen.connectionOn();
}
void DeviceManager::radioDown(int lowPowerMode)
{
    if (lowPowerModeSet || lowPowerMode == 0)
    {
        return;
    }
    lowPowerModeSet = true;
    boots.applyLowPowerMode(lowPowerMode);
    WatchdogClass::Busy busy(Watchdog);
    Hyphen.connectionOff();
}

/**
 * @private
 *
 * clearAllDevice
 *
 * Clears the device table and Persistence data
 *
 * @return size_t
 *
 */
int DeviceManager::clearAllDevices(String value)
{
    if (!value.equals("DELETE"))
    {
        return -1;
    }
    Utils::log("DEVICE_CLEARING_EVENT_WAS_CALLED", "clearing all data and values");
    boots.haultPublication();
    deviceAggregateCounts[ONE_I] = 0;
    clearDeviceString();
    clearArray();
    setReadCount(0);
    boots.clearDeviceConfigArray();
    for (uint8_t i = 0; i < MAX_DEVICES; i++)
    {
        // without this every device came back at the next boot
        boots.storeDevice("", i);
    }
    boots.resumePublication();
    scheduleCleanupReboot();
    return 1;
}

/**
 * @private
 *
 * countDeviceType
 *
 * Counts the number of active devices with a current device tag
 *
 * @return size_t
 *
 */
size_t DeviceManager::countDeviceType(String deviceName)
{
    size_t count = 0;
    for (uint8_t i = 0; i < MAX_DEVICES; i++)
    {
        String device = devicesString[i];
        if (device.startsWith(deviceName))
        {
            count++;
        }
    }
    return count;
}

/**
 * @private
 *
 * violatesDeviceRules
 *
 * Checks the device string to see if it can process a request
 * to add the additional device
 *
 * @return bool
 *
 */
bool DeviceManager::violatesDeviceRules(String value)
{
    bool violation = true;
    // stored in a fixed-size field, including the terminating zero
    if (value.length() >= DEVICE_BYTE_BUFFER_SIZE)
    {
        return violation;
    }
    // if it already contains the device.
    if (Utils::containsValue(devicesString, MAX_DEVICES, value) > -1)
    {
        return violation;
    }
    // get the config details
    String configurationStore[CONFIG_STORAGE_MAX];
    // put it into an array
    config.loadConfigurationStorage(value, configurationStore, CONFIG_STORAGE_MAX);
    String deviceName = configurationStore[DEVICE_NAME_INDEX];
    // if we have no device of this type, fail it
    int deviceIndex = config.getEnumIndex(deviceName);
    if (deviceIndex == -1)
    {
        return violation;
    }
    const char *reason = config.refusal(configurationStore, true);
    if (reason != nullptr)
    {
        Utils::log("DEVICE_REFUSED " + value, reason);
        return violation;
    }
    /**
     * We count the number and make sure there aren't too many
     */
    size_t occurrences = countDeviceType(deviceName);

    if (config.violatesOccurrences(deviceName, occurrences))
    {
        return violation;
    }
    return !violation;
}

/**
 * @private
 *
 * addDevice
 *
 * sets the cloud functions from particle
 *
 * @param String - value from the cloud function
 *
 * @return void
 *
 */
int DeviceManager::addDevice(String value)
{
    if (Utils::containsValue(devicesString, MAX_DEVICES, value) != -1)
    {
        return DEVICES_ALREADY_INSTANTIATED;
    }
    else if (this->deviceAggregateCounts[ONE_I] >= MAX_DEVICES)
    {
        return DEVICES_AT_MAX;
    }
    else if (violatesDeviceRules(value))
    {
        return DEVICES_VIOLATES_RULES;
    }
    else if (cleanupPending && !boots.hasSettingsSlot())
    {
        // The removed device holds its slot until the restart. Added now, the new
        // one would find none and lose its calibration at every boot.
        Utils::log("DEVICE_REFUSED " + value, "add it again after the restart");
        return DEVICES_RESTART_PENDING;
    }

    // false: also clear the reading buffers, a new sensor's are uninitialized
    int valid = applyDevice(config.addDevice(value, &boots), value, false);
    if (valid == 0)
    {
        return DEVICE_FAILED_TO_INSTANTIATE;
    }
    setParamsCount();
    boots.storeDevice(value, valid - 1);
    return valid;
}

/**
 * @private
 *
 * resetDeviceIndex
 *
 * Clears a device at a specific index
 *
 * @param int index
 *
 * @return void
 *
 */
void DeviceManager::resetDeviceIndex(size_t index)
{
    devices[ONE_I][index] = new Device(); // not deleted, see removeDevice()
    devicesString[index] = "";
    boots.storeDevice("", index);
}

/**
 * @private
 *
 * copyDevicesFromIndex
 *
 * Moves the device list from the current index to next index
 *
 * @param String - value from the cloud function
 *
 * @return int
 *
 */
void DeviceManager::copyDevicesFromIndex(int index)
{
    const size_t last = deviceAggregateCounts[ONE_I] - 1;
    for (size_t i = index; i < last; i++)
    {
        devices[ONE_I][i] = devices[ONE_I][i + 1];
        devicesString[i] = devicesString[i + 1];
        boots.storeDevice(devicesString[i], i);
    }
    resetDeviceIndex(last);
}

/**
 * @private
 *
 * scheduleCleanupReboot
 *
 * A removed device can't be freed while running: its cloud functions, pin
 * interrupt or background task would go on using the memory. So the object is
 * left alone and the board restarts shortly after, which gives the reply time to
 * go out and lets several removals share one restart.
 *
 * @return void
 */
void DeviceManager::scheduleCleanupReboot()
{
    cleanupPending = true;
    cleanupRequestedMs = millis();
    Utils::log("DEVICE_REMOVED", "restarting shortly to release it");
}

/**
 * @private
 *
 * setCloudFunctions
 *
 * sets the cloud functions from particle
 *
 * @param String - value from the cloud function
 *
 * @return int
 *
 */
int DeviceManager::removeDevice(String value)
{
    Utils::log("DEVICE_REMOVAL_EVENT_CALLED", value);
    int valid = Utils::containsValue(devicesString, MAX_DEVICES, value);
    // An empty name matches the first free slot, and removing that dropped the
    // last real device from the list.
    if (value.equals("") || valid >= (int)deviceAggregateCounts[ONE_I])
    {
        return -1;
    }
    if (valid > -1)
    {
        boots.haultPublication();
        setReadCount(0);
        copyDevicesFromIndex(valid);
        deviceAggregateCounts[ONE_I]--;
        clearArray();
        setParamsCount();
        boots.resumePublication();
        scheduleCleanupReboot();
    }
    return valid;
}

/**
 * @private
 *
 * publishDeviceList
 *
 * sends a list of devices via the processor
 *
 * @return bool
 *
 */
bool DeviceManager::publishDeviceList()
{
    JsonDocument doc;
    packagePayload(doc);
    JsonObject payload = doc["payload"].to<JsonObject>();

    for (size_t i = 0; i < MAX_DEVICES; i++)
    {
        String d = devicesString[i];
        payload[String(i)] = d;
    }

    String output;
    serializeJson(doc, output);
    return processor->publish(AI_DEVICE_LIST_EVENT, Utils::storage.sanitize(output).c_str());
}

/**
 * @private
 *
 * showDevices
 *
 * Pulls the devices and sends the payload over the processor
 * @param String - value from the cloud function
 *
 * @return int
 *
 */
int DeviceManager::showDevices(String value)
{
    int valid = publishDeviceList() ? 1 : 0;
    return valid;
}

/**
 * @private
 *
 * strapDevices
 *
 * Pulls the devices from bootstraps EPROM
 *
 * @return void
 */
void DeviceManager::strapDevices()
{
    String stored[MAX_DEVICES];
    boots.strapDevices(stored);
    clearDeviceString();
    for (uint8_t i = 0; i < MAX_DEVICES; i++)
    {
        String device = stored[i];
        Utils::log("BOOTSTRAPPING_DEVICE_________________________", device);
        if (!device.equals(""))
        {
            Device *driver = config.addDevice(device, &boots);
            if (driver == NULL)
            {
                // Keep its place with a do-nothing device. Skipping it shifted all
                // later devices against their stored positions, and the next add or
                // remove then changed the wrong one.
                Utils::log("BOOTSTRAPPING_DEVICE_INACTIVE", device);
                driver = new Device();
            }
            applyDevice(driver, device, true);
        }
        Utils::log("_____________________________________________", "\n");
    }
    boots.registrationDone();
}

/**
 * @private
 *
 * applyDevice
 *
 * Adds the device to the scope
 *
 * @return void
 *
 */
int DeviceManager::applyDevice(Device *device, String deviceString, bool startup)
{
    // we also need to make sure it's cool with the rules
    if (device == NULL)
    {
        return Utils::log("BOOTSTRAPPING_DEVICE_FAILED", deviceString, 0);
    }

    boots.haultPublication();
    // we should clear the devices since we are resetting the clocks
    // We are only working with the first dimension
    this->devices[ONE_I][deviceAggregateCounts[ONE_I]] = device;
    // Run the init function
    this->devices[ONE_I][deviceAggregateCounts[ONE_I]]->init();
    // Set the device name
    this->devicesString[deviceAggregateCounts[ONE_I]] = deviceString;
    // Increment Count
    this->deviceAggregateCounts[ONE_I]++;
    if (!startup)
    {
        this->clearArray();
    }
    setReadCount(0);
    boots.resumePublication();
    return this->deviceAggregateCounts[ONE_I];
}

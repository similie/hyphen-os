#include "flow-meter.h"
#include "resources/utils/sensor_math.h"
#include "resources/utils/timing.h"

FlowMeter::~FlowMeter()
{
}

FlowMeter::FlowMeter()
{
    pulseCount = 0;
}

FlowMeter::FlowMeter(Bootstrap *boots)
{
    pulseCount = 0;
    this->boots = boots;
    clear();
}

FlowMeter::FlowMeter(Bootstrap *boots, int sendIdentity)
{
    pulseCount = 0;
    this->boots = boots;
    this->sendIdentity = sendIdentity;
    clear();
}

FlowMeter::FlowMeter(Bootstrap *boots, int sendIdentity, int readPin)
{
    pulseCount = 0;
    this->flowPin = readPin;
    this->boots = boots;
    this->sendIdentity = sendIdentity;
    clear();
}

String FlowMeter::name()
{
    return this->deviceName;
}

void FlowMeter::restoreDefaults()
{
}

void FlowMeter::init()
{
    instantated = true;
    setDeviceAddress();
    setLifeTimeFlow();
    setConfiguration();
    setListeners();
    configurePin();
}

void FlowMeter::publish(JsonObject &writer, uint8_t attempt_count, const String &payloadId)
{
    // removeInterrupt();
    for (size_t i = 0; i < PARAM_LENGTH; i++)
    {
        String param = getParamName(i);
        switch (i)
        {
        case c_flow:
            writer[utils.stringConvert(param)] = currentFlow;
            break;
        case t_flow:
            writer[utils.stringConvert(param)] = totalMilliLitres;
            break;
        }
    }
    setFlow();
}

void FlowMeter::read()
{
}

void FlowMeter::loop()
{
    processRead();
}

void FlowMeter::clear()
{
    currentFlow = 0;
    // setInterrupt();
}

void FlowMeter::print()
{
    // Print the flow rate for this second in litres / minute

    Serial.print("Flow rate: ");
    Serial.print(flowRate); // Print the integer part of the variable
    Serial.print("L/min");
    Serial.print("\t"); // Print tab space

    // Print the cumulative total of litres flowed since starting
    Serial.print("Output Liquid Quantity: ");
    Serial.print(currentFlow);
    Serial.print("mL");

    Serial.print("\t"); // Print tab space
    Serial.print(totalMilliLitres);
    Serial.print("mL");

    Serial.print("\t"); // Print tab space
    Serial.print(totalMilliLitres / 1000);
    Serial.println("L");
}

size_t FlowMeter::buffSize()
{
    return 60;
}

uint8_t FlowMeter::paramCount()
{
    return 4;
}

uint8_t FlowMeter::maintenanceCount()
{
    return 0;
}

void FlowMeter::setPin(int pin)
{
    flowPin = pin;
}

void FlowMeter::configurePin()
{
    // writing HIGH to an input enables the pull-up on AVR boards, but not here
    pinMode(getPin(), INPUT_PULLUP);
    lastTime = millis();
    setInterrupt();
}

///////////////////////////
/// Privates
///////////////////////////

void FlowMeter::setConfiguration()
{
    FlowStruct storage = getProm();
    if (!Utils::validConfigIdentity(storage.version))
    {
        return;
    }

    if (storage.calibrationDifference != 0 && storage.calibrationDifference < 200 && !isnan(storage.calibrationDifference))
    {
        calibrationDifference = storage.calibrationDifference;
    }

    if (storage.calibrationFactor != 0 && storage.calibrationFactor < 200 && !isnan(storage.calibrationFactor))
    {
        calibrationFactor = storage.calibrationFactor;
    }
}

/**
 * @private
 *
 * getPin
 *
 * Gets the configured pin
 *
 * @return int
 */
int FlowMeter::getPin()
{
    return this->flowPin;
}

void FlowMeter::setLifeTimeFlow()
{
    totalMilliLitres = getToltalFlowMiliLiters();
}

/**
 *
 *
 */
void FlowMeter::setInterrupt()
{
    if (!instantated)
    {
        return;
    }
    attachInterruptArg(getPin(), pulseCounter, this, FALLING);
}

// Reads and clears the counter in one step. Interrupts stay attached: detaching
// them for every calculation lost the pulses that arrived meanwhile.
uint32_t FlowMeter::takePulses()
{
    portENTER_CRITICAL(&pulseMux);
    const uint32_t pulses = pulseCount;
    pulseCount = 0;
    portEXIT_CRITICAL(&pulseMux);
    return pulses;
}

void FlowMeter::processRead()
{
    const uint32_t now = millis();
    const uint32_t elapsed = hyphen::timing::elapsed(lastTime, now);
    if (elapsed <= 1000) // Only process counters once per second
    {
        return;
    }
    lastTime = now;
    const uint32_t pulses = takePulses();
    const float hz = hyphen::sensor::pulsesPerSecond(pulses, elapsed);
    if (hz >= FLOW_METER_MAX_HZ)
    {
        Utils::log("FLOW_METER_DISCONNECT", appendIdentity() + " " + String(hz) + " Hz, limit " + String(FLOW_METER_MAX_HZ));
        return;
    }

    countIteration++;
    // The loop can be held up for many seconds by the network, and those used to be
    // booked as a single one.
    const float volume = hyphen::sensor::flowMillilitres(pulses, elapsed, calibrationFactor, calibrationDifference);
    flowRate = volume * 60.0f / elapsed; // mL per ms -> litres per minute
    unbookedMilliLitres += volume;
    const unsigned long whole = (unsigned long)unbookedMilliLitres;
    unbookedMilliLitres -= whole;
    currentFlow += whole;
    totalMilliLitres += whole;
    if (pulses > 0)
    {
        print();
    }
}

void FlowMeter::removeInterrupt()
{
    detachInterrupt(getPin());
}

/**
 * @private
 *
 * getProm
 *
 * Returns the wl configuration structure
 *
 * @return WlDevice
 */
FlowStruct FlowMeter::getProm()
{
    FlowStruct prom = {};
    if (saveAddressForFlow == -1)
    {
        return prom;
    }
    Persist.get(saveAddressForFlow, prom);
    return prom;
}

int FlowMeter::clearTotalCount(String val)
{
    if (!val.equals("DELETE"))
    {
        return 0;
    }
    FlowStruct flow = getProm();
    flow.totalMilliLitres = 0;
    saveConfig(flow);
    totalMilliLitres = 0;
    return 1;
}
/**
 * @private
 *
 * setCalibration
 *
 * Cloud function for setting the calibration value
 * @param String read - payload from the particle API
 *
 * @return int
 */
int FlowMeter::setCalibrationFactor(String read)
{
    double val = Utils::parseCloudFunctionDouble(read, uniqueName());
    if (val == 0)
    {
        return 0;
    }

    calibrationFactor = val;

    FlowStruct storage = getProm();
    storage.calibrationFactor = calibrationFactor;
    saveConfig(storage);
    return 1;
}
/**
 * @private
 *
 * setCalibration
 *
 * Cloud function for setting the calibration value
 * @param String read - payload from the particle API
 *
 * @return int
 */
int FlowMeter::setCalibrationDifference(String read)
{
    double val = Utils::parseCloudFunctionDouble(read, uniqueName());
    if (val == 0)
    {
        return 0;
    }

    calibrationDifference = val;

    FlowStruct storage = getProm();
    storage.calibrationDifference = calibrationDifference;
    saveConfig(storage);
    return 1;
}

/**
 * @private
 *
 * saveConfig
 *
 * @param WLStruct storage - the config payload needing storage
 *
 * @return void
 */
void FlowMeter::saveConfig(FlowStruct storage)
{
    if (saveAddressForFlow == -1)
    {
        return;
    }
    storage.version = 1;
    Persist.put(saveAddressForFlow, storage);
}

void FlowMeter::setFlow()
{
    FlowStruct storage = getProm();
    if (storage.totalMilliLitres == totalMilliLitres)
    {
        return;
    }
    storage.totalMilliLitres = totalMilliLitres;
    storage.calibrationDifference = calibrationDifference;
    storage.calibrationFactor = calibrationFactor;
    saveConfig(storage);
}

unsigned long FlowMeter::getToltalFlowMiliLiters()
{
    FlowStruct storage = getProm();
    if (!Utils::validConfigIdentity(storage.version))
    {
        return 0;
    }
    return storage.totalMilliLitres;
}

void FlowMeter::setListeners()
{
    String appendage = appendIdentity();
    Hyphen.function("setCalibrationFactor" + appendage, &FlowMeter::setCalibrationFactor, this);
    Hyphen.function("setCalibrationDifference" + appendage, &FlowMeter::setCalibrationDifference, this);
    Hyphen.function("clearTotalFlow" + appendage, &FlowMeter::clearTotalCount, this);

    Hyphen.variable("getCalibrationFactor" + appendage, &calibrationFactor);
    Hyphen.variable("getCalibrationDifference" + appendage, &calibrationDifference);
}

void FlowMeter::setIdentity(int identity)
{
    sendIdentity = identity;
}

/**
 * @private
 *
 * appendIdentity
 *
 * If there is an integer identity, it concatenates the id as a string
 *
 * @return String
 */
String FlowMeter::appendIdentity()
{
    return this->hasSerialIdentity() ? String(this->sendIdentity) : "";
}

/**
 * @private
 *
 * uniqueName
 *
 * If there is an integer identity, it concats the id with the name, otherwise
 * it simply returns the given name
 *
 * @return String
 */
String FlowMeter::uniqueName()
{
    if (this->hasSerialIdentity())
    {
        return this->name() + String(this->sendIdentity);
    }
    return this->name();
}

String FlowMeter::getParamName(size_t index)
{
    String param = valueMap[index];
    if (this->hasSerialIdentity())
    {
        return param + StringFormat("_%d", sendIdentity);
    }
    return param;
}

/**
 * @private
 *
 * restoreDefaults
 *
 * Restores the default values
 *
 * @return void
 */
bool FlowMeter::hasSerialIdentity()
{
    return utils.hasSerialIdentity(this->sendIdentity);
}

void FlowMeter::setDeviceAddress()
{
    saveAddressForFlow = boots->registerAddress(this->uniqueName(), sizeof(FlowStruct));
    Utils::log("FLOW_METER_BOOTSTRAP_ADDRESS", String(saveAddressForFlow));
}

/**
 *
 *
 */

void IRAM_ATTR FlowMeter::pulseCounter(void *arg)
{
    FlowMeter *instance = static_cast<FlowMeter *>(arg);
    if (instance == nullptr)
    {
        return;
    }
    portENTER_CRITICAL_ISR(&instance->pulseMux);
    instance->pulseCount++;
    portEXIT_CRITICAL_ISR(&instance->pulseMux);
}
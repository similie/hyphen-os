#include "configurator.h"
#include "resources/utils/pin_policy.h"

/**
 * Deconstructor
 *
 * */
Configurator::~Configurator()
{
}
/**
 * Constructor
 *
 * */
Configurator::Configurator()
{
}

/**
 * @public
 *
 * noIdentity
 *
 * Checks to see if the payload comes without an identity of if that is
 * required
 *
 * @param String configurationStore
 * @param int index - the enum index
 *
 * @return Device *
 *
 */
bool Configurator::noIdentity(String configurationStore[], int index)
{
    String identity = configurationStore[DEVICE_IDENTITY_INDEX];
    bool noIdentity = identity.equals("");
    // these are device that don't need a config param
    if (noIdentity && (index == rain_gauge || index == gps_device || index == battery))
    {
        noIdentity = false;
    }
    else
    {
        int number = parseIdentity(identity);
        noIdentity = isnan(number);
    }
    return noIdentity;
}

/**
 * @public
 *
 * violagesOccurances
 *
 * We only want a certain number of specific devices attached
 *
 * @param String value
 * @param int occurances
 *
 * @return bool - does it violate
 *
 *
 */
bool Configurator::violatesOccurrences(String value, int occurs)
{
    int index = getEnumIndex(value);
    switch (index)
    {
    case all_weather:
        return occurs > 1;
    case soil_moisture:
        return occurs > 2;
    case rain_gauge:
        return occurs > 1;
    case gps_device:
        return occurs > 1;
    case battery:
        return occurs > 1;
    case sonic_sensor:
        return false;
    case beco_flow_meter:
        return occurs > 2;
    case flow_meter:
        return false;
    case video_capture:
        return occurs > 1;
    case accelerometer:
        return occurs > 1;
    case ip_camera:
        // it would be cool to have more than one
        // return occurs > 1;
        return false;
    default:
        return false;
    }
}

/**
 * @public
 *
 * loadConfigurationStorage
 *
 * Pulls device from the String representation
 *
 * @param String payload
 * @param String configurationStore
 *
 * @return Device *
 *
 *
 */
void Configurator::loadConfigurationStorage(String payload, String configurationStore[], size_t size)
{
    size_t j = 0;
    uint8_t i = 0;
    String value = "";
    while (j < payload.length() && i < size)
    {
        char c = payload.charAt(j);
        if (c == ':')
        {
            configurationStore[i] = value;
            value = "";
            i++;
        }
        else
        {
            value += String(c);
        }

        j++;
    }
    if (i < size)
    {
        configurationStore[i] = value;
    }
    Utils::log("CONFIGURATION_DEFINITION FOR ", payload);
}

/**
 * @public
 *
 * getEnumIndex
 *
 * Gets the index of the device enum
 *
 * @param String value
 *
 * @return int - index of the enum
 *
 */
int Configurator::getEnumIndex(String value)
{
    return Utils::containsValue(devicesAvailable, CURRENT_DEVICES_COUNT, value);
}

/**
 * @public
 *
 * addDevice
 *
 * Gets the device from configuration string
 *
 * @param String payload
 * @param Bootstrap * boots
 *
 * @return Device *
 *
 */
Device *Configurator::addDevice(String payload, Bootstrap *boots)
{
    Utils::log("ADDING_DEVICE", payload);
    String configurationStore[CONFIG_STORAGE_MAX];
    loadConfigurationStorage(payload, configurationStore, CONFIG_STORAGE_MAX);
    return pullDeviceType(configurationStore, boots);
}

/**
 * @private
 *
 * parseIdentity
 *
 * Gets the integer value from the string
 *
 * @param String payload
 *
 * @return int
 *
 */
int Configurator::parseIdentity(String value)
{
    return atoi(value.c_str());
}

/**
 * @public
 *
 * refusal
 *
 * Device strings come from the cloud and are stored, so a wrong one repeats on
 * every boot. This stops those that would crash the board or cut off its modem or
 * watchdog; pin rules are in pin_policy.h.
 *
 * @param String configurationStore[] - the parsed device string
 * @param bool adding - true for a new device, false when restoring at boot
 *
 * @return const char * - the reason, nullptr if the device is fine
 */
const char *Configurator::refusal(String configurationStore[], bool adding)
{
    const String identity = configurationStore[DEVICE_IDENTITY_INDEX];
    const String pinText = configurationStore[DEVICE_PIN_INDEX];
    const bool hasPin = !pinText.equals("");
    const bool hasIdentity = !identity.equals("");

    switch (getEnumIndex(configurationStore[DEVICE_NAME_INDEX]))
    {
    case gps_device:
        return "the driver writes to the modem's serial port and reports nothing";
    case video_capture:
    {
        const long connection = hyphen::own::number("connection");
        return connection == 1 || connection == 3 ? "the camera uses the modem's serial port" : nullptr;
    }
    case rain_gauge:
        return adding ? "the driver never counts tips, it would always report 0" : nullptr;
    case flow_meter:
        if (!hasPin)
        {
            return adding ? "a pin is required: flow_meter:<id>:<pin>" : nullptr;
        }
        return hyphen::pins::allowed(parseIdentity(pinText), false, adding) ? nullptr : "pin not available";
    case sonic_sensor:
        if (!hasPin && !hasIdentity)
        {
            return nullptr; // driver default
        }
        return hyphen::pins::allowed(parseIdentity(hasPin ? pinText : identity), false, adding) ? nullptr : "pin not available";
    case relay:
        if (!hasPin && !hasIdentity)
        {
            return "a pin is required: relay:<pin>"; // the default, GPIO 7, is a flash pin
        }
        return hyphen::pins::allowed(parseIdentity(hasPin ? pinText : identity), true, adding) ? nullptr : "pin not available";
    default:
        return nullptr;
    }
}

/**
 * @private
 *
 * pullDeviceType
 *
 * Pulls device from the String representation by iterating the device enum
 *
 * @param String configurationStore[]
 * @param Bootstrap * boots
 *
 * @return Device *
 *
 */
Device *Configurator::pullDeviceType(String configurationStore[], Bootstrap *boots)
{
    int index = getEnumIndex(configurationStore[DEVICE_NAME_INDEX]);

    if (index == -1 || noIdentity(configurationStore, index))
    {
        return NULL;
    }

    const char *reason = refusal(configurationStore, false);
    if (reason != nullptr)
    {
        Utils::log("DEVICE_REFUSED " + configurationStore[DEVICE_NAME_INDEX], reason);
        return NULL;
    }

    switch (index)
    {
    case all_weather:
        return new AllWeather(boots,
                              parseIdentity(configurationStore[DEVICE_IDENTITY_INDEX]));
    case soil_moisture:
        return new SoilMoisture(boots,
                                parseIdentity(configurationStore[DEVICE_IDENTITY_INDEX]));
    case rain_gauge:
        return new RainGauge(boots);
    case gps_device:
        return new GpsDevice();
    case battery:
        return new Battery();
    case sonic_sensor:
        if (!configurationStore[DEVICE_PIN_INDEX].equals(""))
        {
            return new WlDevice(boots,
                                parseIdentity(configurationStore[DEVICE_IDENTITY_INDEX]),
                                parseIdentity(configurationStore[DEVICE_PIN_INDEX]));
        }
        else if (configurationStore[DEVICE_PIN_INDEX].equals("") && !configurationStore[DEVICE_IDENTITY_INDEX].equals(""))
        {
            return new WlDevice(boots, 0,
                                parseIdentity(configurationStore[DEVICE_IDENTITY_INDEX]));
        }
        else if (!configurationStore[DEVICE_IDENTITY_INDEX].equals(""))
        {
            return new WlDevice(boots,
                                parseIdentity(configurationStore[DEVICE_IDENTITY_INDEX]));
        }
        return new WlDevice(boots);
    case flow_meter:
        if (!configurationStore[DEVICE_PIN_INDEX].equals(""))
        {
            return new FlowMeter(boots,
                                 parseIdentity(configurationStore[DEVICE_IDENTITY_INDEX]),
                                 parseIdentity(configurationStore[DEVICE_PIN_INDEX]));
        }
        else if (configurationStore[DEVICE_IDENTITY_INDEX].equals(""))
        {
            return new FlowMeter(boots,
                                 parseIdentity(configurationStore[DEVICE_IDENTITY_INDEX]));
        }
        return new FlowMeter(boots);
    case video_capture:
        return new VideoCapture(boots);
    case relay:
        if (!configurationStore[DEVICE_PIN_INDEX].equals(""))
        {
            return new Relay(boots, parseIdentity(configurationStore[DEVICE_PIN_INDEX]), configurationStore[DEVICE_IDENTITY_INDEX]);
        }
        else if (!configurationStore[DEVICE_IDENTITY_INDEX].equals(""))
        {
            return new Relay(boots, parseIdentity(configurationStore[DEVICE_IDENTITY_INDEX]));
        }
        return new Relay(boots);
    case accelerometer:
        return new Accelerometer(boots);
    case ip_camera:
        return new IPCamera(boots);
    default:
        return NULL;
    }
}

#include "Hyphen.h"
#include "version.h"
#include "resources/utils/packing.h"
#include "system/socket-config.h"

// What a board has of its own besides the values that HyphenConnect knows. A firmware
// for all boards finds them in the record of the board, see OwnSettings.h there.
void ownSettingsToo(hyphen::own::BuiltIn &values)
{
    values.add("connection", (long)CONNECTION_TYPE);
    SocketConfig::addTo(values);
}

HyphenClass::HyphenClass() : hyphen(static_cast<ConnectionType>(hyphen::own::number("connection")))
{
}
void HyphenClass::refreshBoolVariables()
{
    for (auto &entry : boolVariables)
    {
        entry.value = *entry.source ? 1 : 0;
    }
}

void HyphenClass::process()
{
    refreshBoolVariables();

    if (unsubscribeTimeConfig)
    {
        unsubscribeTimeConfig = false;
        hyphen.unsubscribe(timeConfigTopic.c_str());
    }
    return hyphen.loop();
}
bool HyphenClass::keepAlive(uint8_t keepAlive)
{
    return true;
}
bool HyphenClass::syncTime()
{
    return Time.init(hyphen.getConnection());
}
bool HyphenClass::connectionOn()
{
    return hyphen.connectionOn();
}
bool HyphenClass::connectionOff()
{
    return hyphen.connectionOff();
}

bool HyphenClass::isOnline()
{
    return hyphen.isOnline();
}

bool HyphenClass::ready()
{
    return hyphen.ready();
}
void HyphenClass::requestTime()
{
    if (!connected())
    {
        Log.errorln("Not connected to the network for time request");
        return;
    }
    publish(timeConfigRequestTopic.c_str(), deviceID().c_str());
}

void HyphenClass::setSubscriptions()
{
    hyphen.subscribe(timeConfigTopic.c_str(), [this](const char *topic, const char *payload)
                     {
                         Log.infoln("Time config topic: %s", topic);
                         Log.infoln("Time config payload: %s", payload);
                         if(Time.parseMessage(payload)) {
                            unsubscribeTimeConfig = true;
                         } });
}
void HyphenClass::variable(const char *name, int *variable)
{
    return hyphen.variable(name, variable);
}
void HyphenClass::variable(const char *name, double *variable)
{
    return hyphen.variable(name, variable);
}
void HyphenClass::variable(const char *name, String *variable)
{
    return hyphen.variable(name, variable);
}
void HyphenClass::variable(const char *name, unsigned int *variable)
{
    return hyphen.variable(name, (long *)variable);
}
void HyphenClass::variable(const char *name, long *variable)
{
    return hyphen.variable(name, variable);
}
void HyphenClass::variable(const char *name, unsigned long *variable)
{
    return hyphen.variable(name, (long *)variable);
}
void HyphenClass::variable(const char *name, bool *variable)
{
    boolVariables.push_back({variable, *variable ? 1 : 0});
    return hyphen.variable(name, &boolVariables.back().value);
}
void HyphenClass::variable(String name, int *variable)
{
    return hyphen.variable(name.c_str(), variable);
}
/**
 * @brief Update the variable in the cloud
 *
 * @param name
 * @param variable
 */
void HyphenClass::variable(String name, unsigned int *variable)
{
    return hyphen.variable(name.c_str(), (long *)variable);
}
void HyphenClass::variable(String name, unsigned long *variable)
{
    return hyphen.variable(name.c_str(), (long *)variable);
}
void HyphenClass::variable(String name, double *variable)
{
    return hyphen.variable(name.c_str(), variable);
}
void HyphenClass::variable(String name, String *variable)
{
    return hyphen.variable(name.c_str(), variable);
}
void HyphenClass::variable(String name, long *variable)
{
    return hyphen.variable(name.c_str(), variable);
}
void HyphenClass::variable(String name, bool *variable)
{
    return this->variable(name.c_str(), variable);
}
void HyphenClass::function(const char *name, std::function<int(const std::string &)> func)
{
    return hyphen.function(name, func);
}
void HyphenClass::function(const std::string name, std::function<int(const std::string &)> func)
{
    return hyphen.function(name.c_str(), func);
}
void HyphenClass::function(String name, std::function<int(const std::string &)> func)
{
    return hyphen.function(name.c_str(), func);
}
void HyphenClass::function(const char *name, std::function<int(const std::string &)> func, void *instance)
{
    hyphen.function(name, [func, instance](const char *params) -> int
                    {
        // Convert the params to a string and pass it to the func
        return func(std::string(params)); });
}
const String HyphenClass::deviceID()
{
    return thisDeviceId;
}
bool HyphenClass::connected()
{
    return hyphen.isConnected();
}
void HyphenClass::disconnect()
{
    return hyphen.disconnect();
}
bool HyphenClass::connect()
{
#ifdef HYPHEN_CONNECT_SOFTWARE_VERSION
    // so the server knows the version as soon as the device registers
    return hyphen.setup(LOG_LEVEL_VERBOSE, BUILD_VERSION);
#else
    return hyphen.setup(LOG_LEVEL_VERBOSE);
#endif
}
void HyphenClass::reset()
{
    Time.storeTimeToPersist();
    ESP.restart();
}

bool HyphenClass::publish(String topic, String payload)
{
    return hyphen.publishTopic(topic, payload);
}

unsigned int HyphenClass::connectionAttempts()
{
    return hyphen.getConnectAttempts();
}

void HyphenClass::resetConnectionAttempts()
{
    return hyphen.resetConnectAttempts();
}

bool HyphenClass::publish(const char *topic, uint8_t *buf, size_t length)
{
    return hyphen.publishTopic(topic, buf, length);
}

bool HyphenClass::packs()
{
    if (packing < 0)
    {
#ifdef COMPRESSED_PUBLISH
        bool on = true;
#else
        bool on = false;
#endif
        publishing.get("packed", on);
        packing = on ? 1 : 0;
    }
    return packing == 1;
}

bool HyphenClass::pack(bool on)
{
    if (!publishing.put("packed", on))
    {
        return false;
    }
    packing = on ? 1 : 0;
    return true;
}

bool HyphenClass::send(const char *topic, const String &payload, bool confirmed)
{
    std::vector<uint8_t> packed;
    if (packs())
    {
        packed = hyphen::packing::pack(payload.c_str());
    }
    uint8_t *data = packed.empty() ? (uint8_t *)payload.c_str() : packed.data();
    const size_t length = packed.empty() ? payload.length() : packed.size();
    Log.noticeln("Sending to %s, %d bytes for %d: %s", topic, (int)length, (int)payload.length(), payload.c_str());
#ifdef HYPHEN_CONNECT_RECEIPTS
    if (confirmed)
    {
        return this->hyphen.publishConfirmed(topic, data, length);
    }
#endif
    // HyphenConnect before 1.3.0 can't ask for a receipt
    return this->hyphen.publishTopic(topic, data, length);
}

bool HyphenClass::compressPublish(String topic, String payload)
{
    return send(topic.c_str(), payload, false);
}

bool HyphenClass::deliver(const String &topic, const String &payload)
{
    return send(topic.c_str(), payload, true);
}

HyphenConnect &HyphenClass::hyConnect()
{
    return hyphen;
}

GPSData HyphenClass::getLocation()
{
    return hyConnect().getLocation();
}

HyphenClass Hyphen;
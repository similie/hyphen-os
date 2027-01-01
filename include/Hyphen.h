
#ifndef hyphen_h
#define hyphen_h

#include "Arduino.h"
#include "string.h"
#include <EEPROM.h>
#include <iostream>
#include <string>
#include <list>
// 0 WiFi preferred, 1 cellular preferred, 2 WiFi only, 3 cellular only. The default
// lives here so that every file sees it: an undefined macro counts as 0 in #if.
#ifndef CONNECTION_TYPE
#define CONNECTION_TYPE 1
#endif
#include <atomic>
#include <map>
#include <functional>
#include "timer.h"
#include "system/modules.h"
#include "HyphenConnect.h"
#ifndef HYPHEN_CONNECT_OWN_SETTINGS
#error "This HyphenOS needs HyphenConnect 1.5.0 or newer. Change it under lib_deps in platformio.ini."
#endif

class HyphenClass
{
private: // Map to store function names and corresponding std::function objects
    const String thisDeviceId = String(hyphen::own::text("id"));
    std::map<std::string, std::function<int(const std::string &)>>
        functions;
    HyphenConnect hyphen;
    String timeConfigTopic = String(hyphen::own::text("topics")) + "Config/" + thisDeviceId + "/Time";
    String timeConfigRequestTopic = String(hyphen::own::text("topics")) + "Config/Time";
    bool unsubscribeTimeConfig = false;

    // The library can only read whole ints. Registering a bool by casting its
    // address made it read three neighbouring bytes as well, so the cloud saw
    // random numbers. Each bool gets an int copy that process() keeps current.
    struct BoolVariable
    {
        const bool *source;
        int value;
    };
    std::list<BoolVariable> boolVariables; // list: addresses must stay valid
    Persistence publishing{"hyphen_publish"};
    // Kept here because two tasks send: only the first call reads the flash.
    std::atomic<int8_t> packing{-1};
    bool send(const char *topic, const String &payload, bool confirmed);
    void refreshBoolVariables();

public:
    HyphenClass();
    bool keepAlive(uint8_t);
    bool syncTime();
    bool hasHeartbeat();
    bool ready();
    unsigned int connectionAttempts();
    void resetConnectionAttempts();
    void variable(const char *, bool *);
    void variable(const char *, int *);
    void variable(const char *, unsigned int *);
    void variable(const char *, long *);
    void variable(const char *, unsigned long *);
    void variable(const char *, double *);
    void variable(const char *, String *);

    void variable(String, bool *);
    void variable(String, int *);
    void variable(String, unsigned int *);
    void variable(String, long *);
    void variable(String, unsigned long *);
    void variable(String, double *);
    void variable(String, String *);
    // Non-template overloads
    void function(const char *name, std::function<int(const std::string &)> func);
    void function(const std::string, std::function<int(const std::string &)> func);
    void function(String, std::function<int(const std::string &)> func);

    void function(const char *name, std::function<int(const std::string &)> func, void *instance);

    // Template function overloads (fully defined here)
    template <typename T>
    void function(const char *name, int (T::*func)(String), T *instance);

    template <typename T>
    void function(const char *name, int (T::*func)(const std::string &), T *instance);

    template <typename T>
    void function(const std::string, int (T::*func)(const std::string &), T *instance);

    template <typename T>
    void function(String, int (T::*func)(const std::string &), T *instance);

    template <typename T>
    void function(String, int (T::*func)(String), T *instance);

    const String deviceID();
    bool connected();
    void disconnect();
    bool connect();
    void process();
    void reset();
    bool publish(String, String);
    bool publish(const char *, uint8_t *, size_t);
    // Readings and heartbeats go out as MessagePack instead of JSON. The device
    // remembers it. COMPRESSED_PUBLISH is what counts until somebody chose.
    bool packs();
    bool pack(bool on);
    // For heartbeats: packed when that is on.
    bool compressPublish(String topic, String payload);
    // For readings: true only when the broker confirmed that it has the message.
    // It waits for that, so never call it from a cloud function.
    bool deliver(const String &topic, const String &payload);
    HyphenConnect &hyConnect();
    void requestTime();
    void setSubscriptions();
    GPSData getLocation();
    bool connectionOn();
    bool connectionOff();
    bool isOnline();
    // void requestConfig();
};

extern HyphenClass Hyphen;

template <typename T>
void HyphenClass::function(const char *name, int (T::*func)(String), T *instance)
{
    std::function<int(const std::string &)> boundFunc = [func, instance](const std::string &param)
    {
        return (instance->*func)(String(param.c_str()));
    };
    function(name, boundFunc);
}

template <typename T>
void HyphenClass::function(const char *name, int (T::*func)(const std::string &), T *instance)
{
    std::function<int(const std::string &)> boundFunc = [func, instance](const std::string &param)
    {
        return (instance->*func)(param);
    };
    function(name, boundFunc);
}

template <typename T>
void HyphenClass::function(const std::string name, int (T::*func)(const std::string &), T *instance)
{
    return function(name.c_str(), func, instance);
}

template <typename T>
void HyphenClass::function(String name, int (T::*func)(const std::string &), T *instance)
{
    return function(name.c_str(), func, instance);
}

template <typename T>
void HyphenClass::function(String name, int (T::*func)(String), T *instance)
{
    return function(name.c_str(), func, instance);
}

#endif

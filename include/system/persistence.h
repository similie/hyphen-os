#ifndef PERSISTENCE_H
#define PERSISTENCE_H

#include <Preferences.h>

class Persistence
{
public:
    const String persistanceAddressBase = "address_key_";
    explicit Persistence(const char *namespaceName = "hyphen_storage");
    ~Persistence() { end(); }
    bool begin();
    bool begin(const char *);
    void end();
    template <typename T>
    bool put(const char *key, const T &value);
    template <typename T>
    bool get(const char *key, T &value);
    template <typename T>
    bool put(uint16_t key, const T &value);
    template <typename T>
    bool get(uint16_t key, T &value);
    void remove(uint16_t key);
    void clear();

private:
    bool isOpen = false;
    Preferences preferences;
    const char *namespaceName;
    String keyToString(uint16_t key);
    void openPreferences();
    void closePreferences();
};

template <typename T>
bool Persistence::put(const char *key, const T &value)
{
    openPreferences();
    size_t dataSize = sizeof(T);
    size_t writtenSize = preferences.putBytes(key, &value, dataSize);
    closePreferences();
    return (writtenSize == dataSize);
}

template <typename T>
bool Persistence::get(const char *key, T &value)
{
    openPreferences();
    const size_t dataSize = sizeof(T);
    // A missing key or a different size (older struct) leaves `value` untouched.
    const bool usable = preferences.isKey(key) && preferences.getBytesLength(key) == dataSize;
    const bool ok = usable && preferences.getBytes(key, &value, dataSize) == dataSize;
    closePreferences();
    return ok;
}

template <typename T>
bool Persistence::put(uint16_t key, const T &value)
{
    String keyStr = persistanceAddressBase + keyToString(key);
    return put(keyStr.c_str(), value);
}

template <typename T>
bool Persistence::get(uint16_t key, T &value)
{
    String keyStr = persistanceAddressBase + keyToString(key);
    return get(keyStr.c_str(), value);
}

#endif // PERSISTENCE_H
#ifndef time_h
#define time_h

#ifndef DEFAULT_TIMEZONE
#define DEFAULT_TIMEZONE 9.0
#endif

#ifndef TIME_PERSIST_INTERVAL_MS
// Persist the clock at most this often. storeTimeToPersist() is now called
// periodically (not only on a clean reset) so a power loss has a recent
// timestamp to restore; the interval bounds NVS wear.
#define TIME_PERSIST_INTERVAL_MS (15UL * 60UL * 1000UL) // 15 minutes
#endif

#include <ArduinoHttpClient.h>
#include "time.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include "SSLClientESP32.h"
#include "Managers.h"
#include "Connections.h"
#include "system/persistence.h"
#include "resources/utils/clock_offset.h"

#define TIME_FORMAT_ISO8601_FULL "%Y-%m-%dT%H:%M:%S%z"
class TimeClass
{
private:
    bool synced = false;
    unsigned long getTimeFromHttp(Connection &);
    unsigned long getTimeFromNTP(Connection &);
    const char *serverAddress = "worldtimeapi.org";
    const char *resource = "/api/timezone/Etc/UTC";
    const char *ntpServer = "pool.ntp.org";
    void setSystemTime(unsigned long unixTime);
    void applyZone(int minutes);
    FileManager fm;
    int offsetMinutes = (int)(DEFAULT_TIMEZONE * 60);
    bool zoneKnown = false; // UTC until the saved settings were read
    const uint8_t UPDATE_ATTEMPS = 1;
    void updateSystemTime(const struct tm &);
    Persistence persist;
    bool persistReady = false;
    void ensurePersist(); // open the NVS namespace lazily (after nvs_flash_init)
    unsigned long lastStoreMs = 0; // rate-limit guard for periodic persistence
    const unsigned long MAX_ACCEPTABLE_AGE_SEC = 24 * 3600; // 24 hours
    const unsigned long MAX_DRIFT_SEC = 60;                 // 1 minute
    unsigned long lastRestoreTimeUnix = 0;
    unsigned long lastRestoreUptimeMs = 0;
    bool volatileTimeRestored = false;

public:
    TimeClass();
    // Minutes from UTC, used from the next time the clock is set.
    void zone(int minutes);
    // The same for a running clock, at once.
    void changeZone(int minutes);
    bool isSynced();
    bool hasTime();
    String format(String, const char *);
    String format(unsigned long, const char *);
    String format(const char *);
    unsigned long now();
    bool init(Connection &);
    float tzOffset();
    bool parseMessage(const char *);
    bool storeTimeToPersist();
    bool restoreTimeFromPersist();
};

extern TimeClass Time;
#endif
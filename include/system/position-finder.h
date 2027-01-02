#ifndef POSITION_FINDER_H
#define POSITION_FINDER_H

#include <Arduino.h>
#include "Hyphen.h"
#include "resources/utils/position_search.h"

// From a cold start under the open sky the modem needs less than a minute.
#ifndef HYPHEN_POSITION_SEARCH_MS
#define HYPHEN_POSITION_SEARCH_MS 180000UL // 3 min
#endif

/**
 * Where the device is, when somebody asks with `getPosition`.
 *
 * It answers at once and looks in the background, next to the connection and the readings.
 * Then it switches GPS off again. What it found is in every heartbeat after that:
 *
 *   "sys": {"gps": {"at": 1798848212, "lat": 1.234567, "lng": 2.345678, "alt": 149, "sat": 23, "hdop": 0.6}}
 *
 * or "gps": {"at": 1798848212, "found": false}. Without a question it says nothing.
 */
class PositionFinder
{
public:
    enum Answer
    {
        LOOKING = 1,
        NO_MODEM = -1, // or the board was told to use WiFi only
        BUSY = -2,     // it takes new firmware
    };
    int start(bool busy);
    void loop();
    // True once, when the server should hear how it went.
    bool hasNews();
    void write(JsonObject &sys) const;

private:
    hyphen::position::Search search;
    hyphen::position::Place last;
    bool looked = false;  // since the start, and it is over
    bool found = false;
    uint32_t endedAt = 0; // seconds since 1970, 0 when the board has no clock yet
    bool news = false;
    uint8_t stops = 0; // how often it still tries to switch GPS off
    uint32_t stopAt = 0;
};

#endif

#include "system/position-finder.h"

using hyphen::timing::timedOut;

int PositionFinder::start(bool busy)
{
    if (busy)
    {
        return BUSY;
    }
    if (Hyphen.hyConnect().getConnectionManager().cellular() == nullptr)
    {
        Log.warningln("[position] this board has no modem");
        return NO_MODEM;
    }
    if (!search.running())
    {
        Log.noticeln("[position] looking for it");
        stops = 0;
        search.start(millis(), HYPHEN_POSITION_SEARCH_MS);
    }
    return LOOKING;
}

void PositionFinder::loop()
{
    const uint32_t now = millis();
    if (search.due(now))
    {
        // Returns at once. The first time it switches GPS on, and the modem when it is off.
        const GPSData here = Hyphen.getLocation();
        hyphen::position::Place place;
        place.lat = here.lat;
        place.lng = here.lon;
        place.alt = here.alt;
        place.hdop = here.hdop;
        place.satellites = here.satellites;
        place.at = here.time;
        if (search.heard(here.valid ? &place : nullptr, here.ageMs, millis()))
        {
            looked = true;
            found = search.found();
            last = search.place();
            endedAt = found && last.at != 0 ? last.at : (uint32_t)Time.now();
            news = true;
            stops = 20;
            stopAt = now;
            Log.noticeln("[position] %s, %d satellites", found ? "found" : "not found", found ? last.satellites : 0);
        }
    }
    if (stops > 0 && timedOut(stopAt, now, 1000))
    {
        stopAt = now;
        // The modem may be busy with the connection.
        stops = Hyphen.hyConnect().stopLocation() ? 0 : stops - 1;
    }
}

bool PositionFinder::hasNews()
{
    const bool now = news;
    news = false;
    return now;
}

static double rounded(float value, double steps)
{
    return round((double)value * steps) / steps;
}

void PositionFinder::write(JsonObject &sys) const
{
    if (!looked)
    {
        return;
    }
    JsonObject gps = sys["gps"].to<JsonObject>();
    gps["at"] = endedAt;
    if (!found)
    {
        gps["found"] = false;
        return;
    }
    gps["lat"] = rounded(last.lat, 1e6);
    gps["lng"] = rounded(last.lng, 1e6);
    gps["alt"] = rounded(last.alt, 1);
    gps["sat"] = last.satellites;
    gps["hdop"] = rounded(last.hdop, 10);
}

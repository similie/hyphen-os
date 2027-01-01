#ifndef SETTINGS_CHANGE_H
#define SETTINGS_CHANGE_H

#include <Arduino.h>
#include "Hyphen.h"

// A board has this long to reach the server with new settings. Then it goes back to the
// ones before.
#ifndef HYPHEN_SETTINGS_TRIAL_MS
#define HYPHEN_SETTINGS_TRIAL_MS 1800000UL // 30 min
#endif

/**
 * Other settings over the air, such as the WiFi of its site, without new firmware.
 *
 * The server sends {"payload": "...", "signature": "..."}, signed like the order for an
 * update. In the payload:
 *
 *   {"order":"<an id without spaces>","device":"<id of the board>","values":{"apn":"internet"}}
 *
 * The board answers at once whether it takes them, restarts and tries them. How it went is
 * in every heartbeat after that, as "sys.set": "<order> trial", "<order> kept" or
 * "<order> back", and maybe one word more: "unused" when the board is online in another way,
 * so nobody knows yet, or why it went back, "wifi", "offline" or "restart".
 */
class SettingsChange
{
public:
    enum Answer
    {
        ACCEPTED = 1,
        UNREADABLE = -1,   // or not from our server
        NOT_POSSIBLE = -2, // one of the values, and then none is changed
        BUSY = -3,         // other settings or new firmware are on trial
        NO_RECORD = -4,    // this board has its settings only inside its firmware
        NOT_SAVED = -5,
    };
    int onOrder(const String &message, bool busy);
    // One setting from somebody who stands next to the board, with the app over Bluetooth.
    // Tried in the same way, so a wrong one doesn't cut the board off.
    int onValue(const char *name, String value, bool busy);
    void loop();
    // From the order until it is known whether they work. Every restart ends it.
    bool running() const { return hyphen::own::Settings::get().onTrial(); }
    // True once, when the server should hear how it went.
    bool hasNews();

private:
    bool news = true;
    bool restarting = false;
    uint32_t restartAt = 0;
    void restart();
    int take(const hyphen::own::Changes &changes, const String &order, bool busy);
};

#endif

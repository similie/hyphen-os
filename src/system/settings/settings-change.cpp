#include "system/settings-change.h"
#include "system/ota.h"
#include "resources/utils/settings_policy.h"

static const char *const TAG = "SETTINGS_CHANGE";
// Until then the answer to the order has left.
static const uint32_t RESTART_DELAY_MS = 5000;
static const size_t LONGEST_ORDER = 40;

int SettingsChange::onOrder(const String &message, bool busy)
{
    String payload;
    JsonDocument order;
    if (const char *problem = OTACrypto().open(message, payload))
    {
        Utils::log(TAG, problem);
        return UNREADABLE;
    }
    const String id = deserializeJson(order, payload) ? String() : order["order"].as<String>();
    if (id.isEmpty() || id.length() > LONGEST_ORDER || id.indexOf(' ') >= 0 ||
        Hyphen.deviceID() != order["device"].as<String>())
    {
        Utils::log(TAG, "not an order for this board");
        return UNREADABLE;
    }
    hyphen::own::Settings &own = hyphen::own::Settings::get();
    if (own.lastChange().compare(0, id.length() + 1, std::string(id.c_str()) + " ") == 0)
    {
        return ACCEPTED; // the same message twice
    }
    if (busy || own.onTrial())
    {
        return BUSY;
    }
    if (!own.kept())
    {
        return NO_RECORD;
    }
    hyphen::own::Changes changes;
    for (JsonPair one : order["values"].as<JsonObject>())
    {
        const String value = one.value().as<String>();
        if (const char *why = hyphen::settings::refusal(one.key().c_str(), value.c_str(), value.length()))
        {
            Utils::log(TAG, String(one.key().c_str()) + ": " + why);
            return NOT_POSSIBLE;
        }
        changes.push_back({one.key().c_str(), std::string(value.c_str(), value.length())});
    }
    if (changes.empty())
    {
        return NOT_POSSIBLE;
    }
    WatchdogClass::Busy writing(Watchdog);
    if (!own.tryOut(changes, id.c_str()))
    {
        return NOT_SAVED;
    }
    Utils::log(TAG, "restarting to try them");
    restart();
    return ACCEPTED;
}

void SettingsChange::restart()
{
    restarting = true;
    restartAt = millis();
}

void SettingsChange::loop()
{
    if (restarting)
    {
        if (hyphen::timing::timedOut(restartAt, millis(), RESTART_DELAY_MS))
        {
            Utils::reboot();
        }
        return;
    }
    hyphen::own::Settings &own = hyphen::own::Settings::get();
    if (!own.running())
    {
        return;
    }
    hyphen::settings::Now now = {};
    now.reachedServer = Hyphen.ready();
    now.uptime = millis();
    if (now.reachedServer)
    {
        now.newWiFi = own.tries("wifi_ssid") || own.tries("wifi_pass");
        now.newModem = own.tries("apn");
        now.overWiFi = Hyphen.hyConnect().getConnection().getClass() == ConnectionClass::WIFI;
        now.inNewWiFi = now.overWiFi && WiFi.SSID() == own.text("wifi_ssid");
    }
    const hyphen::settings::Judgement judgement = hyphen::settings::judge(now, HYPHEN_SETTINGS_TRIAL_MS);
    if (judgement.verdict == hyphen::settings::Verdict::WAIT)
    {
        return;
    }
    const bool good = judgement.verdict == hyphen::settings::Verdict::KEEP;
    WatchdogClass::Busy writing(Watchdog);
    own.decide(good, judgement.why);
    Utils::log(TAG, own.lastChange().c_str());
    news = true;
    if (!good)
    {
        restart();
    }
}

bool SettingsChange::hasNews()
{
    if (!news || restarting || !Hyphen.ready())
    {
        return false;
    }
    news = false;
    return !hyphen::own::Settings::get().lastChange().empty();
}

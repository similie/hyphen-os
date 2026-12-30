#ifndef _PAYLOAD_STORE_H
#define _PAYLOAD_STORE_H
#include <Hyphen.h>
// #include <vector>
#define LOG_FILE_NAME "hyphen-logs.txt"

class PayloadStore
{
private:
    static const uint64_t MAX_LOG_SIZE = 1000000;
    static const bool LOG_TO_FILE = true;
    String logFile = String(LOG_FILE_NAME);
    const uint8_t MAX_PAYLOADS = 10;
    std::vector<String> logBuffer;
    SemaphoreHandle_t logMutex = nullptr;
    TaskHandle_t flushTaskHandle = nullptr;
    static void flushTask(void *param);
    void flushToFile();

    const String positionFile = "position.txt";
    const String storeFile = "popStorage.txt";
    const char *popKey = "pop_key";
    void resetStorageFile();
    unsigned long getPopPosition();
    bool setPopPosition(unsigned long);
    String setStale(String);
    // Records that can never be sent are moved here instead of being retried for
    // ever, so nothing is silently thrown away.
    const String rejectFile = "rejected.txt";
    void rejectRecord(const String &line, const char *why);

public:
    enum class Pop
    {
        SENT,       // one record delivered
        DISCARDED,  // one unusable record moved out of the way
        KEPT,       // could not be sent now, still first in the queue
        EMPTY,      // nothing left
        READ_ERROR, // the card did not answer; the queue is untouched
    };
    PayloadStore();
    void spawnFlushTask();
    bool push(String, String);
    String sanitize(const String &in)
    {
        String s = in;
        s.replace("\r", "");
        s.replace("\n", "");
        return s;
    };
    uint32_t log(String);
    Pop popOneOffline();
    uint32_t countEntries();
};

#endif
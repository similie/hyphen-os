#include "store.h"
#include "resources/utils/offline_store.h"

PayloadStore::PayloadStore()
{
    logMutex = xSemaphoreCreateMutex();
}

bool PayloadStore::push(String topic, String payload)
{
    if (!Storage.sdCardPresent())
    {
        return false;
    }
    uint64_t addPosition = Storage.appendln(storeFile, sanitize(topic + "|" + payload));
    return addPosition > 0;
}

void PayloadStore::resetStorageFile()
{
    if (!Storage.sdCardPresent())
    {
        return;
    }
    // Only start again from 0 if the file really was emptied. On a card that can
    // still be read but no longer written, the whole history would otherwise be
    // sent again and again.
    if (Storage.overwrite(storeFile.c_str(), ""))
    {
        setPopPosition(0);
    }
}

unsigned long PayloadStore::getPopPosition()
{
    if (!Storage.sdCardPresent())
    {
        return 0;
    }

    unsigned long position = 0;
    Persist.get(popKey, position);
    return position;
    // String value = Storage.read(positionFile, position, '\n');

    // if (value.isEmpty())
    // {
    //     setPopPosition(0);
    //     return 0;
    // }
    // return value.toInt();
}

bool PayloadStore::setPopPosition(unsigned long position)
{
    if (!Storage.sdCardPresent())
    {
        return false;
    }

    Persist.put(popKey, position);
    // String value = String(position) + "\n";
    // Storage.overwrite(positionFile.c_str(), value.c_str());
    return true;
}

String PayloadStore::setStale(String payload)
{
    JsonDocument doc;
    if (deserializeJson(doc, payload) || !doc.is<JsonObject>())
    {
        return ""; // damaged on the card
    }
    doc["stale"] = true;
    String newPayload;
    serializeJson(doc, newPayload);
    return newPayload;
}

uint32_t PayloadStore::countEntries()
{
    // No SD, no entries
    if (!Storage.sdCardPresent())
    {
        return 0;
    }
    unsigned long pos = getPopPosition();
    uint32_t count = Storage.countLines(storeFile, pos);
    return count;
}

void PayloadStore::spawnFlushTask()
{
    // If a flush task is already running, do nothing
    if (flushTaskHandle != nullptr)
        return;

    xTaskCreatePinnedToCore(
        PayloadStore::flushTask,
        "LogFlush",
        4096,
        this,
        tskIDLE_PRIORITY + 1,
        &flushTaskHandle,
        1 // run on core 1
    );
}

void PayloadStore::flushTask(void *param)
{
    PayloadStore *store = static_cast<PayloadStore *>(param);
    store->flushToFile();
    store->flushTaskHandle = nullptr; // signal it's done
    vTaskDelete(nullptr);
}

void PayloadStore::flushToFile()
{
    if (!Storage.sdCardPresent())
        return;

    std::vector<String> localCopy;

    // Lock buffer and copy entries
    xSemaphoreTake(logMutex, portMAX_DELAY);
    localCopy.swap(logBuffer);
    xSemaphoreGive(logMutex);

    if (localCopy.empty())
        return;

    // Check if file is too large → rotate
    uint64_t size = Storage.fileSize(logFile);
    if (size > MAX_LOG_SIZE)
    {
        Storage.overwrite(logFile.c_str(), ""); // truncate
    }

    // Write all buffered lines to SD
    for (auto &line : localCopy)
    {
        Storage.appendln(logFile, line);
    }

    Serial.printf("Log flush complete: %d lines written.\n", (int)localCopy.size());
}

uint32_t PayloadStore::log(String message)
{
    if (LOG_TO_FILE || !Storage.sdCardPresent())
    {
        return 0;
    }

    if (message.isEmpty())
    {
        return 0;
    }

    xSemaphoreTake(logMutex, portMAX_DELAY);
    logBuffer.push_back(sanitize(message));
    size_t current = logBuffer.size();
    xSemaphoreGive(logMutex);
    // Trigger async flush when buffer grows
    if (current >= MAX_PAYLOADS)
    {
        spawnFlushTask();
    }

    return current;
}

void PayloadStore::rejectRecord(const String &line, const char *why)
{
    Serial.printf("Offline record can't be sent (%s), moved to %s\n", why, rejectFile.c_str());
    if (line.length() > 0 && Storage.fileSize(rejectFile) < MAX_LOG_SIZE)
    {
        Storage.appendln(rejectFile, sanitize(line));
    }
}

/**
 * Sends the oldest stored record.
 *
 * The read position moves on only AFTER the record was delivered. The old code
 * saved the position first and appended a failed record to the end again, so a
 * power cut in between lost it, and one that could never be sent went round for
 * ever while the file grew. If the power fails between sending and saving, the
 * record goes out twice; its __id identifies the duplicate.
 */
PayloadStore::Pop PayloadStore::popOneOffline()
{
    if (!Storage.sdCardPresent())
    {
        return Pop::READ_ERROR;
    }

    const unsigned long before = getPopPosition();
    unsigned long after = before;
    const String line = sanitize(Storage.read(storeFile, after, '\n'));
    const uint64_t size = Storage.fileSize(storeFile);

    switch (hyphen::store::classifyRead(line.length(), before, after, size))
    {
    case hyphen::store::ReadOutcome::DRAINED:
        resetStorageFile();
        return Pop::EMPTY;
    case hyphen::store::ReadOutcome::WRONG_FILE:
        // another card was inserted: begin at its start, erase nothing
        setPopPosition(0);
        return Pop::KEPT;
    case hyphen::store::ReadOutcome::READ_ERROR:
        // An empty or missing file also ends up here, with position 0. A size above
        // 0 means there are records and only the read failed.
        return (before == 0 && size == 0 && Storage.ready()) ? Pop::EMPTY : Pop::READ_ERROR;
    case hyphen::store::ReadOutcome::RECORD:
        break;
    }

    const int separator = hyphen::store::separatorIndex(line.c_str());
    if (separator < 0)
    {
        rejectRecord(line, "damaged line");
        setPopPosition(after);
        return Pop::DISCARDED;
    }

    const String topic = line.substring(0, separator);
    const String payload = setStale(line.substring(separator + 1));
    if (payload.isEmpty())
    {
        rejectRecord(line, "not JSON");
        setPopPosition(after);
        return Pop::DISCARDED;
    }

    bool sent = false;
    {
        WatchdogClass::Busy busy(Watchdog);
#ifdef COMPRESSED_PUBLISH
        sent = Hyphen.compressPublish(topic, payload);
#else
        sent = Hyphen.publish(topic, payload);
#endif
    }
    if (!sent)
    {
        Serial.println("Failed to send offline payload, keeping it");
        return Pop::KEPT;
    }
    setPopPosition(after);
    Serial.println("Offline payload sent successfully");
    return Pop::SENT;
}

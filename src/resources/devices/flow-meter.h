#include "Hyphen.h"
#include "string.h"
#include "device.h"
#include <stdint.h>
#include "resources/bootstrap/bootstrap.h"

#include "resources/utils/utils.h"

#ifndef flow_meter_h
#define flow_meter_h
#define FLOW_PIN_DEFAULT 1 // Stripe Green
// #define FLOW_PIN_DEFAULT D2 // Blue/Or Strip Blue // 5.85
#define CALIBRATION_FACTOR_DEFAULT 6.5163
#define CALIBRATION_DIFFERENCE_DEFAULT 1.91 // 2.7
#define PARAM_LENGTH_FLOW 2

// Pulses per second from which the input counts as noise from a loose wire and is
// ignored. With the default calibration 12 Hz is only about 3.7 L/min, so raise it
// (e.g. -D FLOW_METER_MAX_HZ=250) for a sensor that is meant to see more flow.
#ifndef FLOW_METER_MAX_HZ
#define FLOW_METER_MAX_HZ 12
#endif

struct FlowStruct
{
    uint8_t version;
    unsigned long totalMilliLitres;
    double calibrationFactor;
    double calibrationDifference;
};

class FlowMeter : public Device
{
private:
    const size_t PARAM_LENGTH = PARAM_LENGTH_FLOW;
    String valueMap[PARAM_LENGTH_FLOW] =
        {
            "c_flow",
            "t_flow"};
    enum
    {
        c_flow,
        t_flow,
    };
    bool instantated = false;
    uint16_t saveAddressForFlow = -1;
    Bootstrap *boots;
    String deviceName = "FlowMeter";
    void configurePin();
    unsigned long getToltalFlowMiliLiters();
    void setLifeTimeFlow();
    int clearTotalCount(String val);
    FlowStruct getProm();
    void setInterrupt();
    void setConfiguration();
    static void IRAM_ATTR pulseCounter(void *arg);
    void removeInterrupt();
    void setListeners();
    void processRead();
    void saveConfig(FlowStruct storage);
    int setCalibrationFactor(String read);
    int setCalibrationDifference(String read);
    int getPin();
    void setFlow();
    void setDeviceAddress();
    void setIdentity(int identity);
    int sendIdentity = -1;
    double calibrationFactor = CALIBRATION_FACTOR_DEFAULT;
    double calibrationDifference = CALIBRATION_DIFFERENCE_DEFAULT;
    int flowPin = FLOW_PIN_DEFAULT;
    volatile uint32_t pulseCount; // a byte wrapped at 256
    portMUX_TYPE pulseMux = portMUX_INITIALIZER_UNLOCKED;
    uint32_t takePulses();
    float flowRate = 0.0;
    unsigned long countIteration = 0;
    float unbookedMilliLitres = 0; // fraction below 1 mL, carried over
    unsigned long currentFlow = 0;
    unsigned long totalMilliLitres = 0;
    unsigned long lastTime = 0;
    Utils utils;
    bool hasSerialIdentity();
    String getParamName(size_t index);
    String uniqueName();
    String appendIdentity();

public:
    ~FlowMeter();
    FlowMeter();
    FlowMeter(Bootstrap *boots, int sendIdentity);
    FlowMeter(Bootstrap *boots);
    FlowMeter(Bootstrap *boots, int sendIdentity, int readPin);
    void setPin(int pin);
    String name();
    void read();
    void loop();
    uint8_t maintenanceCount();
    uint8_t paramCount();
    void clear();
    void print();
    size_t buffSize();
    void init();
    void restoreDefaults();
    void publish(JsonObject &writer, uint8_t attempt_count, const String &payloadId);
};

#endif
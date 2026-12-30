#include "system/fuel.h"

FuelGaugeClass::FuelGaugeClass() : ina219_battery(0x41), ina219_solar(0x40)
{
}

void FuelGaugeClass::init()
{
    Wire.begin();
    if (!ina219_battery.begin())
    {
        Serial.println("Battery gauge (0x41) not found, its values are sent as null");
    }
    if (!ina219_solar.begin())
    {
        Serial.println("Solar gauge (0x40) not found, its values are sent as null");
    }
    persist.begin("hyphen_power");
    float v = getVCell();

    // Start from the pack size seen on earlier boots: a nearly empty 3-cell pack
    // has the same voltage as a full 2-cell one.
    uint8_t remembered = 0;
    if (persist.get(CELL_COUNT_KEY, remembered))
    {
        _cells.remember(remembered, v);
    }
    _detectCellCount(v);
}

// Pack size for this reading. Loads the matching calibration when it changes.
// The rules (never fewer cells because the battery is draining) are in
// battery_policy.h and are host-tested.
uint8_t FuelGaugeClass::_detectCellCount(float v)
{
    const uint8_t cells = _cells.update(v, _maxCellVoltage);
    if (cells != 0 && cells != _calibratedCells)
    {
        Serial.printf("Battery: %u cells in series (%.2f V)\n", (unsigned)cells, v);
        _calibratedCells = cells;
        snprintf(_storageKey, sizeof(_storageKey), "maxv_%uS", unsigned(cells));
        _loadCalibration(cells);
        uint8_t stored = 0;
        if (!persist.get(CELL_COUNT_KEY, stored) || stored != cells)
        {
            persist.put(CELL_COUNT_KEY, cells);
        }
    }
    return cells;
}

bool FuelGaugeClass::batteryPresent()
{
    return hyphen::battery::plausible(getVCell());
}

float FuelGaugeClass::getSimulatedMaxVoltage(uint8_t cellCount)
{
    // theoretical max voltage for the given cell count
    return cellCount * _maxCellVoltage - (simDelta * cellCount);
}

void FuelGaugeClass::_loadCalibration(uint8_t cellCount)
{
    // try to pull last max from flash
    float stored;
    if (persist.get(_storageKey, stored))
    {

        if (stored > _maxCellVoltage * cellCount)
        {
            // if the stored value is below the minimum expected voltage, reset it
            Serial.printf("Invalid stored max voltage %.2f, resetting to theoretical max %.2f\n", stored, cellCount * _maxCellVoltage);
            stored = getSimulatedMaxVoltage(cellCount); // we want to simulate a nearly full battery
            persist.put(_storageKey, stored);
        }
        else
        {
            Serial.printf("Loaded stored max voltage: %.2f\n", stored);
        }

        _maxVoltage = stored;
    }
    else
    {
        // first run: seed to theoretical max (cellCount × 4.2V)
        _maxVoltage = getSimulatedMaxVoltage(cellCount);
        persist.put(_storageKey, _maxVoltage);
    }
}

void FuelGaugeClass::_updateCalibration(float v, uint8_t cellCount)
{
    if (v > _maxVoltage && v <= (_maxCellVoltage * cellCount))
    {
        _maxVoltage = v;
        persist.put(_storageKey, _maxVoltage);
    }
}

// A chip that is unplugged or broken leaves old memory in the value, which can look
// like a healthy battery. NAN instead, which is sent as null.
static float answered(Adafruit_INA219 &chip, float value)
{
    return chip.success() ? value : NAN;
}

float FuelGaugeClass::getVCell()
{
    // Sample several times and take the median. The previous loop used the
    // condition `i < 0`, so it never executed and returned a single noisy
    // reading — driving false low-power/brownout decisions in the field. Median
    // (not max) so a transient spike can't read as a fuller battery than it is.
    const uint8_t SAMPLES = 5;
    float samples[SAMPLES];
    for (uint8_t i = 0; i < SAMPLES; i++)
    {
        samples[i] = answered(ina219_battery, ina219_battery.getBusVoltage_V());
        delay(10); // allow the INA219 to settle between samples
    }
    return hyphen::battery::voltageOf(samples, SAMPLES);
}

float FuelGaugeClass::getSolarVCell()
{
    float maxV = NAN;
    for (uint8_t i = 0; i < 3; i++)
    {
        maxV = fmaxf(maxV, answered(ina219_solar, ina219_solar.getBusVoltage_V())); // skips NAN
        delay(10); // allow some time for the INA219 to stabilize
    }
    return maxV;
}

float FuelGaugeClass::getShuntVoltage_mV()
{
    return answered(ina219_battery, ina219_battery.getShuntVoltage_mV());
}
float FuelGaugeClass::getCurrent_mA()
{
    return answered(ina219_battery, ina219_battery.getCurrent_mA());
}
float FuelGaugeClass::getPower_mW()
{
    return answered(ina219_battery, ina219_battery.getPower_mW());
}

float FuelGaugeClass::getSolarShuntVoltage_mV()
{
    return answered(ina219_solar, ina219_solar.getShuntVoltage_mV());
}
float FuelGaugeClass::getSolarCurrent_mA()
{
    return answered(ina219_solar, ina219_solar.getCurrent_mA());
}
float FuelGaugeClass::getSolarPower_mW()
{
    return answered(ina219_solar, ina219_solar.getPower_mW());
}

float FuelGaugeClass::normalizePercentage(float pct)
{
    unsigned long now = millis();
    if (lastread < 0)
    {
        lastread = pct;
        lastSmoothed = pct;
        readTime = now;
        return pct;
    }

    unsigned long timeDelta = now - readTime; // ms since last sample
    float dt = timeDelta / 1000.0f;           // convert to seconds

    // choose a time constant (how “smooth” you want it)
    // e.g. tau=5s means it takes ~5s to catch up 63% of a step
    const float tau = 5.0f;

    // α = dt / (tau + dt)  → in (0..1), small α = heavy smoothing
    float alpha = dt / (tau + dt);

    // exponential‐moving‐average
    lastSmoothed = lastSmoothed + alpha * (pct - lastSmoothed);

    // update for next time
    lastread = pct;
    readTime = now;

    return lastSmoothed;
}

// retaining for legacy use Battery supported
float FuelGaugeClass::getNormalizedSoC()
{
    float packV = getVCell();
    if (!hyphen::battery::plausible(packV))
    {
        return NAN; // gauge missing, which must not look like an empty battery
    }
    uint8_t cells = _detectCellCount(packV);
    _updateCalibration(packV, cells);
    float pct = hyphen::battery::percent(packV, _maxVoltage, cells, _minCellVoltage, _maxCellVoltage);
    Serial.printf("getNormalizedSoC: packV=%.2f, maxV=%.2f, cells=%u, pct=%.1f\n", packV, _maxVoltage, (unsigned)cells, pct);

    return normalizePercentage(pct);
}

void FuelGaugeClass::setCellVoltageRange(float minCellV, float maxCellV)
{
    _minCellVoltage = minCellV;
    _maxCellVoltage = maxCellV;
}
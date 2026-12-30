#pragma once

#include <Wire.h>
#include <Adafruit_INA219.h>
#include "persistence.h"
#include "resources/utils/battery_policy.h"

// Number of cells in series. 0 = work it out from the voltage and remember it.
// Setting it (e.g. -D HYPHEN_BATTERY_CELLS=3) is the most reliable choice for a
// fleet that always ships the same pack.
#ifndef HYPHEN_BATTERY_CELLS
#define HYPHEN_BATTERY_CELLS 0
#endif

enum GaugeType
{
    SOL = 0x40,
    VCELL = 0x41,
};

class FuelGaugeClass
{
public:
    FuelGaugeClass();

    // Call once at startup
    void init();

    // Every value is NAN while its chip does not answer, and is then sent as null.

    // Voltage of the whole battery
    float getVCell();

    // Get overall SoC (%) between floor and observed max
    float getNormalizedSoC();

    // False when the gauge does not answer. The charge is NAN then.
    bool batteryPresent();

    // Optionally override default floor/full per-cell voltages
    void setCellVoltageRange(float minCellV, float maxCellV);

    float getShuntVoltage_mV();
    float getCurrent_mA();
    float getPower_mW();
    float getSolarVCell();
    float getSolarShuntVoltage_mV();
    float getSolarCurrent_mA();
    float getSolarPower_mW();

private:
    // Detect how many cells in series (1–3)
    hyphen::battery::CellCounter _cells{HYPHEN_BATTERY_CELLS};
    uint8_t _calibratedCells = 0; // count that _maxVoltage belongs to
    uint8_t _detectCellCount(float packV);
    const char *CELL_COUNT_KEY = "cells";
    float simDelta = 0.2f;
    float getSimulatedMaxVoltage(uint8_t cellCount);

    // Load / seed calibration for observed max
    void _loadCalibration(uint8_t cellCount);

    // Update observed max if we ever see a higher voltage
    void _updateCalibration(float packV, uint8_t cellCount);

    // Storage key based on cell count
    char _storageKey[20];

    // INA219 instances for battery (and solar if you keep that)
    Adafruit_INA219 ina219_battery;
    Adafruit_INA219 ina219_solar; // if still needed
    float lastread = -1;
    float lastSmoothed = 0; // last smoothed value
    unsigned long readTime = 0;
    float normalizePercentage(float);

    Persistence persist;          // your flash-backed key/value wrapper
    float _maxVoltage = 0;        // highest pack voltage seen
    float _minCellVoltage = 3.0f; // default cutoff per cell
    float _maxCellVoltage = 4.2f; // default full per cell
};
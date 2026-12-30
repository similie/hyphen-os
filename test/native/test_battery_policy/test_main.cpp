// Native tests for src/resources/utils/battery_policy.h: pack-size detection and
// the charge estimate that autoLowPowerMode() acts on.
#include <unity.h>

#include "resources/utils/battery_policy.h"

using namespace hyphen::battery;

void setUp() {}
void tearDown() {}

static const float MAX_CELL = 4.2f;
static const float MIN_CELL = 3.0f;

void test_full_packs_are_identified() {
  TEST_ASSERT_EQUAL_UINT8(1, cellsForVoltage(4.2f, MAX_CELL));
  TEST_ASSERT_EQUAL_UINT8(2, cellsForVoltage(8.4f, MAX_CELL));
  TEST_ASSERT_EQUAL_UINT8(3, cellsForVoltage(12.6f, MAX_CELL));
}

void test_booting_on_a_low_three_cell_pack_is_still_three_cells() {
  // The old 10.5 V cut-off called all of these 2 cells.
  TEST_ASSERT_EQUAL_UINT8(3, cellsForVoltage(10.4f, MAX_CELL));
  TEST_ASSERT_EQUAL_UINT8(3, cellsForVoltage(9.0f, MAX_CELL));
}

void test_draining_pack_keeps_its_cell_count() {
  CellCounter c;
  for (float v = 12.4f; v > 7.0f; v -= 0.05f) {
    TEST_ASSERT_EQUAL_UINT8(3, c.update(v, MAX_CELL));
  }
}

void test_reported_charge_never_rises_while_draining() {
  CellCounter c;
  float last = 101.0f;
  for (float v = 12.4f; v > 7.0f; v -= 0.05f) {
    const float pct = percent(v, 12.4f, c.update(v, MAX_CELL), MIN_CELL, MAX_CELL);
    TEST_ASSERT_TRUE(pct <= last);
    last = pct;
  }
  TEST_ASSERT_EQUAL_FLOAT(0.0f, last);
}

void test_one_spike_does_not_change_the_count() {
  CellCounter c;
  c.update(3.9f, MAX_CELL);
  TEST_ASSERT_EQUAL_UINT8(1, c.update(12.0f, MAX_CELL));
  TEST_ASSERT_EQUAL_UINT8(1, c.update(3.9f, MAX_CELL));
  TEST_ASSERT_EQUAL_UINT8(1, c.update(12.0f, MAX_CELL));
}

void test_steady_higher_voltage_corrects_the_count() {
  CellCounter c;
  c.update(3.9f, MAX_CELL);
  c.update(12.0f, MAX_CELL);
  c.update(12.0f, MAX_CELL);
  TEST_ASSERT_EQUAL_UINT8(3, c.update(12.0f, MAX_CELL));
}

void test_missing_gauge_is_not_an_empty_battery() {
  TEST_ASSERT_FALSE(plausible(0.0f));
  TEST_ASSERT_FALSE(plausible(NAN));
  TEST_ASSERT_TRUE(plausible(3.0f));
  CellCounter c;
  c.update(12.0f, MAX_CELL);
  TEST_ASSERT_EQUAL_UINT8(3, c.update(0.0f, MAX_CELL));
}

void test_fixed_count_wins() {
  CellCounter c(2);
  TEST_ASSERT_EQUAL_UINT8(2, c.update(12.0f, MAX_CELL));
}

void test_reboot_on_a_nearly_empty_pack_uses_the_remembered_count() {
  CellCounter c;
  c.remember(3, 8.3f);  // would look like a full 2-cell pack
  TEST_ASSERT_EQUAL_UINT8(3, c.update(8.3f, MAX_CELL));
}

void test_smaller_battery_replaces_the_remembered_count() {
  CellCounter c;
  c.remember(3, 4.0f);
  TEST_ASSERT_EQUAL_UINT8(1, c.update(4.0f, MAX_CELL));
  CellCounter d;
  d.remember(200, 12.0f);  // garbage from flash
  TEST_ASSERT_EQUAL_UINT8(3, d.update(12.0f, MAX_CELL));
}

void test_an_unplugged_gauge_has_no_voltage() {
  const float none[5] = {NAN, NAN, NAN, NAN, NAN};
  TEST_ASSERT_TRUE(isnan(voltageOf(none, 5)));
  TEST_ASSERT_FALSE(plausible(voltageOf(none, 5)));
  // Two of five could be chance, three are enough.
  const float loose[5] = {8.1f, NAN, NAN, 8.1f, NAN};
  TEST_ASSERT_TRUE(isnan(voltageOf(loose, 5)));
  const float one_missing[5] = {8.0f, 8.1f, NAN, 12.0f, 8.1f};
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 8.1f, voltageOf(one_missing, 5));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_full_packs_are_identified);
  RUN_TEST(test_booting_on_a_low_three_cell_pack_is_still_three_cells);
  RUN_TEST(test_draining_pack_keeps_its_cell_count);
  RUN_TEST(test_reported_charge_never_rises_while_draining);
  RUN_TEST(test_one_spike_does_not_change_the_count);
  RUN_TEST(test_steady_higher_voltage_corrects_the_count);
  RUN_TEST(test_missing_gauge_is_not_an_empty_battery);
  RUN_TEST(test_an_unplugged_gauge_has_no_voltage);
  RUN_TEST(test_fixed_count_wins);
  RUN_TEST(test_reboot_on_a_nearly_empty_pack_uses_the_remembered_count);
  RUN_TEST(test_smaller_battery_replaces_the_remembered_count);
  return UNITY_END();
}

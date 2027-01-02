// Native tests for ota_policy.h, pin_policy.h and sensor_math.h.
#include <unity.h>

#include "resources/utils/ota_policy.h"
#include "resources/utils/pin_policy.h"
#include "resources/utils/sensor_math.h"

using namespace hyphen;

void setUp() {}
void tearDown() {}

// ---- updates
void test_update_without_progress_is_abandoned() {
  TEST_ASSERT_FALSE(ota::stalled(0, 100000, 399999, 300000, 3600000));
  TEST_ASSERT_TRUE(ota::stalled(0, 100000, 400000, 300000, 3600000));
}

void test_endless_trickle_is_abandoned() {
  TEST_ASSERT_TRUE(ota::stalled(0, 3599999, 3600000, 300000, 3600000));
}

void test_new_image_must_reach_the_server() {
  TEST_ASSERT_TRUE(ota::judge(true, false, 1000, 60000) == ota::Trial::NOTHING);
  TEST_ASSERT_TRUE(ota::judge(true, true, 1000, 60000) == ota::Trial::CONFIRM);
  TEST_ASSERT_TRUE(ota::judge(true, false, 60000, 60000) == ota::Trial::ROLL_BACK);
}

void test_proven_image_is_never_rolled_back() {
  TEST_ASSERT_TRUE(ota::judge(false, false, 0xFFFFFFFF, 60000) == ota::Trial::NOTHING);
}

// ---- pins
void test_board_pins_are_refused_always() {
  const int bad[] = {-1, 6, 7, 11, 16, 17, 4, 25, 26, 27, 32, 40, 99};
  for (int p : bad) {
    TEST_ASSERT_FALSE(pins::allowed(p, false, true));
    TEST_ASSERT_FALSE(pins::allowed(p, false, false));
  }
}

void test_shared_pins_are_refused_only_for_new_devices() {
  TEST_ASSERT_FALSE(pins::allowed(18, false, true));
  TEST_ASSERT_TRUE(pins::allowed(18, false, false));
  TEST_ASSERT_FALSE(pins::allowed(0, true, true));
  TEST_ASSERT_FALSE(pins::allowed(15, false, true));
}

void test_sensor_and_relay_pins() {
  TEST_ASSERT_TRUE(pins::allowed(13, false, true));
  TEST_ASSERT_TRUE(pins::allowed(2, true, true));
  TEST_ASSERT_TRUE(pins::allowed(39, false, true));
  TEST_ASSERT_FALSE(pins::allowed(39, true, true));  // input only
}

// ---- readings
static const int NONE = -9999;

void test_water_level_is_the_middle_reading() {
  const int v[] = {120, 150, 151, 152, 400, NONE, NONE};
  TEST_ASSERT_EQUAL_INT(151, sensor::medianOfValid(v, 7, NONE));
}

void test_no_echo_at_all_is_reported_as_no_value() {
  const int v[] = {NONE, NONE};
  TEST_ASSERT_EQUAL_INT(NONE, sensor::medianOfValid(v, 2, NONE));
}

void test_light_rain_is_not_rounded_away() {
  const float v[] = {0.017f, 0.034f, -9999.0f, 0.017f};
  TEST_ASSERT_FLOAT_WITHIN(0.0005f, 0.068f, sensor::sumOfValid(v, 4, -9999.0f, 100.0f));
}

void test_rain_glitch_is_skipped_and_empty_is_no_value() {
  const float v[] = {1.0f, 5000.0f, 2.0f};
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 3.0f, sensor::sumOfValid(v, 3, -9999.0f, 100.0f));
  const float none[] = {-9999.0f};
  TEST_ASSERT_EQUAL_FLOAT(-9999.0f, sensor::sumOfValid(none, 1, -9999.0f, 100.0f));
}

void test_accelerometer_sign() {
  TEST_ASSERT_EQUAL_INT(-1, sensor::signed12(0xF0, 0xFF));
  TEST_ASSERT_EQUAL_INT(-2048, sensor::signed12(0x00, 0x80));
  TEST_ASSERT_EQUAL_INT(2047, sensor::signed12(0xF0, 0x7F));
  TEST_ASSERT_EQUAL_INT(1, sensor::signed12(0x10, 0x00));
}

void test_flow_volume_uses_real_time() {
  // steady flow: ten seconds in one go equal ten single seconds
  const float one = sensor::flowMillilitres(5, 1000, 6.5f, 1.91f);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, (5 / 6.5f + 1.91f) * 1000 / 60, one);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 10 * one, sensor::flowMillilitres(50, 10000, 6.5f, 1.91f));
  // a drip: 6 pulses in a blocked minute equal 6 seconds with one pulse each
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 6 * sensor::flowMillilitres(1, 1000, 6.5f, 1.91f),
                           sensor::flowMillilitres(6, 60000, 6.5f, 1.91f));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, sensor::flowMillilitres(0, 60000, 6.5f, 1.91f));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, sensor::flowMillilitres(1, 1000, 6.5f, -5.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, sensor::pulsesPerSecond(100, 10000));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, sensor::pulsesPerSecond(5, 0));
}

void test_sdi12_good_replies() {
  TEST_ASSERT_TRUE(sensor::sdi12ReplyOk("0+1843.2+22.1+1\r\n", '0'));
  TEST_ASSERT_TRUE(sensor::sdi12ReplyOk("3-12.5+4\r\n", '3'));
  TEST_ASSERT_TRUE(sensor::sdi12ReplyOk("\x7f" "0+1.0\r\n", '0'));  // stray lead-in
}

void test_sdi12_bad_replies() {
  TEST_ASSERT_FALSE(sensor::sdi12ReplyOk("", '0'));
  TEST_ASSERT_FALSE(sensor::sdi12ReplyOk(nullptr, '0'));
  TEST_ASSERT_FALSE(sensor::sdi12ReplyOk("1+1843.2\r\n", '0'));   // other sensor
  TEST_ASSERT_FALSE(sensor::sdi12ReplyOk("0+1843.2+2", '0'));     // cut off
  TEST_ASSERT_FALSE(sensor::sdi12ReplyOk("0\r\n", '0'));          // no values
  TEST_ASSERT_FALSE(sensor::sdi12ReplyOk("+22.1\r\n", '0'));      // tail of a late reply
}

// What a weather sensor says, and the same with "+9" lost in the middle: 2.12 and 99.98 run
// into one, and everything behind them is one place too early.
static const char *const WEATHER =
    "0+0+0.000+0+0+0.03+307.0+0.06+24.1+2.12+99.98+0.702+24.6+87.1+80.9+0+0.02-0.03\r\n";
static const char *const SHIFTED =
    "0+0+0.000+0+0+0.03+307.0+0.06+24.1+2.129.98+0.702+24.6+87.1+80.9+0+0.02-0.03\r\n";

void test_sdi12_counts_values() {
  TEST_ASSERT_EQUAL(17, sensor::sdi12Values(WEATHER));
  TEST_ASSERT_EQUAL(16, sensor::sdi12Values(SHIFTED));
  TEST_ASSERT_EQUAL(2, sensor::sdi12Values("3-12.5+4\r\n+1"));
  TEST_ASSERT_EQUAL(0, sensor::sdi12Values("0\r\n"));
  TEST_ASSERT_EQUAL(0, sensor::sdi12Values(nullptr));
}

void test_sdi12_shifted_reply_is_refused() {
  TEST_ASSERT_TRUE(sensor::sdi12ReplyOk(SHIFTED, '0'));  // looks complete
  sensor::ValueCount values;
  TEST_ASSERT_FALSE(values.right(16, 17));  // also as the very first one
  TEST_ASSERT_TRUE(values.right(17, 17));
  TEST_ASSERT_FALSE(values.right(16, 17));
  TEST_ASSERT_TRUE(values.right(17, 17));
  TEST_ASSERT_FALSE(values.right(18, 17));
  TEST_ASSERT_FALSE(values.right(16, 17));
  TEST_ASSERT_FALSE(values.right(0, 17));
  TEST_ASSERT_FALSE(values.right(0, 17));  // none at all never counts
}

void test_sdi12_another_sensor_is_taken_the_second_time() {
  sensor::ValueCount values;
  TEST_ASSERT_FALSE(values.right(3, 4));
  TEST_ASSERT_TRUE(values.right(3, 4));
  TEST_ASSERT_TRUE(values.right(3, 4));  // usual from now on
  TEST_ASSERT_FALSE(values.right(2, 4));
  TEST_ASSERT_TRUE(values.right(3, 4));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_update_without_progress_is_abandoned);
  RUN_TEST(test_endless_trickle_is_abandoned);
  RUN_TEST(test_new_image_must_reach_the_server);
  RUN_TEST(test_proven_image_is_never_rolled_back);
  RUN_TEST(test_board_pins_are_refused_always);
  RUN_TEST(test_shared_pins_are_refused_only_for_new_devices);
  RUN_TEST(test_sensor_and_relay_pins);
  RUN_TEST(test_water_level_is_the_middle_reading);
  RUN_TEST(test_no_echo_at_all_is_reported_as_no_value);
  RUN_TEST(test_light_rain_is_not_rounded_away);
  RUN_TEST(test_rain_glitch_is_skipped_and_empty_is_no_value);
  RUN_TEST(test_accelerometer_sign);
  RUN_TEST(test_flow_volume_uses_real_time);
  RUN_TEST(test_sdi12_good_replies);
  RUN_TEST(test_sdi12_bad_replies);
  RUN_TEST(test_sdi12_counts_values);
  RUN_TEST(test_sdi12_shifted_reply_is_refused);
  RUN_TEST(test_sdi12_another_sensor_is_taken_the_second_time);
  return UNITY_END();
}

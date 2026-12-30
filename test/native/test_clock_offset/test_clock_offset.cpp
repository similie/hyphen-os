// Native tests for src/resources/utils/clock_offset.h.
#include <unity.h>

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <initializer_list>

#include "resources/utils/clock_offset.h"

using namespace hyphen::clock_offset;

void setUp() {}
void tearDown() {}

void test_hours_as_they_are_typed() {
  TEST_ASSERT_EQUAL_INT(540, parse("9"));
  TEST_ASSERT_EQUAL_INT(0, parse("0"));
  TEST_ASSERT_EQUAL_INT(330, parse("5.5"));
  TEST_ASSERT_EQUAL_INT(345, parse("5.75"));
  TEST_ASSERT_EQUAL_INT(345, parse("+5:45"));
  TEST_ASSERT_EQUAL_INT(-210, parse("-3.5"));
  TEST_ASSERT_EQUAL_INT(-210, parse(" -3:30 "));
  TEST_ASSERT_EQUAL_INT(-60, parse("-1"));
  TEST_ASSERT_EQUAL_INT(-720, parse("-12"));
  TEST_ASSERT_EQUAL_INT(840, parse("14"));
}

void test_what_is_no_clock_is_refused() {
  const char *wrong[] = {"", "-", "abc", "9x", "14.25", "-12.5", "15", "5.1",
                         "5:5", "5:60", "5:300", "5.5:30", "1e3", "nan", "--3"};
  for (const char *text : wrong) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(kInvalid, parse(text), text);
  }
  TEST_ASSERT_EQUAL_INT(kInvalid, parse(nullptr));
}

void test_settings_of_older_firmware_still_count() {
  for (int hours = -12; hours <= 12; hours++) {
    TEST_ASSERT_EQUAL_INT(hours * 60, fromSaved(hours));
    TEST_ASSERT_EQUAL_INT(hours, toSaved(hours * 60));
  }
}

void test_every_clock_survives_a_restart() {
  for (int minutes = kEarliest; minutes <= kLatest; minutes += 15) {
    TEST_ASSERT_EQUAL_INT(minutes, fromSaved(toSaved(minutes)));
  }
  TEST_ASSERT_EQUAL_INT(kInvalid, fromSaved(-1431655766));  // empty flash
  TEST_ASSERT_EQUAL_INT(kInvalid, fromSaved(17));
}

void test_the_system_clock_agrees() {
  for (int minutes = kEarliest; minutes <= kLatest; minutes += 15) {
    char zone[16];
    posix(minutes, zone, sizeof(zone));
    setenv("TZ", zone, 1);
    tzset();
    for (time_t at : {1767225600, 1783944000}) {  // January and July
      const struct tm *local = localtime(&at);
      TEST_ASSERT_EQUAL_INT_MESSAGE(minutes * 60, local->tm_gmtoff, zone);
    }
  }
}

// The modem and the time service say it in UTC, on a device with any zone.
void test_utc_is_read_as_utc_in_every_zone() {
  for (const char *zone : {"UTC+00:00", "UTC-09:00", "UTC-05:45", "UTC+12:00"}) {
    setenv("TZ", zone, 1);
    tzset();
    // Leap days, the ends of years, and two moments with a known answer.
    for (time_t at : {(time_t)0, (time_t)951782399, (time_t)951782400, (time_t)1709164800,
                      (time_t)1709251200, (time_t)1767225599, (time_t)1767225600, (time_t)1798630190}) {
      struct tm utc;
      gmtime_r(&at, &utc);
      utc.tm_isdst = -1;
      TEST_ASSERT_EQUAL_INT_MESSAGE(at, fromUtc(utc), zone);
    }
    // Every day of 40 years.
    for (time_t at = 1767225600; at < 1767225600 + 40LL * 366 * 86400; at += 86400 + 61) {
      struct tm utc;
      gmtime_r(&at, &utc);
      if (fromUtc(utc) != at) {
        TEST_FAIL_MESSAGE("a day is wrong");
      }
    }
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_hours_as_they_are_typed);
  RUN_TEST(test_what_is_no_clock_is_refused);
  RUN_TEST(test_settings_of_older_firmware_still_count);
  RUN_TEST(test_every_clock_survives_a_restart);
  RUN_TEST(test_the_system_clock_agrees);
  RUN_TEST(test_utc_is_read_as_utc_in_every_zone);
  return UNITY_END();
}

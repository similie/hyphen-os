// Native tests for position_search.h: which place counts, and when the search is over.
#include <unity.h>

#include "resources/utils/position_search.h"

using namespace hyphen::position;

void setUp() {}
void tearDown() {}

static const uint32_t MOST = 180000;

static Place place(float hdop, uint8_t satellites, uint32_t at = 1) {
  Place p;
  p.lat = -1;
  p.lng = 2;
  p.hdop = hdop;
  p.satellites = satellites;
  p.at = at;
  return p;
}

void test_it_goes_on_a_little_after_enough_satellites_and_takes_the_newest() {
  Search s;
  s.start(1000, MOST);
  TEST_ASSERT_TRUE(s.due(1000));
  TEST_ASSERT_FALSE(s.due(2000));
  TEST_ASSERT_FALSE(s.heard(nullptr, 0, 1000));
  const Place first = place(1.1f, 8, 10), better = place(0.6f, 23, 20), later = place(0.7f, 25, 30);
  TEST_ASSERT_TRUE(s.due(12000));
  TEST_ASSERT_FALSE(s.heard(&first, 0, 12000));
  TEST_ASSERT_FALSE(s.heard(&better, 0, 16000));
  TEST_ASSERT_FALSE(s.heard(&later, 0, 28000)); // 16 s after the first place, 12 after enough satellites
  TEST_ASSERT_TRUE(s.heard(&later, 0, 31000));
  TEST_ASSERT_TRUE(s.found());
  TEST_ASSERT_EQUAL_UINT32(30, s.place().at);
  TEST_ASSERT_FALSE(s.running());
  TEST_ASSERT_FALSE(s.heard(&better, 0, 25000)); // over only once
  TEST_ASSERT_FALSE(s.due(60000));
}

void test_of_two_that_are_as_good_the_newer_one_counts() {
  Search s;
  s.start(0, MOST);
  const Place one = place(0.6f, 20, 10), two = place(0.6f, 20, 11);
  s.heard(&one, 0, 1000);
  TEST_ASSERT_TRUE(s.heard(&two, 0, 16000));
  TEST_ASSERT_EQUAL_UINT32(11, s.place().at);
}

void test_with_little_sky_it_waits_to_the_end_and_takes_what_it_has() {
  Search s;
  s.start(0, MOST);
  const Place poor = place(4.0f, 4);
  for (uint32_t now = 30000; now < MOST; now += 3000) {
    TEST_ASSERT_FALSE(s.heard(&poor, 0, now));
  }
  TEST_ASSERT_TRUE(s.heard(nullptr, 0, MOST));
  TEST_ASSERT_TRUE(s.found());
  TEST_ASSERT_EQUAL_FLOAT(4.0f, s.place().hdop);
}

void test_enough_satellites_count_more_than_hdop() {
  Search s;
  s.start(0, MOST);
  const Place indoors = place(0.9f, 14, 10), outdoors = place(1.2f, 16, 20), again = place(0.8f, 15, 30);
  s.heard(&indoors, 0, 1000);
  TEST_ASSERT_FALSE(s.heard(&indoors, 0, 20000)); // it looks on for more of them
  TEST_ASSERT_FALSE(s.heard(&outdoors, 0, 23000));
  TEST_ASSERT_TRUE(s.heard(&outdoors, 0, 38000));
  TEST_ASSERT_EQUAL_UINT32(20, s.place().at);
  s.start(0, MOST);
  s.heard(&outdoors, 0, 1000);
  s.heard(&again, 0, 4000);
  TEST_ASSERT_EQUAL_UINT32(20, s.place().at);
}

// As a real modem said it outdoors, every 3 seconds.
void test_the_altitude_gets_time_after_a_jump_in_satellites() {
  Search s;
  s.start(0, MOST);
  uint32_t now = 30000;
  Place p = place(1.0f, 13);
  p.alt = 166.2f;
  for (int i = 0; i < 15; i++, now += 3000) {
    TEST_ASSERT_FALSE(s.heard(&p, 0, now)); // stands still, and is wrong
  }
  const float after[] = {165.2f, 163.6f, 162.4f, 161.9f, 161.8f, 161.8f};
  for (int i = 0; i < 6; i++, now += 3000) {
    p = place(0.7f, i ? 23 : 21);
    p.alt = after[i];
    TEST_ASSERT_EQUAL(i == 5, s.heard(&p, 0, now));
  }
  TEST_ASSERT_EQUAL_FLOAT(161.8f, s.place().alt);
}

void test_losing_satellites_starts_the_waiting_again() {
  Search s;
  s.start(0, MOST);
  const Place enough = place(0.9f, 16, 10), fewer = place(0.9f, 15, 20), more = place(0.8f, 21, 30);
  s.heard(&enough, 0, 1000);
  s.heard(&fewer, 0, 4000);
  TEST_ASSERT_FALSE(s.heard(&fewer, 0, 20000));
  TEST_ASSERT_EQUAL_UINT32(10, s.place().at); // still the best so far
  TEST_ASSERT_FALSE(s.heard(&more, 0, 40000));
  TEST_ASSERT_FALSE(s.heard(nullptr, 0, 46000)); // the modem was busy
  TEST_ASSERT_FALSE(s.heard(&more, 0, 56000));
  TEST_ASSERT_TRUE(s.heard(&more, 0, 71000));
  TEST_ASSERT_EQUAL_UINT32(30, s.place().at);
}

void test_no_sky_no_place() {
  Search s;
  s.start(0, MOST);
  TEST_ASSERT_FALSE(s.heard(nullptr, 0, MOST - 1));
  TEST_ASSERT_TRUE(s.heard(nullptr, 0, MOST));
  TEST_ASSERT_FALSE(s.found());
}

void test_a_guess_is_no_place() {
  Search s;
  s.start(0, MOST);
  const Place guess = place(25.0f, 3), unsaid = place(0, 0);
  s.heard(&guess, 0, 5000);
  s.heard(&unsaid, 0, 8000);
  TEST_ASSERT_TRUE(s.heard(nullptr, 0, MOST));
  TEST_ASSERT_FALSE(s.found());
}

void test_a_place_from_before_does_not_count() {
  Search s;
  s.start(100000, MOST);
  const Place old = place(0.6f, 20);
  s.heard(&old, 50000, 101000);
  s.heard(&old, 2000, 101000); // found before somebody asked, the device may have moved
  TEST_ASSERT_FALSE(s.found());
  s.heard(&old, 900, 101000);
  TEST_ASSERT_TRUE(s.found());
}

void test_asking_again_starts_over() {
  Search s;
  s.start(0, MOST);
  const Place good = place(0.6f, 20, 5);
  s.heard(&good, 0, 1000);
  s.heard(&good, 0, 17000);
  TEST_ASSERT_FALSE(s.running());
  s.start(50000, MOST);
  TEST_ASSERT_TRUE(s.running());
  TEST_ASSERT_FALSE(s.found());
  TEST_ASSERT_TRUE(s.due(50000));
}

void test_the_clock_may_start_again_at_zero() {
  Search s;
  s.start(0xFFFFF000u, MOST);
  TEST_ASSERT_TRUE(s.due(0xFFFFF000u));
  TEST_ASSERT_FALSE(s.due(0xFFFFF800u));
  TEST_ASSERT_TRUE(s.due(0xFFFFF000u + 3000));
  const Place good = place(0.6f, 20);
  TEST_ASSERT_FALSE(s.heard(&good, 0, 100));
  TEST_ASSERT_TRUE(s.heard(&good, 0, 15200));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_it_goes_on_a_little_after_enough_satellites_and_takes_the_newest);
  RUN_TEST(test_the_altitude_gets_time_after_a_jump_in_satellites);
  RUN_TEST(test_losing_satellites_starts_the_waiting_again);
  RUN_TEST(test_of_two_that_are_as_good_the_newer_one_counts);
  RUN_TEST(test_with_little_sky_it_waits_to_the_end_and_takes_what_it_has);
  RUN_TEST(test_enough_satellites_count_more_than_hdop);
  RUN_TEST(test_no_sky_no_place);
  RUN_TEST(test_a_guess_is_no_place);
  RUN_TEST(test_a_place_from_before_does_not_count);
  RUN_TEST(test_asking_again_starts_over);
  RUN_TEST(test_the_clock_may_start_again_at_zero);
  return UNITY_END();
}

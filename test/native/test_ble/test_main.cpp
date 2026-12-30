// Native tests for the Bluetooth link logic: ble_protocol.h and ble_commands.h.
#include <unity.h>

#include "resources/utils/ble_commands.h"
#include "resources/utils/ble_protocol.h"

using namespace hyphen::ble;
using Result = Reassembler::Result;
using State = Session::State;
using Action = Session::Action;

void setUp() {}
void tearDown() {}

// ---- framing
static std::string roundTrip(const std::string &in, size_t frame, int *frames = nullptr) {
  Fragmenter f(in.data(), in.size(), frame);
  Reassembler r(8192);
  std::string buf(frame, '\0');
  int n = 0;
  Result last = Result::NEED_MORE;
  while (size_t len = f.next(reinterpret_cast<uint8_t *>(&buf[0]))) {
    TEST_ASSERT_TRUE(last == Result::NEED_MORE);
    TEST_ASSERT_TRUE(len <= frame);
    last = r.feed(reinterpret_cast<const uint8_t *>(buf.data()), len);
    n++;
  }
  TEST_ASSERT_TRUE(last == Result::COMPLETE);
  if (frames) *frames = n;
  return r.message();
}

void test_round_trip_at_every_size() {
  std::string msg;
  for (int i = 0; i < 300; i++) {
    TEST_ASSERT_TRUE(roundTrip(msg, 20) == msg);
    TEST_ASSERT_TRUE(roundTrip(msg, 244) == msg);
    msg += static_cast<char>('a' + i % 26);
  }
}

void test_counter_wraps_past_64_frames() {
  const std::string msg(19 * 200, 'x');
  int frames = 0;
  TEST_ASSERT_TRUE(roundTrip(msg, 20, &frames) == msg);
  TEST_ASSERT_EQUAL_INT(200, frames);
}

void test_lost_frame_is_detected_and_link_recovers() {
  Reassembler r(100);
  const uint8_t first[] = {kFirst | 0, 'a'};
  const uint8_t third[] = {kLast | 2, 'c'};
  const uint8_t whole[] = {kFirst | kLast, 'o', 'k'};
  TEST_ASSERT_TRUE(r.feed(first, 2) == Result::NEED_MORE);
  TEST_ASSERT_TRUE(r.feed(third, 2) == Result::ERROR);
  TEST_ASSERT_TRUE(r.feed(whole, 3) == Result::COMPLETE);
  TEST_ASSERT_TRUE(r.message() == "ok");
}

void test_oversize_and_empty_input_are_rejected() {
  Reassembler r(4);
  const uint8_t big[] = {kFirst | kLast, '1', '2', '3', '4', '5'};
  TEST_ASSERT_TRUE(r.feed(big, sizeof(big)) == Result::ERROR);
  TEST_ASSERT_TRUE(r.feed(big, 0) == Result::ERROR);
  TEST_ASSERT_TRUE(r.feed(nullptr, 3) == Result::ERROR);
}

// ---- button
static int holdFor(HoldButton &b, bool pressed, uint32_t from, uint32_t ms) {
  int fired = 0;
  for (uint32_t t = 0; t <= ms; t += 50) fired += b.update(pressed, from + t);
  return fired;
}

void test_hold_fires_once_per_press() {
  HoldButton b(3000, 1000);
  holdFor(b, false, 0, 2000);
  TEST_ASSERT_EQUAL_INT(1, holdFor(b, true, 2050, 20000));
  holdFor(b, false, 22100, 2000);
  TEST_ASSERT_EQUAL_INT(1, holdFor(b, true, 24150, 4000));
}

void test_short_press_does_nothing() {
  HoldButton b(3000, 1000);
  holdFor(b, false, 0, 2000);
  TEST_ASSERT_EQUAL_INT(0, holdFor(b, true, 2050, 2900));
}

void test_pin_stuck_low_from_boot_never_fires() {
  HoldButton b(3000, 1000);
  TEST_ASSERT_EQUAL_INT(0, holdFor(b, true, 0, 600000));
}

void test_noisy_pin_never_fires() {
  HoldButton b(3000, 1000);
  int fired = 0;
  for (uint32_t t = 0; t < 600000; t += 50) fired += b.update((t / 50) % 3 != 0, t);
  TEST_ASSERT_EQUAL_INT(0, fired);
}

void test_a_slipping_contact_still_counts() {
  HoldButton b(3000, 1000);
  holdFor(b, false, 0, 2000);
  int fired = 0;
  for (uint32_t t = 2050; t < 5500; t += 50) {
    const bool slip = t == 3000 || t == 4000 || t == 4050 || t == 4100;
    fired += b.update(!slip, t);
  }
  TEST_ASSERT_EQUAL_INT(1, fired);
}

void test_a_real_release_starts_again() {
  HoldButton b(3000, 1000);
  holdFor(b, false, 0, 2000);
  TEST_ASSERT_EQUAL_INT(0, holdFor(b, true, 2050, 1500));
  TEST_ASSERT_TRUE(b.pressed());
  holdFor(b, false, 3600, 1500);
  TEST_ASSERT_FALSE(b.pressed());
  TEST_ASSERT_UINT32_WITHIN(60, 1550, b.heldMs());
  TEST_ASSERT_EQUAL_INT(1, holdFor(b, true, 5150, 3300));
}

void test_a_pin_with_nothing_on_it_never_fires() {
  // It slips at least once every 700 ms, so more than three times in a press.
  for (uint32_t period = 2; period <= 14; period++) {
    HoldButton b(3000, 1000);
    int fired = holdFor(b, false, 0, 2000);
    for (uint32_t i = 0; i < 6000; i++) {
      fired += b.update(i % period != 0, 2050 + i * 50);
    }
    TEST_ASSERT_EQUAL_INT(0, fired);
  }
}

// ---- session
void test_window_closes_when_nobody_connects() {
  Session s;
  s.open(1000);
  TEST_ASSERT_TRUE(s.poll(1000 + 299999) == Action::NONE);
  TEST_ASSERT_TRUE(s.poll(1000 + 300000) == Action::CLOSE);
}

void test_unpaired_phone_is_dropped() {
  Session s;
  s.open(0);
  s.onConnected(10000);
  TEST_ASSERT_TRUE(s.poll(69999) == Action::NONE);
  TEST_ASSERT_TRUE(s.poll(70000) == Action::DROP_PEER);
}

void test_reconnecting_stranger_cannot_extend_the_window() {
  Session s;
  s.open(0);
  for (uint32_t t = 0; t < 300000; t += 20000) {
    s.onConnected(t);
    s.onDisconnected(t + 10000);
  }
  TEST_ASSERT_TRUE(s.poll(300000) == Action::CLOSE);
}

void test_three_wrong_codes_close_the_window() {
  Session s;
  s.open(0);
  for (int i = 0; i < 3; i++) {
    TEST_ASSERT_TRUE(s.poll(i * 100) == Action::NONE);
    s.onConnected(i * 100);
    s.onPaired(false, i * 100 + 50);
    s.onDisconnected(i * 100 + 60);
  }
  TEST_ASSERT_TRUE(s.poll(400) == Action::CLOSE);
}

void test_wrong_code_counts_even_if_the_disconnect_came_first() {
  Session s;
  s.open(0);
  for (int i = 0; i < 3; i++) {
    s.onConnected(i);
    s.onDisconnected(i);
    s.onPaired(false, i);
  }
  TEST_ASSERT_TRUE(s.poll(10) == Action::CLOSE);
}

void test_paired_session_lives_on_activity() {
  Session s;
  s.open(0);
  s.onConnected(1000);
  s.onPaired(true, 2000);
  TEST_ASSERT_TRUE(s.isReady());
  s.onActivity(500000);
  TEST_ASSERT_TRUE(s.poll(1099999) == Action::NONE);
  TEST_ASSERT_TRUE(s.poll(1100000) == Action::CLOSE);
}

void test_paired_phone_may_come_back() {
  Session s;
  s.open(0);
  s.onConnected(0);
  s.onPaired(true, 0);
  s.onDisconnected(400000);
  TEST_ASSERT_TRUE(s.state() == State::ADVERTISING);
  TEST_ASSERT_TRUE(s.poll(500000) == Action::NONE);
  TEST_ASSERT_TRUE(s.poll(700000) == Action::CLOSE);
}

void test_pairing_result_is_ignored_when_not_connected() {
  Session s;
  s.onPaired(true, 0);
  TEST_ASSERT_FALSE(s.isOpen());
  s.open(0);
  s.onPaired(true, 0);
  TEST_ASSERT_FALSE(s.isReady());
}

void test_session_survives_clock_rollover() {
  Session s;
  s.open(0xFFFFFF00u);
  TEST_ASSERT_TRUE(s.poll(0x00000100u) == Action::NONE);
}

// ---- pairing code
void test_pem_body_ignores_formatting() {
  const char unixPem[] = "-----BEGIN RSA PRIVATE KEY-----\nQUJD\nREVG\n-----END RSA PRIVATE KEY-----\n";
  const char dosPem[] = "\r\n-----BEGIN RSA PRIVATE KEY-----\r\nQUJD\r\nREVG\r\n-----END RSA PRIVATE KEY-----";
  TEST_ASSERT_EQUAL_STRING("QUJDREVG", pemBody(unixPem, strlen(unixPem)).c_str());
  TEST_ASSERT_EQUAL_STRING("QUJDREVG", pemBody(dosPem, strlen(dosPem)).c_str());
  TEST_ASSERT_EQUAL_STRING("", pemBody("nonsense", 8).c_str());
  TEST_ASSERT_EQUAL_STRING("", pemBody(nullptr, 0).c_str());
}

void test_code_is_always_six_digits_or_fewer() {
  const uint8_t max[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  const uint8_t one[8] = {0, 0, 0, 0, 0, 0, 0, 1};
  TEST_ASSERT_EQUAL_UINT32(551615, codeFromDigest(max));  // 2^64-1 mod 10^6
  TEST_ASSERT_EQUAL_UINT32(1, codeFromDigest(one));
}

// ---- commands
static const char *parse(const char *json, Request &r) {
  return parseRequest(json, strlen(json), r);
}

void test_parse_call() {
  Request r;
  TEST_ASSERT_NULL(parse("{\"id\":7,\"op\":\"call\",\"name\":\"addDevice\",\"arg\":\"rain_gauge\"}", r));
  TEST_ASSERT_EQUAL_INT(7, (int)r.id);
  TEST_ASSERT_EQUAL_STRING("addDevice", r.name.c_str());
  TEST_ASSERT_EQUAL_STRING("rain_gauge", r.arg.c_str());
  TEST_ASSERT_TRUE(routeFor(r.op) == Route::MAIN_LOOP);
}

void test_bad_requests_are_refused() {
  Request r;
  TEST_ASSERT_EQUAL_STRING("bad_json", parse("{\"id\":", r));
  TEST_ASSERT_EQUAL_STRING("unknown_op", parse("{\"id\":1}", r));
  TEST_ASSERT_EQUAL_STRING("unknown_op", parse("{\"id\":1,\"op\":\"format\"}", r));
  TEST_ASSERT_EQUAL_STRING("bad_name", parse("{\"id\":1,\"op\":\"call\"}", r));
  TEST_ASSERT_EQUAL_STRING("bad_name", parse("{\"id\":1,\"op\":\"get\",\"name\":\"a/b\"}", r));
}

void test_status_is_answered_without_the_main_loop() {
  TEST_ASSERT_TRUE(routeFor("status") == Route::BLUETOOTH_TASK);
  TEST_ASSERT_TRUE(routeFor("last") == Route::BLUETOOTH_TASK);
}

static void assertJson(const String &s) {
  JsonDocument d;
  TEST_ASSERT_FALSE(deserializeJson(d, s.c_str()));
}

void test_replies_are_valid_json() {
  assertJson(okReply(3, ""));
  assertJson(okReply(3, "{\"value\":1}"));
  assertJson(errorReply(3, "busy"));
  assertJson(pendingReply(3));
  assertJson(payloadEvent("Hy/Post/Black", "{\"a\":1}", true));
  assertJson(logEvent("quote \" backslash \\ newline \n end"));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_round_trip_at_every_size);
  RUN_TEST(test_counter_wraps_past_64_frames);
  RUN_TEST(test_lost_frame_is_detected_and_link_recovers);
  RUN_TEST(test_oversize_and_empty_input_are_rejected);
  RUN_TEST(test_hold_fires_once_per_press);
  RUN_TEST(test_short_press_does_nothing);
  RUN_TEST(test_pin_stuck_low_from_boot_never_fires);
  RUN_TEST(test_noisy_pin_never_fires);
  RUN_TEST(test_a_slipping_contact_still_counts);
  RUN_TEST(test_a_real_release_starts_again);
  RUN_TEST(test_a_pin_with_nothing_on_it_never_fires);
  RUN_TEST(test_window_closes_when_nobody_connects);
  RUN_TEST(test_unpaired_phone_is_dropped);
  RUN_TEST(test_reconnecting_stranger_cannot_extend_the_window);
  RUN_TEST(test_three_wrong_codes_close_the_window);
  RUN_TEST(test_wrong_code_counts_even_if_the_disconnect_came_first);
  RUN_TEST(test_paired_session_lives_on_activity);
  RUN_TEST(test_paired_phone_may_come_back);
  RUN_TEST(test_pairing_result_is_ignored_when_not_connected);
  RUN_TEST(test_session_survives_clock_rollover);
  RUN_TEST(test_pem_body_ignores_formatting);
  RUN_TEST(test_code_is_always_six_digits_or_fewer);
  RUN_TEST(test_parse_call);
  RUN_TEST(test_bad_requests_are_refused);
  RUN_TEST(test_status_is_answered_without_the_main_loop);
  RUN_TEST(test_replies_are_valid_json);
  return UNITY_END();
}

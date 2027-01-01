// Native tests for settings_policy.h: what can change over the air, and when it stays.
#include <unity.h>

#include <string>

#include "resources/utils/settings_policy.h"

using namespace hyphen::settings;

void setUp() {}
void tearDown() {}

static bool takes(const char *name, const std::string &value) {
  return refusal(name, value.c_str(), value.size()) == nullptr;
}

void test_what_a_site_needs_can_change() {
  TEST_ASSERT_TRUE(takes("wifi_ssid", "Casa do Povo 2"));
  TEST_ASSERT_TRUE(takes("wifi_pass", "quotes \" and ' are fine"));
  TEST_ASSERT_TRUE(takes("apn", "internet.example"));
  TEST_ASSERT_TRUE(takes("connection", "0"));
  TEST_ASSERT_TRUE(takes("connection", "3"));
  TEST_ASSERT_TRUE(takes("ap", "1"));
  TEST_ASSERT_TRUE(takes("cam_host", "192.168.4.216"));
  TEST_ASSERT_TRUE(takes("cam_port", "554"));
  TEST_ASSERT_TRUE(takes("wss_path", ""));
}

// Nobody could tell the board to come back, or the SIM card would be locked.
void test_who_the_board_is_never_changes() {
  for (const char *name : {"id", "ca", "cert", "key", "broker", "port", "topics", "sim_pin", "built", "trial",
                           "before", "started", "last", "", "WIFI_SSID", "something"}) {
    TEST_ASSERT_FALSE(takes(name, "12345678"));
  }
}

void test_values_that_can_not_work_are_refused() {
  TEST_ASSERT_FALSE(takes("wifi_ssid", ""));
  TEST_ASSERT_TRUE(takes("wifi_ssid", std::string(32, 'x')));
  TEST_ASSERT_FALSE(takes("wifi_ssid", std::string(33, 'x')));
  TEST_ASSERT_FALSE(takes("wifi_pass", "1234567"));
  TEST_ASSERT_TRUE(takes("wifi_pass", std::string(64, 'x')));
  TEST_ASSERT_FALSE(takes("wifi_pass", std::string(65, 'x')));
  TEST_ASSERT_FALSE(takes("wifi_ssid", std::string("a\0b", 3)));
  TEST_ASSERT_FALSE(takes("apn", ""));
  TEST_ASSERT_FALSE(takes("apn", "x\";+CFUN=0"));
  TEST_ASSERT_FALSE(takes("apn", "x\r\nAT+CFUN=0"));
  TEST_ASSERT_FALSE(takes("apn", std::string(100, 'x')));
  for (const char *value : {"4", "-1", "", "1 ", "01234567", "true", "null"}) {
    TEST_ASSERT_FALSE(takes("connection", value));
  }
  TEST_ASSERT_FALSE(takes("ap", "2"));
  TEST_ASSERT_FALSE(takes("cam_port", "65536"));
  TEST_ASSERT_FALSE(takes("wss_path", std::string(201, 'x')));
}

static void judged(Verdict verdict, const char *why, const Now &now) {
  const Judgement judgement = judge(now, 1800000);
  TEST_ASSERT_EQUAL_INT((int)verdict, (int)judgement.verdict);
  TEST_ASSERT_EQUAL_STRING(why, judgement.why);
}

// reachedServer, uptime, newWiFi, overWiFi, inNewWiFi, newModem
void test_without_the_server_it_waits_and_then_goes_back() {
  judged(Verdict::WAIT, "", {false, 0, true, false, false, false});
  judged(Verdict::WAIT, "", {false, 1799999, true, true, true, true});
  judged(Verdict::GO_BACK, "offline", {false, 1800000, true, false, false, false});
  judged(Verdict::GO_BACK, "offline", {false, 1800000, false, false, false, true});
}

void test_what_works_stays() {
  judged(Verdict::KEEP, "", {true, 60000, true, true, true, false});
  judged(Verdict::KEEP, "", {true, 60000, false, false, false, true});
  judged(Verdict::KEEP, "", {true, 60000, false, true, false, false});
  judged(Verdict::KEEP, "", {true, 1800001, true, true, true, false});  // late, but it works
}

void test_online_in_another_wifi_means_the_new_one_fails() {
  judged(Verdict::GO_BACK, "wifi", {true, 60000, true, true, false, false});
  judged(Verdict::GO_BACK, "wifi", {true, 60000, true, true, false, true});
}

void test_what_is_not_in_use_stays_and_says_so() {
  judged(Verdict::KEEP, "unused", {true, 60000, true, false, false, false});  // over the modem
  judged(Verdict::KEEP, "unused", {true, 60000, false, true, false, true});   // over WiFi
  judged(Verdict::KEEP, "unused", {true, 60000, true, true, true, true});     // the WiFi works, the APN is unknown
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_what_a_site_needs_can_change);
  RUN_TEST(test_who_the_board_is_never_changes);
  RUN_TEST(test_values_that_can_not_work_are_refused);
  RUN_TEST(test_without_the_server_it_waits_and_then_goes_back);
  RUN_TEST(test_what_works_stays);
  RUN_TEST(test_online_in_another_wifi_means_the_new_one_fails);
  RUN_TEST(test_what_is_not_in_use_stays_and_says_so);
  return UNITY_END();
}

// Native tests for src/resources/utils/packing.h.
#include <unity.h>

#include <string.h>

#include <initializer_list>
#include <string>

#include "resources/utils/packing.h"

using hyphen::packing::pack;

void setUp() {}
void tearDown() {}

static const char *kReading =
    "{\"device\":\"0a1b2c3d4e5f60718293a4b5\",\"target\":18,\"date\":\"2026-12-30T19:33:48+0800\","
    "\"__id\":\"p1_IySz711G2QRgQKiE\",\"payload\":{\"bat\":null,\"sol\":0,\"ws\":0.02,\"wd\":261.4,"
    "\"t\":24.1,\"a_p\":2.32,\"p\":99.49,\"h\":0.776,\"y\":68.6,\"wse\":-0.02}}";

void test_a_reading_says_the_same_and_is_smaller() {
  const std::vector<uint8_t> packed = pack(kReading);
  TEST_ASSERT_LESS_THAN(strlen(kReading) * 8 / 10, packed.size());
  JsonDocument doc;
  TEST_ASSERT_FALSE(deserializeMsgPack(doc, packed.data(), packed.size()));
  std::string back;
  serializeJson(doc, back);
  TEST_ASSERT_EQUAL_STRING(kReading, back.c_str());
}

// The numbers here have the same bytes in the test of the server, test/packed.test.mjs
// in the API: a change on one side has to show on the other.
void test_numbers_have_the_bytes_that_the_server_is_tested_with() {
  const std::vector<uint8_t> packed = pack("{\"h\":0.776,\"t\":8.68,\"b\":null,\"n\":-5}");
  const uint8_t expected[] = {0x84, 0xa1, 'h', 0xca, 0x3f, 0x46, 0xa7, 0xef, 0xa1, 't', 0xca, 0x41,
                              0x0a, 0xe1, 0x47, 0xa1, 'b', 0xc0, 0xa1, 'n', 0xfb};
  TEST_ASSERT_EQUAL_size_t(sizeof(expected), packed.size());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, packed.data(), sizeof(expected));
}

void test_only_objects_are_packed() {
  for (const char *other : {"", "73e32127dd07184e9d207604", "online", "[1,2]", "5", "{\"cut\":"}) {
    TEST_ASSERT_TRUE_MESSAGE(pack(other).empty(), other);
  }
  TEST_ASSERT_TRUE(pack(nullptr).empty());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_a_reading_says_the_same_and_is_smaller);
  RUN_TEST(test_numbers_have_the_bytes_that_the_server_is_tested_with);
  RUN_TEST(test_only_objects_are_packed);
  return UNITY_END();
}

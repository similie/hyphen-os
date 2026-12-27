// Native tests for src/resources/utils/offline_store.h: when the SD queue may be
// truncated, and which records can never be sent.
#include <unity.h>

#include "resources/utils/offline_store.h"

using namespace hyphen::store;

void setUp() {}
void tearDown() {}

void test_line_is_a_record() {
  TEST_ASSERT_TRUE(classifyRead(120, 0, 121, 5000) == ReadOutcome::RECORD);
}

void test_blank_line_is_consumed_not_treated_as_the_end() {
  TEST_ASSERT_TRUE(classifyRead(0, 400, 401, 5000) == ReadOutcome::RECORD);
}

void test_end_of_file_allows_truncation() {
  TEST_ASSERT_TRUE(classifyRead(0, 5000, 5000, 5000) == ReadOutcome::DRAINED);
}

void test_failed_read_keeps_the_queue() {
  // Card hiccup mid-file, and card gone so that the size is unknown.
  TEST_ASSERT_TRUE(classifyRead(0, 400, 400, 5000) == ReadOutcome::READ_ERROR);
  TEST_ASSERT_TRUE(classifyRead(0, 400, 400, 0) == ReadOutcome::READ_ERROR);
}

void test_swapped_card_is_not_erased() {
  TEST_ASSERT_TRUE(classifyRead(0, 9000, 9000, 5000) == ReadOutcome::WRONG_FILE);
}

void test_failed_read_at_the_start_is_not_the_end() {
  TEST_ASSERT_TRUE(classifyRead(0, 0, 0, 5000) == ReadOutcome::READ_ERROR);
}

void test_separator() {
  TEST_ASSERT_EQUAL_INT(13, separatorIndex("Hy/Post/Black|{\"a\":1}"));
  TEST_ASSERT_EQUAL_INT(-1, separatorIndex(""));
  TEST_ASSERT_EQUAL_INT(-1, separatorIndex("\r"));
  TEST_ASSERT_EQUAL_INT(-1, separatorIndex("|{}"));
  TEST_ASSERT_EQUAL_INT(-1, separatorIndex("Hy/Post/Black|"));
  TEST_ASSERT_EQUAL_INT(-1, separatorIndex(nullptr));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_line_is_a_record);
  RUN_TEST(test_blank_line_is_consumed_not_treated_as_the_end);
  RUN_TEST(test_end_of_file_allows_truncation);
  RUN_TEST(test_failed_read_keeps_the_queue);
  RUN_TEST(test_swapped_card_is_not_erased);
  RUN_TEST(test_failed_read_at_the_start_is_not_the_end);
  RUN_TEST(test_separator);
  return UNITY_END();
}

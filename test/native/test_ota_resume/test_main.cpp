// A download that broke off: reading what the server answers, and deciding how to go on.
#include <string>
#include <unity.h>

#include "resources/utils/ota_policy.h"

using namespace hyphen::ota;

// Returns what is left for the content.
static std::string feed(AnswerHead &head, const std::string &text) {
  size_t i = 0;
  while (i < text.size() && head.reading()) {
    head.take(text[i++]);
  }
  return text.substr(i);
}

static AnswerHead headOf(const std::string &text) {
  AnswerHead head;
  feed(head, text);
  return head;
}

static AnswerHead rest(const std::string &range, const std::string &length, const std::string &status = "206 Partial Content") {
  return headOf("HTTP/1.1 " + status + "\r\nContent-Length: " + length + "\r\nContent-Range: " + range + "\r\n\r\n");
}

static void is(Answer expected, const AnswerHead &head, uint32_t received, uint32_t size) {
  TEST_ASSERT_EQUAL_INT((int)expected, (int)judgeAnswer(head, received, size));
}

void setUp() {}
void tearDown() {}

void test_reads_the_whole_head_and_nothing_behind_it() {
  AnswerHead head;
  const std::string content = feed(head,
                                   "HTTP/1.1 206 Partial Content\r\nServer: nginx\r\nDate: Sat, 02 Jan 2027 08:13:39 GMT\r\n"
                                   "Content-Type: application/octet-stream\r\ncontent-LENGTH: 1278112\r\n"
                                   "Content-Range: bytes 1000000-2278111/2278112\r\n\r\n\xE9\r\n\r\nabc");
  TEST_ASSERT_TRUE(head.complete());
  TEST_ASSERT_EQUAL_INT(206, head.status());
  TEST_ASSERT_EQUAL_UINT32(1278112, head.length());
  TEST_ASSERT_TRUE(head.hasRange());
  TEST_ASSERT_EQUAL_UINT32(1000000, head.from());
  TEST_ASSERT_EQUAL_UINT32(2278112, head.total());
  TEST_ASSERT_EQUAL_STRING("\xE9\r\n\r\nabc", content.c_str());
  TEST_ASSERT_FALSE(head.take('x'));
  TEST_ASSERT_TRUE(head.complete());
}

void test_reads_simple_and_unusual_ones() {
  AnswerHead head = headOf("HTTP/1.0 200 OK\nContent-Length:5\n\n");
  TEST_ASSERT_TRUE(head.complete());
  TEST_ASSERT_EQUAL_UINT32(5, head.length());
  TEST_ASSERT_FALSE(head.hasRange());
  head = headOf("HTTP/1.1 404\r\n\r\n");
  TEST_ASSERT_TRUE(head.complete());
  TEST_ASSERT_EQUAL_INT(404, head.status());
  // an answer in between comes first
  head = headOf("HTTP/1.1 100 Continue\r\nContent-Length: 7\r\n\r\nHTTP/1.1 200 OK\r\n\r\n");
  TEST_ASSERT_TRUE(head.complete());
  TEST_ASSERT_EQUAL_INT(200, head.status());
  TEST_ASSERT_EQUAL_UINT32(0, head.length());
  // a header that is far longer than we care for
  head = headOf("HTTP/1.1 200 OK\r\nX-Long: " + std::string(3000, 'x') + "\r\nContent-Length: 9\r\n\r\n");
  TEST_ASSERT_TRUE(head.complete());
  TEST_ASSERT_EQUAL_UINT32(9, head.length());
}

void test_what_makes_no_sense_is_not_believed() {
  for (const char *text : {"hello\r\n", "\r\n", "HTTP/1.1\r\n", "HTTP/1.1 OK 200\r\n", "HTTP/1.1 20x OK\r\n", "HTTP/1.1 999 OK\r\n"}) {
    const AnswerHead head = headOf(text);
    TEST_ASSERT_FALSE_MESSAGE(head.reading(), text);
    TEST_ASSERT_FALSE_MESSAGE(head.complete(), text);
  }
  for (const char *length : {"", "-5", "5 bytes", "99999999999", "0x10"}) {
    const AnswerHead head = headOf("HTTP/1.1 200 OK\r\nContent-Length: " + std::string(length) + "\r\n\r\n");
    TEST_ASSERT_TRUE_MESSAGE(head.complete(), length);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, head.length(), length);
  }
  for (const char *range : {"bytes */100", "bytes 10-99", "bytes 10-100/100", "bytes 20-10/100", "lines 10-99/100", "bytes -99/100", "bytes 10-99/100x", "bytes 10-99/*"}) {
    TEST_ASSERT_FALSE_MESSAGE(rest(range, "90").hasRange(), range);
  }
  AnswerHead endless;
  feed(endless, "HTTP/1.1 200 OK\r\nX: " + std::string(20000, 'x'));
  TEST_ASSERT_FALSE(endless.reading());
  TEST_ASSERT_FALSE(endless.complete());
}

void test_goes_on_only_with_exactly_the_rest() {
  is(Answer::REST, rest("bytes 40-99/100", "60"), 40, 100);
  is(Answer::REST, rest("bytes 99-99/100", "1"), 99, 100);
  is(Answer::START_OVER, rest("bytes 39-99/100", "61"), 40, 100);
  is(Answer::START_OVER, rest("bytes 41-99/100", "59"), 40, 100);
  is(Answer::START_OVER, rest("bytes 40-100/101", "61"), 40, 100);  // another file
  is(Answer::START_OVER, rest("bytes 40-79/100", "40"), 40, 100);   // only a part of it
  is(Answer::START_OVER, rest("nonsense", "60"), 40, 100);
  is(Answer::START_OVER, rest("bytes */100", "20", "416 Range Not Satisfiable"), 40, 100);
  // nobody asked for a rest
  is(Answer::NEVER, rest("bytes 0-99/100", "100"), 0, 0);
}

void test_a_server_that_only_knows_the_whole_file() {
  const AnswerHead whole = headOf("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n");
  is(Answer::WHOLE, whole, 0, 0);
  is(Answer::WHOLE, whole, 40, 100);
}

void test_asks_again_only_when_that_can_help() {
  is(Answer::LATER, AnswerHead(), 0, 0);
  is(Answer::LATER, headOf("HTTP/1.1 206 Partial Content\r\nContent-Le"), 40, 100);
  is(Answer::LATER, headOf("<html>"), 40, 100);
  for (const char *status : {"408", "429", "500", "502 Bad Gateway", "503", "504"}) {
    is(Answer::LATER, headOf("HTTP/1.1 " + std::string(status) + "\r\n\r\n"), 40, 100);
  }
  for (const char *status : {"400", "401", "403 Forbidden", "404", "406", "302 Found"}) {
    is(Answer::NEVER, headOf("HTTP/1.1 " + std::string(status) + "\r\n\r\n"), 40, 100);
  }
}

void test_waits_longer_each_time_up_to_a_minute() {
  const uint32_t expected[] = {5000, 15000, 30000, 60000, 60000, 60000};
  for (uint32_t i = 0; i < 6; i++) {
    TEST_ASSERT_EQUAL_UINT32(expected[i], waitBeforeTry(i + 1));
  }
  TEST_ASSERT_EQUAL_UINT32(60000, waitBeforeTry(4000000000U));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_reads_the_whole_head_and_nothing_behind_it);
  RUN_TEST(test_reads_simple_and_unusual_ones);
  RUN_TEST(test_what_makes_no_sense_is_not_believed);
  RUN_TEST(test_goes_on_only_with_exactly_the_rest);
  RUN_TEST(test_a_server_that_only_knows_the_whole_file);
  RUN_TEST(test_asks_again_only_when_that_can_help);
  RUN_TEST(test_waits_longer_each_time_up_to_a_minute);
  return UNITY_END();
}

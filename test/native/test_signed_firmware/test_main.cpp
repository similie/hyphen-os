// A signed firmware file: reading what was signed, deciding whether to take it, and knowing
// when its download is over.
#include <string>
#include <unity.h>

#include "resources/utils/signed_firmware.h"

using namespace hyphen::ota;

static const std::string A64(64, 'a');
static const std::string B64(64, '0');

static std::string line(const std::string &kind = "hyphen-firmware-1", const std::string &software = "hyphen-os",
                        const std::string &version = "0.2.0", const std::string &board = "t-pcie-sim7600",
                        const std::string &size = "2278112", const std::string &hash = A64,
                        const std::string &parts = B64) {
  return kind + " " + software + " " + version + " " + board + " " + size + " " + hash + " " + parts;
}

static bool reads(const std::string &text) {
  SignedFile file = {};
  return readSignedFile(text.c_str(), file);
}

void setUp() {}
void tearDown() {}

void test_reads_every_part() {
  SignedFile file = {};
  const std::string hash = "00ff10a5" + std::string(56, '7');
  TEST_ASSERT_TRUE(readSignedFile(line("hyphen-firmware-1", "hyphen-os", "0.2.0", "t-pcie-sim7600", "2278112", hash).c_str(), file));
  TEST_ASSERT_EQUAL_STRING("hyphen-os", file.software);
  TEST_ASSERT_EQUAL_STRING("0.2.0", file.version);
  TEST_ASSERT_EQUAL_STRING("t-pcie-sim7600", file.board);
  TEST_ASSERT_EQUAL_UINT32(2278112, file.size);
  const uint8_t start[] = {0x00, 0xff, 0x10, 0xa5, 0x77};
  TEST_ASSERT_EQUAL_MEMORY(start, file.sha256, sizeof(start));
  TEST_ASSERT_EQUAL_HEX8(0x77, file.sha256[31]);
}

void test_takes_nothing_that_is_not_exactly_like_that() {
  TEST_ASSERT_TRUE(reads(line()));
  SignedFile file = {};
  TEST_ASSERT_FALSE(readSignedFile(nullptr, file));
  TEST_ASSERT_FALSE(reads(""));
  TEST_ASSERT_FALSE(reads(line("hyphen-firmware-2")));
  TEST_ASSERT_FALSE(reads(line() + " more"));
  TEST_ASSERT_FALSE(reads(line() + " "));
  TEST_ASSERT_FALSE(reads(line() + "\n"));
  TEST_ASSERT_FALSE(reads(" " + line()));
  TEST_ASSERT_FALSE(reads(line().substr(0, line().size() - 65)));  // one part too few
  TEST_ASSERT_FALSE(reads(line("hyphen-firmware-1", "")));         // two spaces in a row
  TEST_ASSERT_FALSE(reads(line("hyphen-firmware-1", std::string(24, 'x'))));
  TEST_ASSERT_TRUE(reads(line("hyphen-firmware-1", std::string(23, 'x'))));
  TEST_ASSERT_FALSE(reads(line("hyphen-firmware-1", "hyphen-os", "0.2.0", std::string(32, 'x'))));
}

void test_size_and_checksums() {
  const auto size = [](const char *bytes) { return reads(line("hyphen-firmware-1", "hyphen-os", "0.2.0", "b", bytes)); };
  TEST_ASSERT_TRUE(size("1"));
  TEST_ASSERT_TRUE(size("4294967295"));
  TEST_ASSERT_FALSE(size("4294967296"));
  TEST_ASSERT_FALSE(size("0"));
  TEST_ASSERT_FALSE(size("-1"));
  TEST_ASSERT_FALSE(size("12k"));
  const auto hash = [](const std::string &text) { return reads(line("hyphen-firmware-1", "hyphen-os", "0.2.0", "b", "1", text)); };
  TEST_ASSERT_FALSE(hash(std::string(63, 'a')));
  TEST_ASSERT_FALSE(hash(std::string(65, 'a')));
  TEST_ASSERT_FALSE(hash(std::string(63, 'a') + "g"));
  TEST_ASSERT_FALSE(hash("g" + std::string(63, 'a')));
  TEST_ASSERT_FALSE(hash(std::string(64, 'A')));  // small letters only, so there is one way to write it
  TEST_ASSERT_FALSE(reads(line("hyphen-firmware-1", "hyphen-os", "0.2.0", "b", "1", A64, "x" + std::string(63, 'a'))));
}

void test_which_files_a_board_takes() {
  SignedFile file = {};
  TEST_ASSERT_TRUE(readSignedFile(line().c_str(), file));
  TEST_ASSERT_NULL(refuseSigned(file, "hyphen-os", "t-pcie-sim7600", true));
  TEST_ASSERT_NOT_NULL(refuseSigned(file, "other-os", "t-pcie-sim7600", true));
  TEST_ASSERT_NOT_NULL(refuseSigned(file, "hyphen-os", "t-pcie-sim7600-v2", true));
  TEST_ASSERT_NOT_NULL(refuseSigned(file, "hyphen-os", "t-pcie", true));
  // it would start without an id, a broker and a WiFi
  TEST_ASSERT_NOT_NULL(refuseSigned(file, "hyphen-os", "t-pcie-sim7600", false));
  TEST_ASSERT_NULL(refuseUnsigned(false));
  TEST_ASSERT_NOT_NULL(refuseUnsigned(true));
}

static void is(Download wanted, Download found) { TEST_ASSERT_EQUAL_INT((int)wanted, (int)found); }

void test_the_last_bytes_count_after_the_server_hung_up() {
  is(Download::READ, nextStep(2277376, 2278112, false, 736, 0, 30000));
  is(Download::COMPLETE, nextStep(2278112, 2278112, false, 0, 0, 30000));
  is(Download::COMPLETE, nextStep(2278112, 2278112, true, 5, 0, 30000));
  is(Download::LOST, nextStep(2277376, 2278112, false, 0, 0, 30000));
}

void test_waits_but_not_forever() {
  is(Download::WAIT, nextStep(0, 100, true, 0, 30000, 30000));
  is(Download::SILENT, nextStep(0, 100, true, 0, 30001, 30000));
  is(Download::READ, nextStep(0, 100, true, 1, 99999, 30000));
  is(Download::WAIT, nextStep(0, 100, true, -1, 5, 30000));  // some clients say -1 for nothing
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_reads_every_part);
  RUN_TEST(test_takes_nothing_that_is_not_exactly_like_that);
  RUN_TEST(test_size_and_checksums);
  RUN_TEST(test_which_files_a_board_takes);
  RUN_TEST(test_the_last_bytes_count_after_the_server_hung_up);
  RUN_TEST(test_waits_but_not_forever);
  return UNITY_END();
}

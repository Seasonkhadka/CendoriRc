#include <unity.h>

#include "aim/ModbusRtu.h"

using namespace modbus;

void setUp() {}
void tearDown() {}

static void expectFrame(const uint8_t *want, const uint8_t *got, size_t n) {
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, n);
}

// Example frames from the bench / guidebook.
void test_read_status_frame() {
  uint8_t f[8];
  TEST_ASSERT_EQUAL(8, buildRead(1, FC_READ_INPUT, 0, 1, f));
  const uint8_t want[] = {0x01, 0x04, 0x00, 0x00, 0x00, 0x01, 0x31, 0xCA};
  expectFrame(want, f, 8);
}

void test_read_regs_2_6_frame() {
  uint8_t f[8];
  TEST_ASSERT_EQUAL(8, buildRead(1, FC_READ_HOLDING, 2, 5, f));
  const uint8_t want[] = {0x01, 0x03, 0x00, 0x02, 0x00, 0x05, 0x24, 0x09};
  expectFrame(want, f, 8);
}

void test_ac_on_frame() {
  uint8_t f[8];
  TEST_ASSERT_EQUAL(8, buildWriteSingle(1, 2, 1, f));
  const uint8_t want[] = {0x01, 0x06, 0x00, 0x02, 0x00, 0x01, 0xE9, 0xCA};
  expectFrame(want, f, 8);
}

void test_write_multiple_frame() {
  uint8_t f[kMaxFrame];
  const uint16_t v[] = {1, 1};
  const size_t n = buildWriteMultiple(1, 2, v, 2, f);
  TEST_ASSERT_EQUAL(13, n);
  TEST_ASSERT_EQUAL_HEX8(0x10, f[1]);
  TEST_ASSERT_EQUAL_HEX8(4, f[6]);
  const uint16_t c = crc16(f, 11);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)c, f[11]);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)(c >> 8), f[12]);
}

void test_bad_args() {
  uint8_t f[kMaxFrame];
  TEST_ASSERT_EQUAL(0, buildRead(1, 0x06, 0, 1, f));
  TEST_ASSERT_EQUAL(0, buildRead(1, FC_READ_HOLDING, 0, 0, f));
  TEST_ASSERT_EQUAL(0, buildRead(1, FC_READ_HOLDING, 0, kMaxRegs + 1, f));
}

static size_t withCrc(uint8_t *f, size_t n) {
  const uint16_t c = crc16(f, n);
  f[n] = (uint8_t)c;
  f[n + 1] = (uint8_t)(c >> 8);
  return n + 2;
}

void test_parse_read_reply() {
  uint8_t req[8];
  buildRead(1, FC_READ_HOLDING, 2, 2, req);
  TEST_ASSERT_EQUAL(9, expectedReplyLen(req, 8));
  uint8_t rx[16] = {0x01, 0x03, 0x04, 0x00, 0x01, 0x00, 0xF0};
  const size_t n = withCrc(rx, 7);
  uint16_t v[2];
  TEST_ASSERT_EQUAL((int)Status::Ok, (int)parseReply(req, 8, rx, n, v, nullptr));
  TEST_ASSERT_EQUAL_HEX16(1, v[0]);
  TEST_ASSERT_EQUAL_HEX16(240, v[1]);

  rx[4] ^= 1;  // payload changed, CRC not
  TEST_ASSERT_EQUAL((int)Status::BadCrc, (int)parseReply(req, 8, rx, n, v, nullptr));
  TEST_ASSERT_EQUAL((int)Status::NoReply, (int)parseReply(req, 8, rx, 0, v, nullptr));
  TEST_ASSERT_EQUAL((int)Status::Short, (int)parseReply(req, 8, rx, 3, v, nullptr));
}

void test_parse_wrong_addr_and_func() {
  uint8_t req[8];
  buildRead(1, FC_READ_INPUT, 0, 1, req);
  uint8_t rx[16] = {0x02, 0x04, 0x02, 0x00, 0x00};
  size_t n = withCrc(rx, 5);
  TEST_ASSERT_EQUAL((int)Status::WrongAddr, (int)parseReply(req, 8, rx, n, nullptr, nullptr));
  uint8_t rx2[16] = {0x01, 0x03, 0x02, 0x00, 0x00};
  n = withCrc(rx2, 5);
  TEST_ASSERT_EQUAL((int)Status::WrongFunc, (int)parseReply(req, 8, rx2, n, nullptr, nullptr));
}

void test_parse_exception() {
  uint8_t req[8];
  buildRead(1, FC_READ_HOLDING, 16, 1, req);
  uint8_t rx[8] = {0x01, 0x83, 0x02};
  const size_t n = withCrc(rx, 3);
  uint8_t exc = 0;
  TEST_ASSERT_EQUAL((int)Status::Exception, (int)parseReply(req, 8, rx, n, nullptr, &exc));
  TEST_ASSERT_EQUAL(2, exc);
}

void test_parse_write_echo() {
  uint8_t req[8];
  buildWriteSingle(1, 2, 1, req);
  uint8_t rx[8];
  for (int i = 0; i < 8; i++) rx[i] = req[i];
  TEST_ASSERT_EQUAL((int)Status::Ok, (int)parseReply(req, 8, rx, 8, nullptr, nullptr));
  rx[5] = 0;  // echo of another value
  withCrc(rx, 6);
  TEST_ASSERT_EQUAL((int)Status::EchoMismatch, (int)parseReply(req, 8, rx, 8, nullptr, nullptr));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_read_status_frame);
  RUN_TEST(test_read_regs_2_6_frame);
  RUN_TEST(test_ac_on_frame);
  RUN_TEST(test_write_multiple_frame);
  RUN_TEST(test_bad_args);
  RUN_TEST(test_parse_read_reply);
  RUN_TEST(test_parse_wrong_addr_and_func);
  RUN_TEST(test_parse_exception);
  RUN_TEST(test_parse_write_echo);
  return UNITY_END();
}

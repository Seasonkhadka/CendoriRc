// 주간 예약 logic: weekday(), due(), day presets.
#include <unity.h>

#include "sched/WeeklySchedule.h"

using namespace sched;

void setUp() {}
void tearDown() {}

void test_weekday() {
  TEST_ASSERT_EQUAL(2, weekday(2026, 11, 11));  // Wednesday
  TEST_ASSERT_EQUAL(0, weekday(2026, 11, 9));   // Monday
  TEST_ASSERT_EQUAL(6, weekday(2026, 11, 15));  // Sunday
  TEST_ASSERT_EQUAL(3, weekday(2024, 2, 29));   // Thursday, leap day
  TEST_ASSERT_EQUAL(5, weekday(2000, 1, 1));    // Saturday
  TEST_ASSERT_EQUAL(3, weekday(2026, 1, 1));    // Thursday
}

void test_due() {
  Entry e;
  e.enabled = 1;
  e.days = DAYS_WEEKDAYS;
  e.hour = 8;
  e.minute = 30;
  TEST_ASSERT_TRUE(due(e, 0, 8, 30));
  TEST_ASSERT_TRUE(due(e, 4, 8, 30));
  TEST_ASSERT_FALSE(due(e, 5, 8, 30));  // Saturday
  TEST_ASSERT_FALSE(due(e, 0, 8, 31));
  TEST_ASSERT_FALSE(due(e, 0, 9, 30));
  e.enabled = 0;
  TEST_ASSERT_FALSE(due(e, 0, 8, 30));
  e.enabled = 1;
  e.days = DAYS_WEEKEND;
  TEST_ASSERT_TRUE(due(e, 6, 8, 30));
  TEST_ASSERT_FALSE(due(e, 7, 8, 30));
}

void test_presets() {
  TEST_ASSERT_EQUAL_HEX8(DAYS_ALL, presetDays(0));
  TEST_ASSERT_EQUAL_HEX8(0x01, presetDays(3));  // 월
  TEST_ASSERT_EQUAL_HEX8(0x40, presetDays(9));  // 일
  for (int i = 0; i < kDayPresets; i++) TEST_ASSERT_EQUAL(i, presetIndex(presetDays(i)));
  TEST_ASSERT_EQUAL(-1, presetIndex(0x05));  // 월+수: custom
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_weekday);
  RUN_TEST(test_due);
  RUN_TEST(test_presets);
  return UNITY_END();
}

#include <unity.h>

#include "rc/AqiTrend.h"

using namespace aqi_trend;

void setUp() {}
void tearDown() {}

static void test_empty() {
  Trend t;
  int v[kPoints];
  t.values(v);
  for (int i = 0; i < kPoints; i++) TEST_ASSERT_EQUAL(-1, v[i]);
}

static void test_current_half_hour_is_average() {
  Trend t;
  TEST_ASSERT_FALSE(t.add(600, 40));
  TEST_ASSERT_FALSE(t.add(610, 60));
  TEST_ASSERT_FALSE(t.add(620, -1));  // no reading: ignored
  int v[kPoints];
  t.values(v);
  TEST_ASSERT_EQUAL(50, v[kSlots]);
  TEST_ASSERT_EQUAL(-1, v[kSlots - 1]);
}

static void test_half_hour_completes() {
  Trend t;
  t.add(600, 40);
  t.add(620, 60);
  TEST_ASSERT_TRUE(t.add(630, 80));  // next half hour
  int v[kPoints];
  t.values(v);
  TEST_ASSERT_EQUAL(50, v[kSlots - 1]);
  TEST_ASSERT_EQUAL(80, v[kSlots]);
}

static void test_gap_leaves_empty_slots() {
  Trend t;
  t.add(600, 40);
  t.add(600 + 3 * 30, 90);  // two half hours with no readings
  int v[kPoints];
  t.values(v);
  TEST_ASSERT_EQUAL(40, v[kSlots - 3]);
  TEST_ASSERT_EQUAL(-1, v[kSlots - 2]);
  TEST_ASSERT_EQUAL(-1, v[kSlots - 1]);
  TEST_ASSERT_EQUAL(90, v[kSlots]);
}

static void test_older_than_24h_drops_off() {
  Trend t;
  t.add(0, 10);
  for (uint32_t m = 30; m <= 30u * (kSlots + 1); m += 30) t.add(m, 20);
  int v[kPoints];
  t.values(v);
  TEST_ASSERT_EQUAL(20, v[0]);  // the first half hour (10) is now 24.5 h old
}

static void test_clock_back_resets() {
  Trend t;
  t.add(600, 40);
  t.add(660, 50);
  t.add(300, 70);
  int v[kPoints];
  t.values(v);
  for (int i = 0; i < kSlots; i++) TEST_ASSERT_EQUAL(-1, v[i]);
  TEST_ASSERT_EQUAL(70, v[kSlots]);
}

static void test_load_after_power_off() {
  Trend a;
  a.add(600, 40);
  a.add(630, 60);  // 40 completed
  const Store saved = a.store();
  Trend b;
  TEST_ASSERT_TRUE(b.load(saved, 630 + 2 * 30 + 5));  // off for an hour
  int v[kPoints];
  b.values(v);
  TEST_ASSERT_EQUAL(40, v[kSlots - 3]);
  TEST_ASSERT_EQUAL(-1, v[kSlots - 2]);  // the half hour cut by the power-off
  TEST_ASSERT_EQUAL(-1, v[kSlots - 1]);
  TEST_ASSERT_EQUAL(-1, v[kSlots]);
}

static void test_load_rejects_future_store() {
  Trend a;
  a.add(6000, 40);
  Trend b;
  TEST_ASSERT_FALSE(b.load(a.store(), 600));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_empty);
  RUN_TEST(test_current_half_hour_is_average);
  RUN_TEST(test_half_hour_completes);
  RUN_TEST(test_gap_leaves_empty_slots);
  RUN_TEST(test_older_than_24h_drops_off);
  RUN_TEST(test_clock_back_resets);
  RUN_TEST(test_load_after_power_off);
  RUN_TEST(test_load_rejects_future_store);
  return UNITY_END();
}

#include <unity.h>

#include "../sim/AimSimulator.h"
#include "aim/AimClient.h"

using namespace aim;

static uint32_t g_clock;
static AimSimulator *g_sim;
static AimClient *g_cli;
static uint32_t g_events;

static void runFor(uint32_t ms) {
  const uint32_t end = g_clock + ms;
  while ((int32_t)(g_clock - end) < 0) {
    Request req;
    if (g_cli->next(req, g_clock)) {
      uint8_t rx[modbus::kMaxFrame];
      const size_t n = g_sim->transact(req.tx, req.txLen, rx, req.rxWant, AIM_REPLY_TIMEOUT_MS);
      g_cli->complete(req, rx, n, g_clock);
    } else {
      g_clock += 10;
    }
    g_events |= g_cli->takeEvents();
  }
}

static const AcState &st() { return g_cli->state(); }

void setUp() {
  g_clock = 1000;
  g_events = 0;
  g_sim = new AimSimulator(&g_clock);
  g_cli = new AimClient();
  g_sim->open();
}

void tearDown() {
  delete g_cli;
  delete g_sim;
}

static void startAndSettle() {
  g_cli->start(g_clock);
  runFor(3000);
  TEST_ASSERT_TRUE(st().controllable());
  g_events = 0;
  g_sim->frames.clear();
}

// ---- Startup ----

void test_startup_reads_first_never_writes() {
  g_cli->start(g_clock);
  runFor(3000);
  TEST_ASSERT_EQUAL((int)Link::Ok, (int)st().link);
  TEST_ASSERT_TRUE(st().everValid);
  TEST_ASSERT_EQUAL(0, g_sim->countFc(modbus::FC_WRITE_SINGLE));
  TEST_ASSERT_EQUAL(0, g_sim->countFc(modbus::FC_WRITE_MULTIPLE));
  TEST_ASSERT_TRUE(st().power());
  TEST_ASSERT_EQUAL((int)Mode::Cool, (int)st().mode());
  TEST_ASSERT_EQUAL(240, st().setX10());
  TEST_ASSERT_EQUAL(265, st().roomX10());
  TEST_ASSERT_EQUAL(2, st().fan());
}

void test_poll_cycle_order() {
  g_cli->start(g_clock);
  runFor(2900);  // warm-up + one cycle, no second cycle yet
  // warm-up, then 04 0-1 | 03 2-6 | 04 7 | 03 8 | 04 9 | 04 11 (purify off)
  const uint8_t fc[] = {4, 4, 3, 4, 3, 4, 4};
  const uint8_t reg[] = {0, 0, 2, 7, 8, 9, 11};
  const uint8_t cnt[] = {1, 2, 5, 1, 1, 1, 1};
  TEST_ASSERT_EQUAL(7, (int)g_sim->frames.size());
  for (int i = 0; i < 7; i++) {
    TEST_ASSERT_EQUAL(fc[i], g_sim->frames[i].tx[1]);
    TEST_ASSERT_EQUAL(reg[i], g_sim->frames[i].tx[3]);
    TEST_ASSERT_EQUAL(cnt[i], g_sim->frames[i].tx[5]);
  }
}

void test_gap_between_requests() {
  g_cli->start(g_clock);
  runFor(10000);
  g_cli->setTempX10(250, Source::User, g_clock);
  runFor(10000);
  TEST_ASSERT_TRUE(g_sim->frames.size() > 10);
  for (size_t i = 1; i < g_sim->frames.size(); i++)
    TEST_ASSERT_TRUE(g_sim->frames[i].startMs - g_sim->frames[i - 1].endMs >= AIM_GAP_MS);
}

void test_first_frame_lost_is_absorbed() {
  g_sim->dropFirstAfterOpen = true;
  g_cli->start(g_clock);
  runFor(4000);
  TEST_ASSERT_EQUAL((int)Link::Ok, (int)st().link);
  TEST_ASSERT_TRUE(st().everValid);
  TEST_ASSERT_FALSE(g_sim->frames[0].replied);
}

void test_searching_blocks_control() {
  g_sim->searching = true;
  g_cli->start(g_clock);
  runFor(5000);
  TEST_ASSERT_EQUAL((int)Link::Searching, (int)st().link);
  TEST_ASSERT_FALSE(st().everValid);
  TEST_ASSERT_FALSE(st().power());  // values never taken while reg 0 != 0
  TEST_ASSERT_EQUAL((int)Result::NotReady, (int)g_cli->setPower(true, Source::User, g_clock));
  // only reg 0-1 is read while searching
  for (auto &f : g_sim->frames) TEST_ASSERT_EQUAL(0, f.tx[3]);
  g_sim->searching = false;
  runFor(4000);
  TEST_ASSERT_TRUE(st().controllable());
  TEST_ASSERT_TRUE(st().power());
}

// ---- Writes ----

void test_unchanged_value_not_sent() {
  startAndSettle();
  TEST_ASSERT_EQUAL((int)Result::Unchanged, (int)g_cli->setPower(true, Source::User, g_clock));
  TEST_ASSERT_EQUAL((int)Result::Unchanged, (int)g_cli->setTempX10(240, Source::User, g_clock));
  runFor(5000);
  TEST_ASSERT_EQUAL(0, g_sim->countFc(modbus::FC_WRITE_SINGLE));
}

void test_debounce_sends_latest_only() {
  startAndSettle();
  g_cli->setTempX10(250, Source::User, g_clock);
  runFor(100);
  g_cli->setTempX10(260, Source::User, g_clock);
  runFor(100);
  g_cli->setTempX10(270, Source::User, g_clock);
  TEST_ASSERT_TRUE(st().applying(R_SET));
  TEST_ASSERT_EQUAL(270, st().setX10());
  runFor(6000);
  TEST_ASSERT_EQUAL(1, g_sim->countFc(modbus::FC_WRITE_SINGLE));
  TEST_ASSERT_EQUAL(270, g_sim->reg[R_SET]);
  TEST_ASSERT_FALSE(st().applying(R_SET));
  TEST_ASSERT_TRUE(g_events & EV_APPLIED);
}

void test_back_to_original_before_send_cancels() {
  startAndSettle();
  g_cli->setTempX10(250, Source::User, g_clock);
  TEST_ASSERT_EQUAL((int)Result::Ok, (int)g_cli->setTempX10(240, Source::User, g_clock));
  TEST_ASSERT_FALSE(st().applying(R_SET));
  runFor(5000);
  TEST_ASSERT_EQUAL(0, g_sim->countFc(modbus::FC_WRITE_SINGLE));
}

void test_write_has_priority_over_poll() {
  startAndSettle();
  while (g_sim->frames.empty()) runFor(10);  // a poll cycle has just started
  g_cli->setPower(false, Source::User, g_clock);
  runFor(3000);
  int first06 = -1;
  for (size_t i = 0; i < g_sim->frames.size(); i++)
    if (g_sim->frames[i].tx[1] == 6) {
      first06 = (int)i;
      break;
    }
  // sent in the middle of the 6-job cycle, not after it
  TEST_ASSERT_TRUE(first06 >= 1 && first06 < 6);
}

void test_apply_fails_after_three_readbacks() {
  startAndSettle();
  g_sim->ignoreWrite[R_SET] = true;
  g_cli->setTempX10(260, Source::User, g_clock);
  runFor(15000);
  TEST_ASSERT_FALSE(st().applying(R_SET));
  TEST_ASSERT_TRUE(st().failedMask & bit(R_SET));
  TEST_ASSERT_TRUE(g_events & EV_APPLY_FAILED);
  TEST_ASSERT_EQUAL(240, st().setX10());  // shows what the AC really has
  // read-backs: one per try, no extra writes
  TEST_ASSERT_EQUAL(1, g_sim->countFc(modbus::FC_WRITE_SINGLE));
}

void test_late_apply_clears_failed() {
  startAndSettle();
  g_sim->ignoreWrite[R_SET] = true;
  g_cli->setTempX10(260, Source::User, g_clock);
  runFor(15000);
  TEST_ASSERT_TRUE(st().failedMask & bit(R_SET));
  g_events = 0;
  g_sim->reg[R_SET] = 260;  // the AC applies it after the read-backs gave up
  runFor(4000);
  TEST_ASSERT_FALSE(st().failedMask & bit(R_SET));
  TEST_ASSERT_TRUE(g_events & EV_APPLIED);
  TEST_ASSERT_EQUAL(260, st().setX10());
}

void test_remote_change_is_displayed() {
  startAndSettle();
  g_sim->reg[R_POWER] = 0;  // someone used the handheld remote
  g_sim->reg[R_MODE] = (uint16_t)Mode::Heat;
  runFor(4000);
  TEST_ASSERT_FALSE(st().power());
  TEST_ASSERT_EQUAL((int)Mode::Heat, (int)st().mode());
  TEST_ASSERT_EQUAL(0, g_sim->countFc(modbus::FC_WRITE_SINGLE));
}

// ---- Value rules ----

void test_temp_limits_by_mode() {
  startAndSettle();  // cool
  TEST_ASSERT_EQUAL((int)Result::OutOfRange, (int)g_cli->setTempX10(170, Source::User, g_clock));
  TEST_ASSERT_EQUAL((int)Result::OutOfRange, (int)g_cli->setTempX10(310, Source::User, g_clock));
  TEST_ASSERT_EQUAL((int)Result::Ok, (int)g_cli->setTempX10(180, Source::User, g_clock));
  g_cli->setMode(Mode::Heat, Source::User, g_clock);  // queued mode counts
  TEST_ASSERT_EQUAL((int)Result::Ok, (int)g_cli->setTempX10(160, Source::User, g_clock));
  g_cli->setMode(Mode::Fan, Source::User, g_clock);
  TEST_ASSERT_EQUAL((int)Result::NotInMode, (int)g_cli->setTempX10(220, Source::User, g_clock));
  TEST_ASSERT_EQUAL((int)Result::OutOfRange, (int)g_cli->setFan(AIM_FAN_STEPS, Source::User, g_clock));
}

void test_negative_room_temp() {
  g_sim->reg[R_ROOM] = 0xFFF6;  // -1.0 °C
  startAndSettle();
  TEST_ASSERT_EQUAL(-10, st().roomX10());
}

void test_compressor_guard_for_schedule_only() {
  startAndSettle();  // AC on since "now"
  TEST_ASSERT_EQUAL((int)Result::Guarded, (int)g_cli->setPower(false, Source::Schedule, g_clock));
  TEST_ASSERT_TRUE(g_cli->powerGuardLeftMs(false, g_clock) > 0);
  TEST_ASSERT_EQUAL((int)Result::Ok, (int)g_cli->setPower(false, Source::User, g_clock));
  runFor(5000);
  TEST_ASSERT_EQUAL(0, g_sim->reg[R_POWER]);
  TEST_ASSERT_EQUAL((int)Result::Guarded, (int)g_cli->setPower(true, Source::Auto, g_clock));
  runFor(AIM_COMP_MIN_STOP_S * 1000);
  TEST_ASSERT_EQUAL(0u, g_cli->powerGuardLeftMs(true, g_clock));
  TEST_ASSERT_EQUAL((int)Result::Ok, (int)g_cli->setPower(true, Source::Schedule, g_clock));
}

void test_features_off_are_unsupported() {
  startAndSettle();
  TEST_ASSERT_EQUAL((int)Result::Unsupported, (int)g_cli->setSwing(true, g_clock));
  TEST_ASSERT_EQUAL((int)Result::Unsupported, (int)g_cli->setPurify(true, g_clock));
}

void test_purify_exception_marks_unsupported() {
  g_sim->unsupported[R_PURIFY] = true;
  g_cli->setFeatures(false, true);
  g_cli->start(g_clock);
  runFor(8000);
  TEST_ASSERT_EQUAL((int)Link::Ok, (int)st().link);
  TEST_ASSERT_TRUE(st().unsupportedMask & bit(R_PURIFY));
  TEST_ASSERT_EQUAL((int)Result::Unsupported, (int)g_cli->setPurify(true, g_clock));
}

void test_write_only_registers() {
  g_sim->reg[R_FILTER] = 1;
  startAndSettle();
  TEST_ASSERT_TRUE(st().filterAlarm());
  TEST_ASSERT_EQUAL((int)Result::Ok, (int)g_cli->clearFilterAlarm(g_clock));
  TEST_ASSERT_EQUAL((int)Result::Ok, (int)g_cli->setBuzzer(false, g_clock));
  runFor(5000);
  TEST_ASSERT_EQUAL(2, g_sim->countFc(modbus::FC_WRITE_SINGLE));
  TEST_ASSERT_FALSE(st().filterAlarm());
}

// ---- Link loss ----

void test_no_reply_then_recover() {
  startAndSettle();
  g_sim->dropNext = 1000;
  runFor(6000);
  TEST_ASSERT_EQUAL((int)Link::NoReply, (int)st().link);
  TEST_ASSERT_TRUE(st().everValid);   // last values kept (shown greyed)
  TEST_ASSERT_EQUAL(240, st().setX10());
  TEST_ASSERT_FALSE(st().controllable());
  TEST_ASSERT_TRUE(g_events & EV_LINK);
  g_sim->dropNext = 0;
  runFor(8000);
  TEST_ASSERT_TRUE(st().controllable());
}

void test_two_misses_are_retried() {
  startAndSettle();
  g_sim->dropNext = 2;
  runFor(6000);
  TEST_ASSERT_EQUAL((int)Link::Ok, (int)st().link);
  TEST_ASSERT_EQUAL(0, (int)(g_events & EV_LINK));
}

void test_bad_crc_reply_retried() {
  startAndSettle();
  g_sim->corruptNext = true;
  runFor(6000);
  TEST_ASSERT_EQUAL((int)Link::Ok, (int)st().link);
  TEST_ASSERT_TRUE(g_cli->stats().badFrame >= 1);
}

void test_aim_lost_ac_keeps_values() {
  startAndSettle();
  g_cli->setTempX10(260, Source::User, g_clock);
  g_sim->acLost = true;
  g_sim->ignoreWrite[R_SET] = true;
  runFor(6000);
  TEST_ASSERT_EQUAL((int)Link::AimLost, (int)st().link);
  TEST_ASSERT_EQUAL(240, st().setX10());
  TEST_ASSERT_EQUAL((int)Result::NotReady, (int)g_cli->setPower(false, Source::User, g_clock));
  g_sim->acLost = false;
  runFor(4000);
  TEST_ASSERT_EQUAL((int)Link::Ok, (int)st().link);
}

void test_wrong_address_is_no_reply() {
  g_cli->setAddress(3);
  g_cli->start(g_clock);
  runFor(8000);
  TEST_ASSERT_EQUAL((int)Link::NoReply, (int)st().link);
  TEST_ASSERT_FALSE(st().everValid);
}

void test_stop_goes_off() {
  startAndSettle();
  g_cli->stop();
  TEST_ASSERT_EQUAL((int)Link::Off, (int)st().link);
  const size_t n = g_sim->frames.size();
  runFor(5000);
  TEST_ASSERT_EQUAL(n, g_sim->frames.size());
}

// ---- Communication test ----

void test_comm_test_lists_all_registers() {
  startAndSettle();
  TEST_ASSERT_TRUE(g_cli->requestTest());
  TEST_ASSERT_FALSE(g_cli->requestTest());
  runFor(15000);
  TEST_ASSERT_FALSE(g_cli->testBusy());
  TEST_ASSERT_TRUE(g_events & EV_TEST_DONE);
  const TestRow *rows = g_cli->testRows();
  TEST_ASSERT_EQUAL((int)modbus::Status::Ok, (int)rows[R_SET].status);
  TEST_ASSERT_EQUAL(240, rows[R_SET].value);
  TEST_ASSERT_EQUAL(4, rows[R_ROOM].fc);
  TEST_ASSERT_EQUAL((int)modbus::Status::Exception, (int)rows[13].status);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_startup_reads_first_never_writes);
  RUN_TEST(test_poll_cycle_order);
  RUN_TEST(test_gap_between_requests);
  RUN_TEST(test_first_frame_lost_is_absorbed);
  RUN_TEST(test_searching_blocks_control);
  RUN_TEST(test_unchanged_value_not_sent);
  RUN_TEST(test_debounce_sends_latest_only);
  RUN_TEST(test_back_to_original_before_send_cancels);
  RUN_TEST(test_write_has_priority_over_poll);
  RUN_TEST(test_apply_fails_after_three_readbacks);
  RUN_TEST(test_late_apply_clears_failed);
  RUN_TEST(test_remote_change_is_displayed);
  RUN_TEST(test_temp_limits_by_mode);
  RUN_TEST(test_negative_room_temp);
  RUN_TEST(test_compressor_guard_for_schedule_only);
  RUN_TEST(test_features_off_are_unsupported);
  RUN_TEST(test_purify_exception_marks_unsupported);
  RUN_TEST(test_write_only_registers);
  RUN_TEST(test_no_reply_then_recover);
  RUN_TEST(test_two_misses_are_retried);
  RUN_TEST(test_bad_crc_reply_retried);
  RUN_TEST(test_aim_lost_ac_keeps_values);
  RUN_TEST(test_wrong_address_is_no_reply);
  RUN_TEST(test_stop_goes_off);
  RUN_TEST(test_comm_test_lists_all_registers);
  return UNITY_END();
}

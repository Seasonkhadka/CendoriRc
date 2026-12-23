#include <unity.h>

#include "../sim/AimSimulator.h"
#include "aim/AimClient.h"
#include "aim/AimLink.h"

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

// ---- Mode / fan ignored by the AC: sent again ----

static int modeWrites() {
  int n = 0;
  for (auto &f : g_sim->frames)
    if (f.tx[1] == 6 && f.tx[3] == R_MODE) n++;
  return n;
}

void test_ignored_mode_is_sent_again() {
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Dry, Source::User, g_clock);
  runFor(15000);
  TEST_ASSERT_EQUAL(1, modeWrites());
  TEST_ASSERT_TRUE(st().applying(R_MODE));  // no "failed" yet
  g_sim->ignoreWrite[R_MODE] = false;
  runFor(20000);
  TEST_ASSERT_EQUAL(2, modeWrites());
  TEST_ASSERT_EQUAL((int)Mode::Dry, g_sim->reg[R_MODE]);
  TEST_ASSERT_FALSE(st().applying(R_MODE));
  TEST_ASSERT_FALSE(st().failedMask & bit(R_MODE));
  runFor(60000);
  TEST_ASSERT_EQUAL(2, modeWrites());  // nothing more once it is applied
}

void test_mode_resent_without_limit() {
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Dry, Source::User, g_clock);
  runFor(600000);  // 10 min ignored: still sent every ~20 s, never "failed"
  TEST_ASSERT_TRUE(modeWrites() >= 20);
  TEST_ASSERT_TRUE(st().applying(R_MODE));
  TEST_ASSERT_FALSE(st().failedMask & bit(R_MODE));
  TEST_ASSERT_EQUAL((int)Mode::Dry, (int)st().mode());  // the choice is shown meanwhile
  g_sim->ignoreWrite[R_MODE] = false;
  const int n = modeWrites();
  runFor(30000);
  TEST_ASSERT_EQUAL((int)Mode::Dry, g_sim->reg[R_MODE]);
  TEST_ASSERT_FALSE(st().applying(R_MODE));
  runFor(60000);
  TEST_ASSERT_EQUAL(n + 1, modeWrites());  // stops once taken
}

void test_fan_still_gives_up() {
  startAndSettle();  // cool
  g_sim->ignoreWrite[R_FAN] = true;
  g_cli->setFan(3, Source::User, g_clock);
  runFor(150000);
  int n = 0;
  for (auto &f : g_sim->frames)
    if (f.tx[1] == 6 && f.tx[3] == R_FAN) n++;
  TEST_ASSERT_EQUAL(AIM_SENDS, n);
  TEST_ASSERT_TRUE(st().failedMask & bit(R_FAN));
  TEST_ASSERT_FALSE(st().refusedMask & bit(R_FAN));  // "적용 실패", not "변경 불가"
}

// ---- Cool <-> heat: sent every AIM_CHANGEOVER_GAP_MS with no limit ----

void test_cool_heat_resent_without_limit() {
  const uint32_t gap = AIM_CHANGEOVER_GAP_MS;
  startAndSettle();  // cool
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Heat, Source::User, g_clock);
  runFor(gap - 5000);
  TEST_ASSERT_EQUAL(1, modeWrites());
  TEST_ASSERT_TRUE(st().applying(R_MODE));
  runFor(10000);
  TEST_ASSERT_EQUAL(2, modeWrites());
  runFor(600000);  // 10 min ignored: still sent, never "변경 불가"
  TEST_ASSERT_TRUE(modeWrites() >= (int)(600000 / gap));
  TEST_ASSERT_TRUE(st().applying(R_MODE));
  TEST_ASSERT_FALSE(st().failedMask & bit(R_MODE));
  TEST_ASSERT_FALSE(st().refusedMask & bit(R_MODE));
  TEST_ASSERT_EQUAL((int)Mode::Heat, (int)st().mode());  // the choice is shown meanwhile
  const int n = modeWrites();
  g_sim->ignoreWrite[R_MODE] = false;
  runFor(gap + 5000);
  TEST_ASSERT_EQUAL((int)Mode::Heat, g_sim->reg[R_MODE]);
  TEST_ASSERT_FALSE(st().applying(R_MODE));
  runFor(120000);
  TEST_ASSERT_EQUAL(n + 1, modeWrites());  // stops once taken
}

void test_heat_cool_taken_on_a_retry() {
  g_sim->reg[R_MODE] = (uint16_t)Mode::Heat;
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Cool, Source::User, g_clock);
  runFor(AIM_CHANGEOVER_GAP_MS + AIM_CHANGEOVER_GAP_MS / 2);  // second send done, still ignored
  TEST_ASSERT_EQUAL(2, modeWrites());
  g_sim->ignoreWrite[R_MODE] = false;
  runFor(AIM_CHANGEOVER_GAP_MS + 5000);
  TEST_ASSERT_EQUAL(3, modeWrites());
  TEST_ASSERT_EQUAL((int)Mode::Cool, g_sim->reg[R_MODE]);
  TEST_ASSERT_FALSE(st().applying(R_MODE));
  TEST_ASSERT_FALSE(st().failedMask & bit(R_MODE));
  TEST_ASSERT_FALSE(st().refusedMask & bit(R_MODE));
}

void test_refused_cleared_by_next_change() {
  startAndSettle();  // cool
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Heat, Source::User, g_clock);
  runFor(5000);
  g_sim->reg[R_MODE] = (uint16_t)Mode::Fan;  // the AC takes another mode by itself
  runFor(AIM_CHANGEOVER_GAP_MS + 10000);
  TEST_ASSERT_EQUAL(1, modeWrites());  // the AC is not overruled
  TEST_ASSERT_FALSE(st().applying(R_MODE));
  TEST_ASSERT_TRUE(st().refusedMask & bit(R_MODE));
  TEST_ASSERT_EQUAL((int)Mode::Fan, (int)st().mode());
  g_sim->ignoreWrite[R_MODE] = false;
  g_cli->setMode(Mode::Dry, Source::User, g_clock);
  TEST_ASSERT_FALSE(st().refusedMask & bit(R_MODE));
  runFor(10000);
  TEST_ASSERT_EQUAL((int)Mode::Dry, g_sim->reg[R_MODE]);
}

// ---- Resends: no read-backs (the poll cycle watches), held while the AC is off ----

static int modeReadBacks() {
  int n = 0;
  for (auto &f : g_sim->frames)
    if (f.tx[1] == 3 && f.tx[3] == R_MODE && f.tx[5] == 1) n++;
  return n;
}

void test_resend_adds_only_the_write() {
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Dry, Source::User, g_clock);
  runFor(15000);  // first send and its read-backs
  TEST_ASSERT_TRUE(modeReadBacks() >= 3);
  g_sim->frames.clear();
  runFor(600000);
  TEST_ASSERT_EQUAL(0, modeReadBacks());
  TEST_ASSERT_TRUE(modeWrites() >= 28);                      // still every ~20 s
  TEST_ASSERT_TRUE(g_sim->frames.size() < (size_t)(600 * 2.1));  // ~2 poll frames/s + the writes
  TEST_ASSERT_TRUE(st().applying(R_MODE));
  // the AC takes it between two sends: seen by the poll cycle, nothing more sent
  const int n = modeWrites();
  g_events = 0;
  g_sim->reg[R_MODE] = (uint16_t)Mode::Dry;
  runFor(4000);
  TEST_ASSERT_FALSE(st().applying(R_MODE));
  TEST_ASSERT_TRUE(g_events & EV_APPLIED);
  TEST_ASSERT_FALSE(st().failedMask & bit(R_MODE));
  runFor(60000);
  TEST_ASSERT_EQUAL(n, modeWrites());
}

void test_mode_held_while_ac_off() {
  g_sim->reg[R_POWER] = 0;
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;                  // this unit takes no mode while off
  g_cli->setMode(Mode::Heat, Source::User, g_clock);  // cool -> heat
  runFor(600000);
  TEST_ASSERT_EQUAL(1, modeWrites());  // sent once, then nothing while off
  TEST_ASSERT_TRUE(st().applying(R_MODE));
  TEST_ASSERT_FALSE(st().failedMask & bit(R_MODE));
  g_sim->ignoreWrite[R_MODE] = false;
  g_sim->reg[R_POWER] = 1;  // switched on with the handheld remote
  runFor(8000);             // seen by the poll cycle, sent at once
  TEST_ASSERT_EQUAL(2, modeWrites());
  TEST_ASSERT_EQUAL((int)Mode::Heat, g_sim->reg[R_MODE]);
  TEST_ASSERT_FALSE(st().applying(R_MODE));
}

void test_mode_held_while_off_then_rc_power_on() {
  g_sim->reg[R_POWER] = 0;
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Dry, Source::User, g_clock);
  runFor(300000);
  TEST_ASSERT_EQUAL(1, modeWrites());
  g_sim->ignoreWrite[R_MODE] = false;
  g_sim->frames.clear();
  g_cli->setPower(true, Source::User, g_clock);
  runFor(8000);
  int iMode = -1, iPower = -1;
  for (size_t i = 0; i < g_sim->frames.size(); i++) {
    const SimFrame &f = g_sim->frames[i];
    if (f.tx[1] != 6) continue;
    if (f.tx[3] == R_MODE && iMode < 0) iMode = (int)i;
    if (f.tx[3] == R_POWER && iPower < 0) iPower = (int)i;
  }
  TEST_ASSERT_TRUE(iMode >= 0 && iPower > iMode);  // the mode goes again, before power
  TEST_ASSERT_EQUAL((int)Mode::Dry, g_sim->reg[R_MODE]);
  TEST_ASSERT_EQUAL(1, g_sim->reg[R_POWER]);
  TEST_ASSERT_FALSE(st().applying(R_MODE));
  TEST_ASSERT_FALSE(st().applying(R_POWER));
}

// ---- Fan while heating: sent once, the AC's fan shown ----

static int fanWrites() {
  int n = 0;
  for (auto &f : g_sim->frames)
    if (f.tx[1] == 6 && f.tx[3] == R_FAN) n++;
  return n;
}

void test_fan_in_heat_sent_once_then_ac_value() {
  g_sim->reg[R_MODE] = (uint16_t)Mode::Heat;
  startAndSettle();  // fan 2
  g_sim->ignoreWrite[R_FAN] = true;
  g_cli->setFan(3, Source::User, g_clock);
  TEST_ASSERT_EQUAL(3, st().fan());  // shown while it is tried
  runFor(15000);
  TEST_ASSERT_EQUAL(1, fanWrites());
  TEST_ASSERT_FALSE(st().applying(R_FAN));
  TEST_ASSERT_TRUE(st().failedMask & bit(R_FAN));
  TEST_ASSERT_FALSE(st().refusedMask & bit(R_FAN));
  TEST_ASSERT_EQUAL(2, st().fan());  // the AC's real fan
  runFor(120000);
  TEST_ASSERT_EQUAL(1, fanWrites());
}

void test_fan_in_heat_with_ac_off_resent_while_off() {
  g_sim->reg[R_MODE] = (uint16_t)Mode::Heat;
  g_sim->reg[R_POWER] = 0;  // off in heat mode: not heating
  startAndSettle();         // fan 2
  g_sim->ignoreWrite[R_FAN] = true;  // slow to take it (just after a heat run)
  g_cli->setFan(3, Source::User, g_clock);
  runFor(15000);  // past the read-backs: not failed (the heat rule would fail it here)
  TEST_ASSERT_EQUAL(1, fanWrites());
  TEST_ASSERT_TRUE(st().applying(R_FAN));
  TEST_ASSERT_FALSE(st().failedMask & bit(R_FAN));
  TEST_ASSERT_EQUAL(3, st().fan());
  g_sim->ignoreWrite[R_FAN] = false;
  runFor(15000);  // sent again after the gap while the AC stays off
  TEST_ASSERT_EQUAL(2, fanWrites());
  TEST_ASSERT_EQUAL(3, g_sim->reg[R_FAN]);
  TEST_ASSERT_FALSE(st().applying(R_FAN));
  TEST_ASSERT_EQUAL(0, g_sim->reg[R_POWER]);  // still off: only the fan value was set
}

void test_fan_resent_while_off_up_to_the_limit() {
  g_sim->reg[R_POWER] = 0;
  startAndSettle();  // cool, off, fan 2
  g_sim->ignoreWrite[R_FAN] = true;  // never taken
  g_cli->setFan(3, Source::User, g_clock);
  runFor(120000);
  TEST_ASSERT_EQUAL(AIM_SENDS, fanWrites());
  TEST_ASSERT_FALSE(st().applying(R_FAN));
  TEST_ASSERT_TRUE(st().failedMask & bit(R_FAN));
  TEST_ASSERT_EQUAL(2, st().fan());  // the AC's real fan
  TEST_ASSERT_EQUAL(0, g_sim->reg[R_POWER]);
  runFor(60000);
  TEST_ASSERT_EQUAL(AIM_SENDS, fanWrites());  // nothing more
}

void test_fan_in_cool_still_resent() {
  startAndSettle();  // cool, fan 2
  g_sim->ignoreWrite[R_FAN] = true;
  g_cli->setFan(3, Source::User, g_clock);
  runFor(30000);
  TEST_ASSERT_EQUAL(2, fanWrites());
}

// ---- Fan / set temp during a mode change: held until the mode is in ----

static int tempWrites() {
  int n = 0;
  for (auto &f : g_sim->frames)
    if (f.tx[1] == 6 && f.tx[3] == R_SET) n++;
  return n;
}

void test_fan_and_temp_held_while_cool_heat_applies() {
  startAndSettle();  // cool, fan 2
  g_sim->ignoreWrite[R_MODE] = true;  // the outdoor unit holds the changeover
  g_cli->setMode(Mode::Heat, Source::User, g_clock);
  runFor(3000);
  g_cli->setFan(3, Source::User, g_clock);
  g_cli->setTempX10(250, Source::User, g_clock);
  runFor(60000);  // mode still not taken: fan / temp not sent, still "applying"
  TEST_ASSERT_EQUAL(0, fanWrites());
  TEST_ASSERT_EQUAL(0, tempWrites());
  TEST_ASSERT_TRUE(st().applying(R_FAN));
  TEST_ASSERT_TRUE(st().applying(R_SET));
  TEST_ASSERT_FALSE(st().failedMask & (bit(R_FAN) | bit(R_SET)));
  g_sim->ignoreWrite[R_MODE] = false;  // the AC takes heat on the next resend
  runFor(60000);
  TEST_ASSERT_EQUAL((int)Mode::Heat, g_sim->reg[R_MODE]);
  TEST_ASSERT_EQUAL(1, fanWrites());  // now in heat: one send
  TEST_ASSERT_EQUAL(1, tempWrites());
  TEST_ASSERT_EQUAL(3, g_sim->reg[R_FAN]);
  TEST_ASSERT_EQUAL(250, g_sim->reg[R_SET]);
  TEST_ASSERT_FALSE(st().applying(R_FAN));
  TEST_ASSERT_FALSE(st().applying(R_SET));
}

void test_fan_held_during_heat_cool_then_resent_in_cool() {
  g_sim->reg[R_MODE] = (uint16_t)Mode::Heat;
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Cool, Source::User, g_clock);
  runFor(3000);
  g_cli->setFan(3, Source::User, g_clock);
  runFor(20000);
  TEST_ASSERT_EQUAL(0, fanWrites());
  g_sim->ignoreWrite[R_FAN] = true;   // in cool an ignored fan is resent (not the heat one-send rule)
  g_sim->ignoreWrite[R_MODE] = false;
  runFor(40000);  // cool taken, fan sent and ignored
  TEST_ASSERT_EQUAL((int)Mode::Cool, g_sim->reg[R_MODE]);
  const int n = fanWrites();
  TEST_ASSERT_TRUE(n >= 1);
  runFor(30000);
  TEST_ASSERT_TRUE(fanWrites() > n);
  TEST_ASSERT_TRUE(st().applying(R_FAN));
}

void test_fan_and_temp_sent_after_hold_limit() {
  startAndSettle();  // cool, fan 2
  g_sim->ignoreWrite[R_MODE] = true;  // the AC never takes heat
  g_cli->setMode(Mode::Heat, Source::User, g_clock);
  runFor(3000);
  g_cli->setFan(3, Source::User, g_clock);
  g_cli->setTempX10(250, Source::User, g_clock);
  runFor(AIM_HOLD_MAX_MS - 3000 - 2000);  // just before the limit: still held
  TEST_ASSERT_EQUAL(0, fanWrites());
  TEST_ASSERT_EQUAL(0, tempWrites());
  runFor(10000);  // past the limit: sent anyway, the AC (still cool) takes them
  TEST_ASSERT_EQUAL(1, fanWrites());
  TEST_ASSERT_EQUAL(1, tempWrites());
  TEST_ASSERT_EQUAL(3, g_sim->reg[R_FAN]);
  TEST_ASSERT_EQUAL(250, g_sim->reg[R_SET]);
  TEST_ASSERT_FALSE(st().applying(R_FAN));
  TEST_ASSERT_FALSE(st().applying(R_SET));
  TEST_ASSERT_TRUE(st().applying(R_MODE));  // the mode keeps being resent
}

void test_no_resend_after_power_off() {
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Heat, Source::User, g_clock);
  runFor(8000);
  g_cli->setPower(false, Source::User, g_clock);
  runFor(120000);
  TEST_ASSERT_EQUAL(1, modeWrites());
  TEST_ASSERT_FALSE(st().applying(R_MODE));
  TEST_ASSERT_FALSE(st().power());
}

void test_no_resend_after_handheld_change() {
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Heat, Source::User, g_clock);
  runFor(8000);
  g_sim->reg[R_MODE] = (uint16_t)Mode::Dry;
  runFor(120000);
  TEST_ASSERT_EQUAL(1, modeWrites());
  TEST_ASSERT_EQUAL((int)Mode::Dry, (int)st().mode());
}

void test_new_choice_replaces_resend() {
  startAndSettle();
  g_sim->ignoreWrite[R_MODE] = true;
  g_cli->setMode(Mode::Dry, Source::User, g_clock);
  runFor(25000);  // sent twice
  g_sim->ignoreWrite[R_MODE] = false;
  g_cli->setMode(Mode::Fan, Source::User, g_clock);
  runFor(60000);
  TEST_ASSERT_EQUAL(3, modeWrites());
  TEST_ASSERT_EQUAL((int)Mode::Fan, g_sim->reg[R_MODE]);
  TEST_ASSERT_FALSE(st().failedMask & bit(R_MODE));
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
  runFor(AIM_RETRY_MS + 3000);  // next attempt AIM_RETRY_MS after the last miss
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

// Never answered: still "searching" (not "no reply"), and it keeps trying.
void test_wrong_address_keeps_searching() {
  g_cli->setAddress(3);
  g_cli->start(g_clock);
  runFor(40000);
  TEST_ASSERT_EQUAL((int)Link::Searching, (int)st().link);
  TEST_ASSERT_FALSE(st().everValid);
  TEST_ASSERT_TRUE(g_sim->frames.size() >= 3 * (1 + AIM_TRIES));  // 3 rounds: throw-away + tries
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

// ---- Link modes, boot delay, scan, retry (AimLink + client + simulator) ----
// bootRun() is AcController's task loop without the RTOS: service the link,
// do its step, then one bus transaction if the port is open.
// g_clock = ms since boot.

// The PC protocol (rs485_link with its B6 auto-send). Any PC frame on the
// line can only happen while running is true.
class FakePc : public PcPort {
public:
  bool running = false;
  int stops = 0, starts = 0;
  void stop() override {
    running = false;
    stops++;
  }
  void start() override {
    running = true;
    starts++;
  }
};

static AimLink *g_link;
static FakePc *g_pc;

static void bootStart(LinkMode m) {
  g_sim->close();
  g_sim->opens = 0;
  g_clock = 0;
  g_pc = new FakePc();
  g_pc->running = m == LinkMode::Off;  // main.cpp starts the PC protocol only in OFF
  g_sim->pcRunning = &g_pc->running;
  g_link = new AimLink(*g_sim, *g_cli, g_pc, m);
}

static void bootRun(uint32_t untilMs) {
  while ((int32_t)(g_clock - untilMs) < 0) {
    const AimLink::Step step = g_link->service(g_clock);
    if (step == AimLink::Step::Claim) g_link->claim();
    if (step == AimLink::Step::Release) g_link->release();
    if (step == AimLink::Step::Scan) {
      const int a = g_link->scan(g_cli->address());
      g_link->scanDone(a, g_clock);
    }
    Request req;
    if (g_link->portOpen() && g_cli->next(req, g_clock)) {
      uint8_t rx[modbus::kMaxFrame];
      const size_t n = g_sim->transact(req.tx, req.txLen, rx, req.rxWant, AIM_REPLY_TIMEOUT_MS);
      g_cli->complete(req, rx, n, g_clock);
    } else {
      g_clock += 10;
    }
    g_events |= g_cli->takeEvents();
  }
}

static void bootEnd() {
  g_sim->pcRunning = nullptr;
  delete g_link;
  delete g_pc;
}

// Largest silence between two AIM frames sent after `from`.
static uint32_t maxFrameGap(uint32_t from) {
  uint32_t last = from, gap = 0;
  for (auto &f : g_sim->frames) {
    if (f.startMs < from) continue;
    if (f.startMs - last > gap) gap = f.startMs - last;
    last = f.startMs;
  }
  return gap;
}

// ON saved -> reboot: nothing on the bus during the boot delay, then the
// port opens and polling starts by itself. The PC protocol never runs.
void test_on_boot_waits_then_polls() {
  bootStart(LinkMode::On);
  bootRun(AIM_BOOT_DELAY_MS - 10);
  TEST_ASSERT_EQUAL(0, g_sim->opens);
  TEST_ASSERT_EQUAL(0, (int)g_sim->frames.size());
  TEST_ASSERT_EQUAL((int)Link::Searching, (int)st().link);  // "에어컨 찾는 중..." from boot
  bootRun(AIM_BOOT_DELAY_MS + 5000);
  TEST_ASSERT_EQUAL(1, g_sim->opens);
  TEST_ASSERT_TRUE(g_sim->frames[0].startMs >= AIM_BOOT_DELAY_MS);
  TEST_ASSERT_TRUE(st().controllable());
  TEST_ASSERT_EQUAL(0, g_pc->starts);
  TEST_ASSERT_FALSE(g_pc->running);
  TEST_ASSERT_EQUAL(0, g_sim->collisions);
  bootEnd();
}

// Whatever address is saved, the scan finds the AIM (ON and AUTO).
void test_on_wrong_saved_address_found_by_scan() {
  g_sim->addr = 7;
  g_cli->setAddress(1);
  bootStart(LinkMode::On);
  bootRun(AIM_BOOT_DELAY_MS + 15000);
  TEST_ASSERT_EQUAL(7, g_cli->address());
  TEST_ASSERT_TRUE(st().controllable());
  bootEnd();
}

// The AIM answers only 8 s after the RC started talking and loses the first
// frame it hears: the RC keeps searching and connects on its own.
void test_on_late_aim_first_frame_lost() {
  const uint32_t alive = AIM_BOOT_DELAY_MS + 8000;
  g_sim->aliveAtMs = alive;
  g_sim->dropFirstAfterOpen = true;
  bootStart(LinkMode::On);
  bootRun(alive - 10);
  TEST_ASSERT_EQUAL((int)Link::Searching, (int)st().link);
  TEST_ASSERT_TRUE(g_link->portOpen());
  bootRun(alive + AIM_RETRY_MS + 5000);
  TEST_ASSERT_TRUE(st().controllable());
  bool sawLost = false;  // the first frame the AIM heard was lost (and absorbed)
  for (auto &f : g_sim->frames)
    if (f.startMs >= alive) {
      sawLost = !f.replied;
      break;
    }
  TEST_ASSERT_TRUE(sawLost);
  bootEnd();
}

// ON, AIM gone for 5 minutes: never gives up (an attempt at least every
// AIM_RETRY_MS, port kept), then it comes back and the link recovers.
void test_on_aim_missing_5_min_then_back() {
  bootStart(LinkMode::On);
  bootRun(AIM_BOOT_DELAY_MS + 5000);
  TEST_ASSERT_TRUE(st().controllable());
  g_sim->silent = true;
  const uint32_t goneAt = g_clock;
  bootRun(goneAt + 300000);
  TEST_ASSERT_EQUAL((int)Link::NoReply, (int)st().link);
  TEST_ASSERT_TRUE(st().everValid);  // last values kept (grey)
  TEST_ASSERT_TRUE(g_link->portOpen());
  TEST_ASSERT_EQUAL(1, g_sim->opens);
  TEST_ASSERT_TRUE(maxFrameGap(goneAt) <= AIM_RETRY_MS + 1000);
  g_sim->silent = false;
  g_events = 0;
  bootRun(g_clock + AIM_RETRY_MS + 5000);
  TEST_ASSERT_TRUE(st().controllable());
  TEST_ASSERT_TRUE(g_events & EV_LINK);  // the screen is told
  bootEnd();
}

// Frames per scan: one throw-away + addresses 1..15.
static const int kScanFrames = 1 + (AIM_ADDR_MAX - AIM_ADDR_MIN + 1);

// AUTO (default): never the PC protocol. 10 s after boot 1..15 are scanned
// and the AIM found at address 5 (address 1 saved) is used.
void test_auto_boot_scans_and_finds() {
  g_sim->addr = 5;
  bootStart(LinkMode::Auto);
  bootRun(AIM_BOOT_DELAY_MS - 10);
  TEST_ASSERT_EQUAL(0, (int)g_sim->frames.size());
  TEST_ASSERT_FALSE(g_link->active());
  bootRun(AIM_BOOT_DELAY_MS + 15000);
  TEST_ASSERT_TRUE(g_link->active());
  TEST_ASSERT_EQUAL(5, g_cli->address());
  TEST_ASSERT_TRUE(st().controllable());
  TEST_ASSERT_EQUAL(0, g_pc->starts);  // no PC / B6 frame ever possible
  TEST_ASSERT_FALSE(g_pc->running);
  TEST_ASSERT_EQUAL(0, g_sim->collisions);
  bootEnd();
}

// AUTO, no AIM: probed for AIM_PROBE_MS after the boot delay (whole passes),
// then nothing on the line; the PC protocol never runs. requestProbe() (the
// user turns the AC on) probes again and finds the AIM (user 2026-12-22).
void test_auto_probe_then_quiet_until_asked() {
  g_sim->silent = true;
  bootStart(LinkMode::Auto);
  bootRun(AIM_BOOT_DELAY_MS + 180000);
  TEST_ASSERT_FALSE(g_link->active());
  TEST_ASSERT_FALSE(g_link->probing(g_clock));
  TEST_ASSERT_EQUAL(0, g_pc->starts);
  TEST_ASSERT_TRUE(g_link->portOpen());
  TEST_ASSERT_EQUAL(1, g_sim->opens);
  const int frames = (int)g_sim->frames.size();
  TEST_ASSERT_TRUE(frames >= kScanFrames);
  TEST_ASSERT_EQUAL(0, frames % kScanFrames);  // whole passes only
  // a pass started before the probe end finishes; nothing after that
  TEST_ASSERT_TRUE(g_sim->frames.back().startMs < AIM_BOOT_DELAY_MS + AIM_PROBE_MS + 15000);
  g_sim->silent = false;
  bootRun(g_clock + 60000);
  TEST_ASSERT_EQUAL(frames, (int)g_sim->frames.size());  // still quiet: no periodic scan
  g_link->requestProbe();
  TEST_ASSERT_TRUE(g_link->service(g_clock) == AimLink::Step::Scan);
  g_link->scanDone(g_link->scan(g_cli->address()), g_clock);
  bootRun(g_clock + 5000);
  TEST_ASSERT_TRUE(g_link->active());
  TEST_ASSERT_TRUE(st().controllable());
  TEST_ASSERT_EQUAL(0, g_sim->collisions);
  bootEnd();
}

// AUTO, AIM found and then gone for 5 minutes: 통신 끊김 (no reply, values
// kept), retried at least every 15 s, the port stays the AIM's (never back
// to the PC protocol), and the link recovers on its own.
void test_auto_found_then_lost_5_min_keeps_port() {
  bootStart(LinkMode::Auto);
  bootRun(AIM_BOOT_DELAY_MS + 15000);
  TEST_ASSERT_TRUE(g_link->active());
  g_sim->silent = true;
  const uint32_t goneAt = g_clock;
  bootRun(goneAt + 300000);
  TEST_ASSERT_EQUAL((int)Link::NoReply, (int)st().link);
  TEST_ASSERT_TRUE(st().everValid);
  TEST_ASSERT_TRUE(g_link->active());
  TEST_ASSERT_TRUE(g_link->portOpen());
  TEST_ASSERT_EQUAL(1, g_sim->opens);
  TEST_ASSERT_EQUAL(0, g_pc->starts);
  TEST_ASSERT_TRUE(maxFrameGap(goneAt) <= AIM_RETRY_MS + 1000);
  g_sim->silent = false;
  g_events = 0;
  bootRun(g_clock + AIM_RETRY_MS + 5000);
  TEST_ASSERT_TRUE(st().controllable());
  TEST_ASSERT_TRUE(g_events & EV_LINK);
  TEST_ASSERT_EQUAL(0, g_sim->collisions);
  bootEnd();
}

// OFF -> AUTO at runtime: the PC protocol stops for good, the scan starts.
void test_off_to_auto_stops_pc() {
  bootStart(LinkMode::Off);
  bootRun(AIM_BOOT_DELAY_MS + 5000);
  TEST_ASSERT_TRUE(g_pc->running);
  g_link->setMode(LinkMode::Auto);
  bootRun(g_clock + 15000);
  TEST_ASSERT_FALSE(g_pc->running);
  TEST_ASSERT_EQUAL(1, g_pc->stops);
  TEST_ASSERT_TRUE(g_link->active());
  TEST_ASSERT_EQUAL(0, g_sim->collisions);
  bootEnd();
}

// OFF: the AIM port is never opened and no AIM frame is ever sent.
void test_off_no_aim_traffic() {
  bootStart(LinkMode::Off);
  bootRun(120000);
  TEST_ASSERT_EQUAL(0, g_sim->opens);
  TEST_ASSERT_EQUAL(0, (int)g_sim->frames.size());
  TEST_ASSERT_EQUAL((int)Link::Off, (int)st().link);
  TEST_ASSERT_TRUE(g_pc->running);
  TEST_ASSERT_EQUAL(0, g_pc->stops);
  bootEnd();
}

// ON -> OFF at runtime: port closed, client stopped, PC protocol back.
void test_on_to_off_closes_port() {
  bootStart(LinkMode::On);
  bootRun(AIM_BOOT_DELAY_MS + 5000);
  TEST_ASSERT_TRUE(g_sim->isOpen);
  g_link->setMode(LinkMode::Off);
  const size_t n = g_sim->frames.size();
  bootRun(g_clock + 30000);
  TEST_ASSERT_FALSE(g_sim->isOpen);
  TEST_ASSERT_EQUAL((int)Link::Off, (int)st().link);
  TEST_ASSERT_TRUE(g_pc->running);
  TEST_ASSERT_EQUAL(n, g_sim->frames.size());
  bootEnd();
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
  RUN_TEST(test_ignored_mode_is_sent_again);
  RUN_TEST(test_mode_resent_without_limit);
  RUN_TEST(test_fan_still_gives_up);
  RUN_TEST(test_cool_heat_resent_without_limit);
  RUN_TEST(test_heat_cool_taken_on_a_retry);
  RUN_TEST(test_refused_cleared_by_next_change);
  RUN_TEST(test_resend_adds_only_the_write);
  RUN_TEST(test_mode_held_while_ac_off);
  RUN_TEST(test_mode_held_while_off_then_rc_power_on);
  RUN_TEST(test_fan_in_heat_sent_once_then_ac_value);
  RUN_TEST(test_fan_in_heat_with_ac_off_resent_while_off);
  RUN_TEST(test_fan_resent_while_off_up_to_the_limit);
  RUN_TEST(test_fan_in_cool_still_resent);
  RUN_TEST(test_fan_and_temp_held_while_cool_heat_applies);
  RUN_TEST(test_fan_held_during_heat_cool_then_resent_in_cool);
  RUN_TEST(test_fan_and_temp_sent_after_hold_limit);
  RUN_TEST(test_no_resend_after_power_off);
  RUN_TEST(test_no_resend_after_handheld_change);
  RUN_TEST(test_new_choice_replaces_resend);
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
  RUN_TEST(test_wrong_address_keeps_searching);
  RUN_TEST(test_stop_goes_off);
  RUN_TEST(test_comm_test_lists_all_registers);
  RUN_TEST(test_on_boot_waits_then_polls);
  RUN_TEST(test_on_wrong_saved_address_found_by_scan);
  RUN_TEST(test_on_late_aim_first_frame_lost);
  RUN_TEST(test_on_aim_missing_5_min_then_back);
  RUN_TEST(test_auto_boot_scans_and_finds);
  RUN_TEST(test_auto_probe_then_quiet_until_asked);
  RUN_TEST(test_auto_found_then_lost_5_min_keeps_port);
  RUN_TEST(test_off_to_auto_stops_pc);
  RUN_TEST(test_off_no_aim_traffic);
  RUN_TEST(test_on_to_off_closes_port);
  return UNITY_END();
}

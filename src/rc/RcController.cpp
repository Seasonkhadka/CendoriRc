#include "RcController.h"
#include "RcCaps.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "exhibit/Exhibit.h"
#include "io/plc_protocol.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "port/nvs_util.h"
#include "PlcService.h"
#include "port/esp_time.h"
#include "dev/dev_timing.h"
#include "AiProtocol.h"
#include "RcAuto.h"
#include "RcConfig.h"

namespace {

const char* NVS_NAMESPACE = "rc";
const char* NVS_KEY = "settings";
const uint8_t NVS_VERSION = 3;

// NVS 저장 형식 (uint8_t 만 사용, 패딩 없음)
typedef struct {
	uint8_t version;
	uint8_t mode;
	uint8_t volume;
	uint8_t flags;		// FlagBit
	uint8_t flags2;	// FlagBit2
	uint8_t deviceId;
	uint8_t startMinLo;
	uint8_t startMinHi;
	uint8_t stopMinLo;
	uint8_t stopMinHi;
	uint8_t filterInit;
	uint8_t vsp[12];	// 전열 배기 L/M/H, 전열 급기 L/M/H, 바이패스 배기 L/M/H, 바이패스 급기 L/M/H (0.05V)
} SettingsBlob;

enum FlagBit {
	FB_BYPASS = 0x01, FB_HEATER = 0x02, FB_CLEAN = 0x04, FB_AUTO = 0x08,
	FB_LOCK = 0x10, FB_EXHAUST = 0x20, FB_SUPPLY = 0x40, FB_NIGHT = 0x80
};

// m_vspSkew
enum VspSkew {
	SKEW_NONE = 0, SKEW_HEAT = 1, SKEW_BYPASS = 2
};

enum FlagBit2 {
	FB2_DUST = 0x01, FB2_AI = 0x02, FB2_POSITIVE = 0x04, FB2_NEGATIVE = 0x08, FB2_VSP_SKEWED = 0x10,
	FB2_VSP_SKEWED_BP = 0x20
};

// 양압 / 음압 설정점 (NVS "press", 설정 blob 과 별도 - 기존 blob 형식 유지)
const char* NVS_PRESS_KEY = "press";
const uint8_t NVS_PRESS_VERSION = 1;

typedef struct {
	uint8_t valid;
	uint8_t room;
	uint8_t count;
	uint8_t offsetPct;
	uint8_t capped;
	uint8_t supplyLo, supplyHi;
	uint8_t exhaustLo, exhaustHi;
	uint8_t neededLo, neededHi;
} PressBlobSetup;

typedef struct {
	uint8_t version;
	uint8_t gasWarned;
	PressBlobSetup pos;
	PressBlobSetup neg;
} PressBlob;

void packSetup(const RC::PressureSetup& p, PressBlobSetup& b) {
	b.valid = p.valid;
	b.room = p.room;
	b.count = p.count;
	b.offsetPct = p.offsetPct;
	b.capped = p.capped;
	b.supplyLo = (uint8_t)(p.supply & 0xFF);
	b.supplyHi = (uint8_t)(p.supply >> 8);
	b.exhaustLo = (uint8_t)(p.exhaust & 0xFF);
	b.exhaustHi = (uint8_t)(p.exhaust >> 8);
	b.neededLo = (uint8_t)(p.needed & 0xFF);
	b.neededHi = (uint8_t)(p.needed >> 8);
}

RC::PressureSetup unpackSetup(const PressBlobSetup& b, uint8_t kind) {
	RC::PressureSetup p = {};
	int n = 0;
	RC::pressureRooms(kind, n);
	p.supply = (uint16_t)(b.supplyLo | (b.supplyHi << 8));
	p.exhaust = (uint16_t)(b.exhaustLo | (b.exhaustHi << 8));
	p.needed = (uint16_t)(b.neededLo | (b.neededHi << 8));
	p.room = b.room;
	p.count = b.count;
	p.offsetPct = b.offsetPct;
	p.capped = b.capped != 0;
	// 저장값 검증: 방향이 맞고 정격 이하일 때만 사용
	const bool dirOk = (kind == RC::PRESS_POSITIVE) ? p.supply > p.exhaust : p.exhaust > p.supply;
	p.valid = b.valid && b.room < n && dirOk && p.supply <= RC_FAN_RATED_M3H && p.exhaust <= RC_FAN_RATED_M3H;
	if( !p.valid ) p = RC::PressureSetup();
	return p;
}

class Guard {
public:
	explicit Guard(SemaphoreHandle_t m) : m_m(m) { xSemaphoreTake(m_m, portMAX_DELAY); }
	~Guard() { xSemaphoreGive(m_m); }
private:
	SemaphoreHandle_t m_m;
};

bool vspValid(uint8_t units) {
	return units > RC::VSP_MIN && units < RC::VSP_MAX;
}

// "2.45" -> 49 (0.05V 단위 = V x 20). 범위 밖이거나 숫자가 아니면 false
bool parseVsp(const std::string& s, uint8_t& out) {
	if( s.empty() ) return false;
	char* end = nullptr;
	const float v = strtof(s.c_str(), &end);
	if( end == s.c_str() || *end != '\0' ) return false;
	const long u = std::lround(v * 20.0f);
	if( u <= RC::VSP_MIN || u >= RC::VSP_MAX ) return false;
	out = (uint8_t)u;
	return true;
}

bool parseUint(const std::string& s, long minV, long maxV, long& out) {
	if( s.empty() ) return false;
	char* end = nullptr;
	const long v = strtol(s.c_str(), &end, 10);
	if( end == s.c_str() || *end != '\0' || v < minV || v > maxV ) return false;
	out = v;
	return true;
}

}

RcController& RcController::instance() {
	static RcController s_instance;
	return s_instance;
}

RcController::RcController()
	: m_mutex(xSemaphoreCreateMutex()),
	  m_resvState(RESV_NONE),
	  m_resvSel(PLC::B5_RUN_RSV_TM),
	  m_vspSkew(SKEW_NONE),
	  m_co2HighMs(0),
	  m_co2LowMs(0),
	  m_nvsDirty(false),
	  m_lastChangeMs(0),
	  m_refreshPending(true),
	  m_linkLost(false),
	  m_filterTickMs(0),
	  m_filterRunMs(0) {
}

void RcController::init() {
	esp_err_t err = nvs_flash_init();
	if( err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND ) {
		nvs_flash_erase();
		err = nvs_flash_init();
	}

	RcDto loaded;
	uint8_t skewed = SKEW_NONE;
	const bool ok = (err == ESP_OK) && loadSettings(loaded, skewed);
	if( !ok ) {
		loaded.setDefaults();
		skewed = SKEW_NONE;
	}
	loaded.filterUsedMin = (err == ESP_OK) ? loadFilterMinutes() : 0;
	if( loaded.pressure != RC::PRESS_NONE && !loaded.pressureActive() ) loaded.pressure = RC::PRESS_NONE;
	if( exhibit::on() ) {
		exhibit::init();
		if( loaded.mode == RC::STOP ) loaded.mode = RC::RUN;
		if( loaded.volume == 0 ) loaded.volume = 1;
		exhibit::fillRc(loaded);
	}
	{
		Guard g(m_mutex);
		m_dto = loaded;
		m_vspSkew = skewed;
		// 정전 후: 양압/음압이면 그 VSP 표를 다시 보내고, 아니면서 MAIN 에 양압/음압 표가
		// 남아 있으면 원래 표를 보냄
		if( m_dto.pressureActive() || m_vspSkew != SKEW_NONE ) syncPressureVsp(true);
	}
	if( loaded.mode == RC::START_RESERVE || loaded.mode == RC::STOP_RESERVE ) {
		const uint16_t full = loaded.mode == RC::START_RESERVE ? loaded.startMin : loaded.stopMin;
		const uint16_t saved = (err == ESP_OK) ? loadReserveLeft() : 0;
		const uint16_t left = (saved > 0 && saved <= full) ? saved : full;
		{
			Guard g(m_mutex);
			armReserve(left);
		}
		LOGI("Resume %s timer: %u min left", loaded.mode == RC::START_RESERVE ? "start" : "stop", (unsigned)left);
	}
	if( loaded.pressureActive() ) {
		const RC::PressureSetup* p = loaded.pressureSetup(loaded.pressure);
		LOGI("Resume %s%s mode: supply %u exhaust %u m3/h", loaded.bypass ? "bypass " : "",
			loaded.pressure == RC::PRESS_POSITIVE ? "positive" : "negative",
			(unsigned)p->supply, (unsigned)p->exhaust);
	}
	LOGI("RC settings %s: mode=%u vol=%u id=0x%02X", ok ? "loaded" : "defaults",
		(unsigned)loaded.mode, (unsigned)loaded.volume, (unsigned)loaded.deviceId);
	LOGI("Filter used %u h %u min of %u h", (unsigned)(loaded.filterUsedMin / 60),
		(unsigned)(loaded.filterUsedMin % 60), (unsigned)loaded.filterInit * 100);
	notifyUi();
}

#if RC_DEV_TOOLS
// Development build: every control command from the UI, one line, for the
// scenario tests on the board (tools/rc_smoke.py) - same text as the simulator.
#include <cstdarg>
static void devCmd(const char* fmt, ...) {
	char buf[96];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	printf("[CMD] %s\n", buf);
}
#else
#define devCmd(...) ((void)0)
#endif

bool RcController::lockedOut(bool unlocking) const {
	return m_dto.ahuLock && !unlocking;
}

void RcController::queueTx(uint8_t cmd) {
#if RC_DEV_TOOLS
	if( cmd == TX_CTRL ) dev_timing::change();
#endif
	for( uint8_t i = 0 ; i < m_txqLen ; i++ )
		if( m_txq[i] == cmd ) return;
	if( m_txqLen < TX_CMD_COUNT ) m_txq[m_txqLen++] = cmd;
}

void RcController::dropTx(uint8_t cmd) {
	uint8_t n = 0;
	for( uint8_t i = 0 ; i < m_txqLen ; i++ )
		if( m_txq[i] != cmd ) m_txq[n++] = m_txq[i];
	m_txqLen = n;
}

void RcController::queueVspSet(bool bypass) {
	queueTx(bypass ? TX_VSP_BP_EXH : TX_VSP_EXH);
	queueTx(bypass ? TX_VSP_BP_SUP : TX_VSP_SUP);
}

void RcController::markLocalChange() {
	if( RC_CTRL_FLAG_ON_LOCAL_CHANGE ) queueTx(TX_CTRL);
	m_nvsDirty = true;
	m_lastChangeMs = millis();
	evaluateAuto();	// 자동 진입 / 해제, 전원 변경
	evaluateAi();
}

// 구 RC 2.4.5 / Table 4: 자동 모드에서 RC 가 풍량, 전열 /청정 결정
bool RcController::evaluateAuto() {
	if( !m_dto.autoActive() ) {
		m_autoValid = false;
		return false;
	}
	const RC::AutoResult r = RC::autoDecide(m_sensor.hasCo2, m_sensor.co2,
		m_sensor.hasPm, m_sensor.pm25, m_sensor.pm10);
	if( m_autoValid && r.volume == m_dto.autoVolume && r.clean == m_dto.autoClean ) return false;
	const uint32_t now = millis();
	if( m_autoValid && now - m_autoChangedMs < RC_AUTO_MIN_HOLD_MS ) return false;
	m_dto.autoVolume = r.volume;
	m_dto.autoClean = r.clean;
	m_autoValid = true;
	m_autoChangedMs = now;
	if( RC_CTRL_FLAG_ON_LOCAL_CHANGE ) queueTx(TX_CTRL);	// RC 가 바꾼 제어값
	LOGI("Auto: fan=%u %s (co2=%d pm2.5=%d pm10=%d)", (unsigned)r.volume, r.clean ? "clean" : "vent",
		m_sensor.hasCo2 ? m_sensor.co2 : -1, m_sensor.hasPm ? m_sensor.pm25 : -1,
		m_sensor.hasPm ? m_sensor.pm10 : -1);
	return true;
}

// AI 모드: 20분 후 예측값 (CO 는 현재값) 을 프로토콜에 넣어 모드 / 풍량 결정
bool RcController::evaluateAi() {
	if( !m_dto.aiMode ) {
		m_dto.aiDecided = false;
		return false;
	}
	const RC::AiForecast& f = m_aiForecast;
	RC::AiAir a;
	if( f.hasCo2 || m_sensor.hasCo2 )
		a.iCo2 = AQI::level(AQI::CO2, roundf(f.hasCo2 ? f.co2 : (float)m_sensor.co2));
	if( f.hasPm25 || m_sensor.hasPm )
		a.iPm25 = AQI::level(AQI::PM25, roundf(f.hasPm25 ? f.pm25 : (float)m_sensor.pm25));
	if( f.hasTvoc || m_sensor.hasVoc )	// ug/m3 -> mg/m3, 0.01 단위 (표)
		a.iTvoc = AQI::level(AQI::TVOC, roundf((f.hasTvoc ? f.tvoc : (float)m_sensor.tvoc) / 10.0f) / 100.0f);
	if( m_sensor.hasCo ) a.iCo = AQI::level(AQI::CO, (float)m_sensor.co);
	if( (f.hasTemp || m_sensor.hasTemp) && (m_dto.rxMask & RC::RX_D5) ) {
		a.hasTempDiff = true;
		a.tempDiff = fabsf((f.hasTemp ? f.tempC : m_sensor.tempC) - (float)m_dto.outdoorTemp);
	}
	RC::AiDecision d = RC::aiDecide(a);
	if( a.iCo2 == AQI::NONE && a.iPm25 == AQI::NONE && a.iTvoc == AQI::NONE && a.iCo <= AQI::GOOD )
		d = { RC::AI_HEAT_EXCHANGE, (uint8_t)RC_AUTO_NO_SENSOR_FAN, "no sensor" };	// 자동 모드와 같음
	// 기기 설정 > 기능 설정: 이 기기에 없는 모드는 전열환기로 (자동 모드와 같음)
	if( d.run == RC::AI_BYPASS && !rc_caps::bypass() ) d.run = RC::AI_HEAT_EXCHANGE;
	if( d.run == RC::AI_RECIRC && !rc_caps::clean() ) {
		d.run = RC::AI_HEAT_EXCHANGE;
		if( a.oCo > AQI::GOOD || a.oTvoc > AQI::GOOD || a.oCo2 > AQI::GOOD || a.oPm25 > AQI::NORMAL )
			d.volume = 0;	// 외기가 나쁨: 환기 대신 정지
	}

	const bool bypass = d.run == RC::AI_BYPASS, clean = d.run == RC::AI_RECIRC;
	if( m_dto.aiDecided && d.volume == m_dto.aiVolume && bypass == m_dto.aiBypass && clean == m_dto.aiClean )
		return false;
	const uint32_t now = millis();
	const bool co = a.iCo > AQI::GOOD;	// CO 는 기다리지 않음
	if( m_dto.aiDecided && !co && now - m_aiChangedMs < RC_AUTO_MIN_HOLD_MS ) return false;
	m_dto.aiPrevBypass = m_dto.aiDecided && m_dto.aiBypass;
	m_dto.aiPrevClean = m_dto.aiDecided && m_dto.aiClean;
	m_dto.aiVolume = d.volume;
	m_dto.aiBypass = bypass;
	m_dto.aiClean = clean;
	m_dto.aiDecided = true;
	m_aiChangedMs = now;
	if( RC_CTRL_FLAG_ON_LOCAL_CHANGE ) queueTx(TX_CTRL);
	LOGI("AI: %s fan=%u (%s; level co2=%d tvoc=%d pm2.5=%d co=%d, dT=%.1f)",
		bypass ? "bypass" : clean ? "recirculate" : "heat exchange", (unsigned)d.volume, d.why,
		(int)a.iCo2, (int)a.iTvoc, (int)a.iPm25, (int)a.iCo, a.hasTempDiff ? a.tempDiff : -1.0f);
	return true;
}

void RcController::setAiForecast(const RC::AiForecast& f) {
	bool changed;
	{
		Guard g(m_mutex);
		m_aiForecast = f;
		changed = evaluateAi();
	}
	if( changed ) notifyUi();
}

bool RcController::setPowerState(bool powerOn) {
	devCmd("ERV power %d", powerOn ? 1 : 0);
	{
		Guard g(m_mutex);
		if( lockedOut(false) ) return false;
		if( powerOn ) {
			m_dto.mode = RC::RUN;
			if( m_dto.volume == 0 ) {
				m_dto.volume = 1;
			}
		} else {
			m_dto.mode = RC::STOP;	// 풍량은 다음 가동을 위해 유지
		}
		m_resvState = RESV_NONE;
		dropTx(TX_RESV);
		markLocalChange();
	}
	notifyUi();
	return true;
}

bool RcController::setModeState(const std::string& mode) {
	devCmd("ERV mode %s", mode.c_str());
	RC::UiMode m;
	if( mode == "ventilation" ) m = RC::UI_VENTILATION;
	else if( mode == "bypass" ) m = RC::UI_BYPASS;
	else if( mode == "clean" ) m = RC::UI_CLEAN;
	else if( mode == "auto" ) m = RC::UI_AUTO;
	else if( mode == "ai" ) m = RC::UI_AI;
	else if( mode == "positive" ) m = RC::UI_POSITIVE;
	else if( mode == "negative" ) m = RC::UI_NEGATIVE;
	else if( mode == "bypass_positive" ) m = RC::UI_BP_POSITIVE;
	else if( mode == "bypass_negative" ) m = RC::UI_BP_NEGATIVE;
	else {
		LOGE("Unknown mode: %s", mode.c_str());
		return false;
	}
	{
		Guard g(m_mutex);
		if( lockedOut(false) ) return false;
		if( !m_dto.isRunning() ) {
			LOGW("Mode change ignored: power off");
			return false;
		}
		if( !rc_caps::modeAllowed(m) ) {	// 기기 설정 > 기능 설정: 이 기기에 없는 모드
			LOGW("Mode change ignored: %s not on this unit", mode.c_str());
			return false;
		}
		if( m == RC::UI_POSITIVE || m == RC::UI_NEGATIVE || m == RC::UI_BP_POSITIVE || m == RC::UI_BP_NEGATIVE ) {
			const bool pos = (m == RC::UI_POSITIVE || m == RC::UI_BP_POSITIVE);
			const RC::PressureSetup* p = m_dto.pressureSetup(pos ? RC::PRESS_POSITIVE : RC::PRESS_NEGATIVE);
			if( !p || !p->valid ) {
				LOGW("Mode change ignored: %s not set up", mode.c_str());
				return false;
			}
		}
		const bool exh = m_dto.exhaust, sup = m_dto.supply;
		m_dto.applyUiMode(m);	// 모드 비트만 변경, 풍량/전원/잠금/히터 유지
		// 취침: 전열 / 바이패스 (양압·음압 포함) 에서는 유지, 청정 / 자동 / AI 로 바꾸면 해제
		bool sleepOff = false;
		if( m_dto.night && (m == RC::UI_CLEAN || m == RC::UI_AUTO || m == RC::UI_AI) ) {
			m_dto.night = false;
			m_sleepEnded = true;
			sleepOff = true;
			LOGI("Sleep mode: off (mode %s)", mode.c_str());
		}
		if( m == RC::UI_AI ) {	// AI 선택: 먼저 전열 + 풍량 0 전송, 그 뒤 프로토콜
			m_dto.aiVolume = 0;
			m_dto.aiBypass = false;
			m_dto.aiClean = false;
			m_dto.aiDecided = true;
			m_aiChangedMs = millis();
			LOGI("AI: selected -> heat exchange fan=0");
		}
		if( (sleepOff || exh != m_dto.exhaust || sup != m_dto.supply) && RC_SEND_FUNCTION_FRAME ) queueTx(TX_FUNC);
		markLocalChange();
		syncPressureVsp(true);	// 양압/음압 표 전송, 또는 다른 모드면 원래 표로 복귀
	}
	notifyUi();
	return true;
}

bool RcController::setVolumeState(const std::string& volume) {
	devCmd("ERV fan %s", volume.c_str());
	long v = 0;
	if( !parseUint(volume, 0, RC::VOLUME_MAX, v) ) {	// 0 = 풍량 0 (대시보드 설정 + ▲ 키). UI 화면은 1~3
		LOGE("Volume out of range: %s", volume.c_str());
		return false;
	}
	{
		Guard g(m_mutex);
		if( lockedOut(false) ) return false;
		if( m_dto.autoActive() || m_dto.aiActive() || m_dto.night || m_dto.pressureActive() ) {
			LOGW("Fan change ignored: %s", m_dto.night ? "sleep" : (m_dto.pressureActive() ? "pressure" : "auto / AI"));
			return false;
		}
		m_dto.setVolume((uint8_t)v);	// 풍량만 변경, 모드 유지
		markLocalChange();
	}
	notifyUi();
	return true;
}

bool RcController::applyPressureSetup(uint8_t kind, uint8_t room, uint8_t count, bool bypassPath,
				RC::PressureSetup* out) {
	const RC::PressureSetup r = RC::pressureCompute(kind, room, count);
	if( out ) *out = r;
	if( !r.valid ) {
		LOGE("Pressure setup invalid: kind=%u room=%u", (unsigned)kind, (unsigned)room);
		return false;
	}
	bool started = false;
	{
		Guard g(m_mutex);
		if( kind == RC::PRESS_POSITIVE ) m_dto.pressPos = r;
		else m_dto.pressNeg = r;
		m_nvsDirty = true;
		m_lastChangeMs = millis();
		if( !lockedOut(false) && m_dto.isRunning() ) {
			const bool exh = m_dto.exhaust, sup = m_dto.supply;
			const bool pos = kind == RC::PRESS_POSITIVE;
			m_dto.applyUiMode(bypassPath ? (pos ? RC::UI_BP_POSITIVE : RC::UI_BP_NEGATIVE)
										: (pos ? RC::UI_POSITIVE : RC::UI_NEGATIVE));
			if( (exh != m_dto.exhaust || sup != m_dto.supply) && RC_SEND_FUNCTION_FRAME ) queueTx(TX_FUNC);
			markLocalChange();
			started = true;
		}
		syncPressureVsp(true);	// 이미 그 모드로 운전 중이면 새 설정점 전송
	}
	LOGI("Pressure setup %s: supply %u exhaust %u m3/h (%c%u%%)%s%s",
		kind == RC::PRESS_POSITIVE ? "positive" : "negative", (unsigned)r.supply, (unsigned)r.exhaust,
		kind == RC::PRESS_POSITIVE ? '+' : '-', (unsigned)r.offsetPct,
		r.capped ? " capped to rated" : "", started ? ", started" : ", saved only");
	notifyUi();
	return started;
}

void RcController::markGasWarned() {
	{
		Guard g(m_mutex);
		if( m_dto.gasWarned ) return;
		m_dto.gasWarned = true;
		m_nvsDirty = true;
		m_lastChangeMs = millis();
	}
	notifyUi();
}

// MAIN 의 VSP 표를 맞춤: 양압/음압이면 그 경로 (전열 / 바이패스) 세트에 양압/음압 표,
// 다른 세트는 원래 표 (C5, 팬 1개당 1프레임).
// force: 양압/음압 표를 다시 보냄 (진입, 설정점 변경, 부팅)
void RcController::syncPressureVsp(bool force) {
	const uint8_t want = !m_dto.pressureActive() ? SKEW_NONE : (m_dto.bypass ? SKEW_BYPASS : SKEW_HEAT);
	if( want == SKEW_NONE ) {
		m_dto.pressBoost = false;
		m_co2HighMs = 0;
		m_co2LowMs = 0;
	}
	if( want == m_vspSkew && !(force && want != SKEW_NONE) ) return;
	if( RC_SEND_C5_ON_VSP_CHANGE ) {
		// 원래 표로 되돌릴 세트 + 양압/음압 표를 보낼 세트
		const uint8_t sets[2] = { m_vspSkew, want };
		for( uint8_t set : sets ) {
			if( set == SKEW_HEAT ) queueVspSet(false);
			if( set == SKEW_BYPASS ) queueVspSet(true);
		}
	}
	if( want != m_vspSkew ) {
		static const char* names[3] = { "normal", "pressure on heat-exchange set", "pressure on bypass set" };
		m_vspSkew = want;
		m_nvsDirty = true;
		m_lastChangeMs = millis();
		LOGI("VSP table -> %s", names[want]);
	}
}

// 양압/음압 CO2 부스트: > HIGH ppm 이 HIGH_MS 계속 -> 부스트, < LOW ppm 이 LOW_MS 계속 -> 해제
bool RcController::evaluatePressureBoost() {
	if( !RC_PRESS_CO2_BOOST || !m_dto.pressureActive() || !m_sensor.hasCo2 ) {
		m_co2HighMs = 0;
		m_co2LowMs = 0;
		if( m_dto.pressBoost ) {
			m_dto.pressBoost = false;
			if( RC_CTRL_FLAG_ON_LOCAL_CHANGE ) queueTx(TX_CTRL);
			return true;
		}
		return false;
	}
	const uint32_t now = millis() | 1;	// 0 = 타이머 없음
	const int co2 = m_sensor.co2;
	if( !m_dto.pressBoost ) {
		m_co2LowMs = 0;
		if( co2 <= RC_PRESS_CO2_HIGH_PPM ) { m_co2HighMs = 0; return false; }
		if( !m_co2HighMs ) m_co2HighMs = now;
		if( now - m_co2HighMs < RC_PRESS_CO2_HIGH_MS ) return false;
		m_dto.pressBoost = true;
	} else {
		m_co2HighMs = 0;
		if( co2 >= RC_PRESS_CO2_LOW_PPM ) { m_co2LowMs = 0; return false; }
		if( !m_co2LowMs ) m_co2LowMs = now;
		if( now - m_co2LowMs < RC_PRESS_CO2_LOW_MS ) return false;
		m_dto.pressBoost = false;
	}
	m_co2HighMs = 0;
	m_co2LowMs = 0;
	if( RC_CTRL_FLAG_ON_LOCAL_CHANGE ) queueTx(TX_CTRL);	// 풍량 단계 1 <-> 2
	LOGI("Pressure CO2 boost %s (co2=%d)", m_dto.pressBoost ? "on" : "off", co2);
	return true;
}

bool RcController::setDeviceId(int id) {
	if( id < DEVICE_ID_MIN || id > DEVICE_ID_MAX ) {
		LOGE("Device ID out of range: %d", id);
		return false;
	}
	{
		Guard g(m_mutex);
		m_dto.setDeviceId((uint8_t)id);
		m_nvsDirty = true;
		m_lastChangeMs = millis();
	}
	LOGI("Device ID set: %d (0x%02X)", id, id);
	notifyUi();
	return true;
}

bool RcController::setReservationState(const std::string& reservation) {
	devCmd("ERV timer %s", reservation.c_str());
	static const std::string START = "start_reserve_";
	static const std::string STOP = "stop_reserve_";

	if( reservation == "sleep" || reservation == "cancel" ) {
		const bool sleep = (reservation == "sleep");
		{
			Guard g(m_mutex);
			if( lockedOut(false) ) return false;
			if( sleep ) {
				m_dto.night = true;	// 취침: 항상 약풍 (effectiveVolume)
				// 취침은 전열 / 바이패스 (양압·음압 포함) 에서만: 청정 / 자동 / AI 이면 전열로 바꾸고 켬
				// (그 모드로 바꾸면 취침이 꺼지는 규칙과 맞춤, 사용자 2026-12-18)
				const RC::UiMode um = m_dto.uiMode();
				if( um == RC::UI_CLEAN || um == RC::UI_AUTO || um == RC::UI_AI ) {
					m_dto.applyUiMode(RC::UI_VENTILATION);
					LOGI("Sleep mode: mode -> ventilation");
				}
			} else {
				// 취소: 예약 대기 상태를 되돌리고 취침 해제
				if( m_dto.mode == RC::START_RESERVE ) m_dto.mode = RC::STOP;
				else if( m_dto.mode == RC::STOP_RESERVE ) m_dto.mode = RC::RUN;
				m_dto.night = false;
				m_resvState = RESV_NONE;
				dropTx(TX_RESV);
			}
			if( RC_SEND_FUNCTION_FRAME ) queueTx(TX_FUNC);
			markLocalChange();
		}
		notifyUi();
		return true;
	}

	bool isStart;
	std::string minutes;
	if( reservation.compare(0, START.size(), START) == 0 ) {
		isStart = true;
		minutes = reservation.substr(START.size());
	} else if( reservation.compare(0, STOP.size(), STOP) == 0 ) {
		isStart = false;
		minutes = reservation.substr(STOP.size());
	} else {
		LOGE("Unknown reservation: %s", reservation.c_str());
		return false;
	}
	long m = 0;
	if( !parseUint(minutes, RC_RESERVE_STEP_MIN, RC_RESERVE_MAX_MIN, m) || (m % RC_RESERVE_STEP_MIN) != 0 ) {
		LOGE("Reservation time invalid: %s", reservation.c_str());
		return false;
	}

	{
		Guard g(m_mutex);
		if( lockedOut(false) ) return false;
		if( isStart ) {
			m_dto.mode = RC::START_RESERVE;
			m_dto.startMin = (uint16_t)m;
			m_resvSel = PLC::B5_RUN_RSV_TM;
		} else {
			m_dto.mode = RC::STOP_RESERVE;
			m_dto.stopMin = (uint16_t)m;
			m_resvSel = PLC::B5_STOP_RSV_TM;
		}
		armReserve((uint16_t)m);	// RC 가 정확히 m 분 후 실행 (MAIN 에는 시간 단위로 올림 전송)
		if( isStart ) m_resvFired = 3;	// 가동예약: ERV 정지, 화면은 어둡게
		// 예약 시간 프레임은 정지예약만 (가동예약은 MAIN 에 정지를 보내고 RC 가 카운트)
		if( RC_SEND_RESERVE_TIME_FRAME && !isStart ) {
			m_resvState = RC_RESERVE_TIME_AFTER_MODE ? RESV_ARMED : RESV_NONE;
			if( !RC_RESERVE_TIME_AFTER_MODE ) queueTx(TX_RESV);
		} else {
			m_resvState = RESV_NONE;
			dropTx(TX_RESV);
		}
		markLocalChange();
	}
	notifyUi();
	return true;
}

bool RcController::setVspSetting(const std::string& exhstH, const std::string& exhstM, const std::string& exhstL,
				const std::string& airSplH, const std::string& airSplM, const std::string& airSplL) {
	const std::string v[6] = { exhstH, exhstM, exhstL, airSplH, airSplM, airSplL };
	return setVsp(false, v);
}

bool RcController::setVspBypassSetting(const std::string& exhstH, const std::string& exhstM, const std::string& exhstL,
				const std::string& airSplH, const std::string& airSplM, const std::string& airSplL) {
	const std::string v[6] = { exhstH, exhstM, exhstL, airSplH, airSplM, airSplL };
	return setVsp(true, v);
}

// volts: 배기 H/M/L, 급기 H/M/L
bool RcController::setVsp(bool bypass, const std::string* volts) {
	uint8_t u[6];
	for( int i = 0 ; i < 6 ; i++ ) {
		const int level = 2 - i % 3;	// H, M, L -> 2, 1, 0
		if( !parseVsp(volts[i], u[i]) || !RC::vspInLevel(level, u[i]) ) {
			LOGE("VSP out of range for %s: %s", level == 2 ? "high" : level == 1 ? "mid" : "low", volts[i].c_str());
			return false;
		}
	}
	{
		Guard g(m_mutex);
		if( lockedOut(false) ) return false;
		uint8_t* eL = bypass ? &m_dto.vspBpExhaustL : &m_dto.vspExhaustL;
		uint8_t* eM = bypass ? &m_dto.vspBpExhaustM : &m_dto.vspExhaustM;
		uint8_t* eH = bypass ? &m_dto.vspBpExhaustH : &m_dto.vspExhaustH;
		uint8_t* sL = bypass ? &m_dto.vspBpSupplyL : &m_dto.vspSupplyL;
		uint8_t* sM = bypass ? &m_dto.vspBpSupplyM : &m_dto.vspSupplyM;
		uint8_t* sH = bypass ? &m_dto.vspBpSupplyH : &m_dto.vspSupplyH;
		if( *eH != u[0] || *eM != u[1] || *eL != u[2] ) {
			*eH = u[0]; *eM = u[1]; *eL = u[2];
			// 양압/음압 중에는 MAIN 의 그 세트에 양압/음압 표가 있음 - 원래 표는 모드 해제 때 전송
			if( RC_SEND_C5_ON_VSP_CHANGE && m_vspSkew != (bypass ? SKEW_BYPASS : SKEW_HEAT) ) queueTx(bypass ? TX_VSP_BP_EXH : TX_VSP_EXH);
		}
		if( *sH != u[3] || *sM != u[4] || *sL != u[5] ) {
			*sH = u[3]; *sM = u[4]; *sL = u[5];
			if( RC_SEND_C5_ON_VSP_CHANGE && m_vspSkew != (bypass ? SKEW_BYPASS : SKEW_HEAT) ) queueTx(bypass ? TX_VSP_BP_SUP : TX_VSP_SUP);
		}
		m_nvsDirty = true;
		m_lastChangeMs = millis();
	}
	notifyUi();
	return true;
}

bool RcController::setFilterReset() {
	{
		Guard g(m_mutex);
		if( lockedOut(false) ) return false;
		if( RC_SEND_FILTER_FRAME ) queueTx(TX_FILTER);
		m_dto.filterUsedMin = 0;
		m_filterRunMs = 0;
	}
	saveFilterMinutes(0);
	LOGI("Filter reset requested");
	notifyUi();
	return true;
}

bool RcController::setFilterInitial(int x100) {
	if( RC_FILTER_INIT_FIXED ) x100 = RC_FILTER_INIT_DEFAULT_X100;
	if( x100 < RC_FILTER_INIT_MIN || x100 > RC_FILTER_INIT_MAX ) {
		LOGE("Filter initial out of range: %d", x100);
		return false;
	}
	{
		Guard g(m_mutex);
		if( lockedOut(false) ) return false;
		m_dto.filterInit = (uint8_t)x100;
		if( RC_SEND_FILTER_FRAME ) queueTx(TX_FILTER);
		m_nvsDirty = true;
		m_lastChangeMs = millis();
		// 초기값 전송 = 필터 초기화 (MAIN 도 필터시간을 초기값으로)
		m_dto.filterUsedMin = 0;
		m_filterRunMs = 0;
	}
	saveFilterMinutes(0);
	LOGI("Filter initial set: %d (%d h), filter time reset", x100, x100 * 100);
	notifyUi();
	return true;
}

bool RcController::setFunctionState(const std::string& func, bool on) {
	devCmd("ERV %s %d", func.c_str(), on ? 1 : 0);
	{
		Guard g(m_mutex);
		const bool unlocking = (func == "lock" && !on);
		if( lockedOut(unlocking) ) return false;

		bool funcFrame = false;
		if( func == "exhaust" ) {
			m_dto.exhaust = on;
			funcFrame = true;
		} else if( func == "supply" ) {
			m_dto.supply = on;
			funcFrame = true;
		} else if( func == "sleep" || func == "night" ) {
			m_dto.night = on;
			funcFrame = true;
		} else if( func == "dust" ) {
			m_dto.dust = on;
			funcFrame = true;
		} else if( func == "heater" ) {
			m_dto.heater = on;
		} else if( func == "clean" ) {
			if( on ) {
				m_dto.applyUiMode(RC::UI_CLEAN);
				if( m_dto.night ) {	// 청정으로 바꾸면 취침 해제 (setModeState 와 같음)
					m_dto.night = false;
					m_sleepEnded = true;
					funcFrame = true;
				}
			} else if( m_dto.clean ) {
				m_dto.applyUiMode(RC::UI_VENTILATION);
			}
		} else if( func == "lock" ) {
			m_dto.ahuLock = on;
		} else {
			return false;
		}
		if( funcFrame && RC_SEND_FUNCTION_FRAME ) {
			queueTx(TX_FUNC);
		}
		m_dto.dropRcModesIfOverridden();	// 급기/배기 단독 -> 양압/음압 해제
		syncPressureVsp(false);
		markLocalChange();
	}
	notifyUi();
	return true;
}

void RcController::setDataCallback(DataCallback callback) {
	Guard g(m_mutex);
	m_callback = callback;
}

void RcController::setLocalSensors(const RC::SensorCache& sensor) {
	bool changed;
	{
		Guard g(m_mutex);
		m_sensor = sensor;
		changed = evaluateAuto();
		changed = evaluateAi() || changed;
		changed = evaluatePressureBoost() || changed;
	}
	if( changed ) {
		notifyUi();
	}
}

RcDto RcController::getState() {
	Guard g(m_mutex);
	RcDto copy = m_dto;
	if( exhibit::on() ) exhibit::fillRc(copy);
	return copy;
}

int RcController::reserveLeftMin() {
	Guard g(m_mutex);
	if( !m_resvActive ) return -1;
	const int32_t left = (int32_t)(m_resvDueMs - millis());
	return left <= 0 ? 0 : (int)((left + 59999) / 60000);	// 올림: 9:30 남음 → 10
}

int RcController::sleepLeftMin() {
	Guard g(m_mutex);
	if( !m_sleepActive ) return -1;
	const int32_t left = (int32_t)(m_sleepDueMs - millis());
	return left <= 0 ? 0 : (int)((left + 59999) / 60000);	// 올림: 8:00 에서 시작
}

// 취침모드 (RC 예약 / MAIN 의 취침 비트 어느 쪽이든): 켜지면 RC_SLEEP_MIN 분 카운트,
// 끝나면 취침 해제 (기능 프레임 + 제어 FLAG 로 MAIN 에도). 남은 분이 바뀔 때마다
// 화면 갱신. 전원이 꺼졌다 켜지면 카운트는 다시 처음부터 (취침 상태는 NVS 에 남음).
void RcController::tickSleep() {
	bool notify = false;
	{
		Guard g(m_mutex);
		if( !m_dto.night ) {
			if( m_sleepActive ) notify = true;
			m_sleepActive = false;
			m_sleepShownMin = -1;
		} else if( !m_sleepActive ) {
			m_sleepActive = true;
			m_sleepDueMs = millis() + (uint32_t)RC_SLEEP_MIN * 60000u;
			m_sleepShownMin = RC_SLEEP_MIN;
			LOGI("Sleep mode: %d min", RC_SLEEP_MIN);
			notify = true;
		} else {
			const int32_t left = (int32_t)(m_sleepDueMs - millis());
			if( left <= 0 ) {
				m_dto.night = false;
				m_sleepActive = false;
				m_sleepShownMin = -1;
				LOGI("Sleep mode: %d min done -> off", RC_SLEEP_MIN);
				m_sleepEnded = true;
				if( RC_SEND_FUNCTION_FRAME ) queueTx(TX_FUNC);
				markLocalChange();
				notify = true;
			} else {
				const int m = (int)((left + 59999) / 60000);
				if( m != m_sleepShownMin ) {
					m_sleepShownMin = m;
					notify = true;
				}
			}
		}
	}
	if( notify ) notifyUi();
}

bool RcController::takeSleepEnded() {
	Guard g(m_mutex);
	const bool e = m_sleepEnded;
	m_sleepEnded = false;
	return e;
}

int RcController::takeScreenRequest() {
	Guard g(m_mutex);
	const int f = m_resvFired;
	m_resvFired = 0;
	return f;
}

RC::SensorCache RcController::getSensors() {
	Guard g(m_mutex);
	return m_sensor;
}

void RcController::notifyUi() {
	m_refreshPending = true;	// UI 태스크가 uiTick() 에서 한 번만 처리 (중복 합침)
}

void RcController::dispatchUi() {
	RcDto copy;
	DataCallback cb;
	{
		Guard g(m_mutex);
		copy = m_dto;
		cb = m_callback;
	}
	if( exhibit::on() ) exhibit::fillRc(copy);
	if( cb ) {
		cb(copy);
	}
}

void RcController::uiTick() {
	if( exhibit::on() ) {
		if( m_linkLost ) {
			m_linkLost = false;
			{
				Guard g(m_mutex);
				m_dto.linkLost = false;
			}
			notifyUi();
		}
	} else {
		const bool lost = plc_protocol::plcMsSinceLastFrame() > RC_LINK_TIMEOUT_MS;
		if( lost != m_linkLost ) {
			m_linkLost = lost;
			{
				Guard g(m_mutex);
				m_dto.linkLost = lost;
			}
			if( lost ) {
				LOGW("MAIN link lost (> %d ms)", RC_LINK_TIMEOUT_MS);
			} else {
				LOGI("MAIN link restored");
			}
			notifyUi();
		}
	}

	if( RC_FILTER_LOCAL_COUNT ) countFilterTime();
	tickReserve();
	tickSleep();

	if( m_refreshPending.exchange(false) ) {
		dispatchUi();
	}

	bool save = false;
	uint8_t skewed = SKEW_NONE;
	RcDto copy;
	{
		Guard g(m_mutex);
		if( m_nvsDirty && millis() - m_lastChangeMs >= RC_NVS_SAVE_DELAY_MS ) {
			m_nvsDirty = false;
			copy = m_dto;
			skewed = m_vspSkew;
			save = true;
		}
	}
	if( save ) {
		saveSettings(copy, skewed);
	}
}

// ---- 가동/정지 예약 (RC 카운트) ----

namespace {
const char* kResvNs = "rc_resv";
const char* kResvKey = "left";	// 남은 분, 0 = 예약 없음
}

void RcController::armReserve(uint16_t minutes) {
	m_resvActive = true;
	m_resvStart = m_dto.mode == RC::START_RESERVE;
	m_resvMin = m_resvStart ? m_dto.startMin : m_dto.stopMin;
	m_resvDueMs = millis() + (uint32_t)minutes * 60000u;
	m_resvSavedMin = 0;	// 다음 tick 에서 저장
	LOGI("Timer armed: %s in %u min", m_dto.mode == RC::START_RESERVE ? "start" : "stop", (unsigned)minutes);
}

void RcController::saveReserveLeft(uint16_t minutes) {
	nvs_util::saveU16(kResvNs, kResvKey, minutes);
}

uint16_t RcController::loadReserveLeft() {
	uint16_t v = 0;
	return nvs_util::loadU16(kResvNs, kResvKey, &v) ? v : 0;
}

// 매 UI 루프: 예약 시간이 되면 가동 / 정지. 예약이 RC 에서 풀리면 (전원 키,
// 취소) 카운트도 끝. 남은 분이 바뀔 때마다 NVS 저장 (정전 후 이어서).
void RcController::tickReserve() {
	int save = -1;	// NVS 에 쓸 남은 분, -1 = 쓰지 않음
	bool fired = false;
	{
		Guard g(m_mutex);
		const bool reserved = m_dto.mode == (m_resvStart ? RC::START_RESERVE : RC::STOP_RESERVE);
		if( !m_resvActive || !reserved ) {
			// 끝난 예약 (handleFrame 이 끝냈거나 RC 에서 풀림): NVS 를 한 번 0 으로
			if( m_resvActive || m_resvSavedMin != 0 ) save = 0;
			m_resvActive = false;
			m_resvSavedMin = 0;
		} else if( (int32_t)(m_resvDueMs - millis()) <= 0 ) {
			m_resvActive = false;
			m_resvSavedMin = 0;
			save = 0;
			fired = true;
			if( m_resvStart ) {
				m_dto.mode = RC::RUN;
				if( m_dto.volume == 0 ) m_dto.volume = 1;
			} else {
				m_dto.mode = RC::STOP;
			}
			m_resvState = RESV_NONE;
			dropTx(TX_RESV);
			markLocalChange();
			m_resvFired = m_resvStart ? 1 : 2;
			LOGI("Timer: %s now", m_resvStart ? "start" : "stop");
		} else {
			const uint16_t mins = (uint16_t)(((int32_t)(m_resvDueMs - millis()) + 59999) / 60000);
			if( mins != m_resvSavedMin ) {
				m_resvSavedMin = mins;
				save = mins;
			}
		}
	}
	if( save >= 0 ) saveReserveLeft((uint16_t)save);
	if( fired || save > 0 ) notifyUi();	// 남은 분이 줄면 화면 카운트다운 갱신
}

// RC 자체 필터 사용시간: 앱 루프마다 경과 시간을 더하고 1분마다 반영,
// RC_FILTER_SAVE_EVERY_MIN 분마다 NVS 저장
void RcController::countFilterTime() {
	const uint32_t now = millis();
	const uint32_t dt = m_filterTickMs ? now - m_filterTickMs : 0;
	m_filterTickMs = now;

	uint32_t saveMin = 0;
	bool minuteDone = false;
	{
		Guard g(m_mutex);
		if( RC_FILTER_COUNT_RUNNING_ONLY && !m_dto.isRunning() ) return;
		m_filterRunMs += dt;
		if( m_filterRunMs < 60000 ) return;
		m_filterRunMs -= 60000;
		m_dto.filterUsedMin++;
		minuteDone = true;
		if( m_dto.filterUsedMin % RC_FILTER_SAVE_EVERY_MIN == 0 ) saveMin = m_dto.filterUsedMin;
	}
	if( saveMin ) saveFilterMinutes(saveMin);
	if( minuteDone ) notifyUi();
}

void RcController::saveFilterMinutes(uint32_t minutes) {
	nvs_util::saveU32(NVS_NAMESPACE, "filt_min", minutes);
}

uint32_t RcController::loadFilterMinutes() {
	uint32_t minutes = 0;
	nvs_util::loadU32(NVS_NAMESPACE, "filt_min", &minutes);
	return minutes;
}

#if RC_DEV_TOOLS
// 개발용 빌드 전용 시험 (2026-12-17): 통신이 나쁠 때 체크섬(단순 합)을 우연히
// 통과한 깨진 D5 (예: "D5 FF 30 00 FC 00" = 외기 235 C, 예비 비트까지 켜진
// 에러 FC -> 가짜 FAN ERR) 를 막는다.
//  - 예비 에러 비트 (0x10 / 0x08) 가 켜졌거나, 외기 -20~80 C / CO2 범위 밖이면 버림
//  - 에러 바이트는 같은 값이 두 번 연속 와야 바뀜 (그 전까지는 이전 값 유지)
// false = 버림. buf 에 반영할 프레임.
static bool devCheckD5(const uint8_t in[6], uint8_t curErr, uint8_t buf[6]) {
	static uint8_t s_errCand = 0;
	static bool s_haveCand = false;
	memcpy(buf, in, PLC::FRAME_LEN);
	const char* why = nullptr;
	if( in[4] & (PLC::RESV_ALARM | PLC::RESV_ERR) ) why = "reserved error bits";
	else if( in[1] > 100 ) why = "outdoor temp above 80 C";
	else if( in[2] > 50 || in[3] > 99 ) why = "CO2 out of range";
	if( why ) {
		printf("[PLC] D5 dropped (%s): %s\n", why, PlcService::toHex(in, PLC::FRAME_LEN).c_str());
		return false;
	}
	if( in[4] == curErr ) {
		s_haveCand = false;
	} else if( s_haveCand && s_errCand == in[4] ) {
		printf("[PLC] D5 error byte %02X -> %02X (seen twice)\n", curErr, in[4]);
		s_haveCand = false;
	} else {
		s_errCand = in[4];
		s_haveCand = true;
		buf[4] = curErr;  // the old error byte until the new one comes again
		printf("[PLC] D5 error byte %02X held until seen twice\n", in[4]);
	}
	return true;
}
#endif

void RcController::handleFrame(const uint8_t frame[6]) {
	// "XX RX:" is printed by plc_protocol after the reply (no console output before the B5).
#if RC_DEV_TOOLS
	uint8_t checked[PLC::FRAME_LEN];
	if( frame[0] == PLC::D5 ) {
		uint8_t curErr;
		{
			Guard g(m_mutex);
			curErr = m_dto.errCode;
		}
		if( !devCheckD5(frame, curErr, checked) ) return;
		frame = checked;
	}
#endif

	bool changed = false;
	bool filterReset = false;
	{
		Guard g(m_mutex);
		switch( frame[0] ) {
			case PLC::D5:
			case PLC::E5:
				// E5 모드 5 = 필터 시간 리셋 (MAIN 에서 리셋): RC 자체 카운트도 0
				if( frame[0] == PLC::E5 && frame[1] != PLC::NO_CHANGE &&
					((frame[1] & PLC::MODE_MASK_E5) >> 4) == 5 ) {
					m_dto.filterUsedMin = 0;
					m_filterRunMs = 0;
					filterReset = true;
				}
				changed = m_dto.structConverter(PlcService::fromBytes<PLC::d5e5b5>(frame));
				// RC 예약 카운트 중: 예약은 RC 가 관리. MAIN 이 보고하는 모드 / 시간(시간
				// 단위)이 예약을 덮지 않게 함. (OK 직후 MAIN 은 아직 이전 상태 RUN 을
				// 보고하므로, 그걸로 가동예약을 끝내면 예약이 바로 사라짐.)
				if( m_resvActive ) {
					m_dto.mode = m_resvStart ? RC::START_RESERVE : RC::STOP_RESERVE;
					if( m_resvStart ) m_dto.startMin = m_resvMin;
					else m_dto.stopMin = m_resvMin;
				}
				break;
			case PLC::D6:
				changed = m_dto.structConverter(PlcService::fromBytes<PLC::d6b6>(frame));
				break;
			case PLC::D7:
			case PLC::E7:
				changed = m_dto.structConverter(PlcService::fromBytes<PLC::d7e7b7>(frame));
				break;
			case PLC::D8:
				changed = m_dto.structConverter(PlcService::fromBytes<PLC::d8>(frame));
				break;
			case PLC::D9:
				changed = m_dto.structConverter(PlcService::fromBytes<PLC::d9>(frame));
				break;
			case PLC::A6:
				// 양압/음압 표를 보낸 동안 MAIN 이 되돌려 주는 그 세트의 VSP 는 무시 (원래 표 보존)
				if( RC_PRESS_IGNORE_A6_WHILE_SKEWED &&
					((m_vspSkew == SKEW_HEAT &&
					  (frame[1] == PLC::VSP_EXHAUST_HEAT_EXCH || frame[1] == PLC::VSP_SUPPLY_HEAT_EXCH)) ||
					 (m_vspSkew == SKEW_BYPASS &&
					  (frame[1] == PLC::VSP_EXHAUST_BYPASS || frame[1] == PLC::VSP_SUPPLY_BYPASS))) ) {
					m_dto.rxMask |= RC::RX_A6;
					return;
				}
				changed = m_dto.structConverter(PlcService::fromBytes<PLC::a6>(frame));
				break;
			default:
				return;
		}
		if( changed ) {
			m_nvsDirty = true;
			m_lastChangeMs = millis();
			evaluateAi();
			evaluateAuto();	// MAIN 이 자동 진입/해제했을 수 있음
			syncPressureVsp(false);	// MAIN 이 모드를 바꿔 양압/음압이 해제됐을 수 있음
		}
	}
	if( filterReset ) {
		saveFilterMinutes(0);
		LOGI("Filter time reset by MAIN (E5 mode 5)");
	}
	notifyUi();
}

bool RcController::buildReply(uint8_t header, uint8_t out[6]) {
	Guard g(m_mutex);

	// 사용자 명령 로그: "C5 TX: C5 01 2C 50 5C xx (queue 1 more)"
	auto logCmd = [&]() {
		LOGI("%02X TX: %s (queue %u more)", out[0], PlcService::toHex(out, PLC::FRAME_LEN).c_str(),
			(unsigned)m_txqLen);
	};

	// B5 일반 응답 + 예약 모드가 실리면 시간 프레임 준비
	auto normalB5 = [&](bool ctrl) {
		PLC::d5e5b5 packet = m_dto.makeB5(ctrl);
		// 가동예약 카운트 중: MAIN 은 가동예약 모드에서도 계속 돌기 때문에 정지로 보냄.
		// 예약은 RC 가 세고, 시간이 되면 RUN 을 보냄. 화면은 가동예약 그대로.
		if( m_resvActive && m_resvStart ) packet.data2 = RC::STOP;
		if( m_resvState == RESV_ARMED &&
			(packet.data2 == PLC::B5_RUN_RSV || packet.data2 == PLC::B5_STOP_RSV) ) {
			m_resvState = RESV_NONE;
			queueTx(TX_RESV);	// 모드 B5 다음에 시간 프레임
		}
		PlcService::toBytes(packet, out);
	};

	switch( header ) {
		case PLC::D5: {
			// 사용자 명령이 있으면 그것부터, 한 번에 하나씩 사용자가 한 순서대로
			if( m_txqLen ) {
				const uint8_t cmd = m_txq[0];
				dropTx(cmd);
				switch( cmd ) {
					case TX_VSP_EXH:
					case TX_VSP_SUP:
					case TX_VSP_BP_EXH:
					case TX_VSP_BP_SUP: {
						const bool bp = cmd >= TX_VSP_BP_EXH;
						const bool supply = cmd == TX_VSP_SUP || cmd == TX_VSP_BP_SUP;
						uint8_t l, m, h;
						if( bp ) {
							l = supply ? m_dto.vspBpSupplyL : m_dto.vspBpExhaustL;
							m = supply ? m_dto.vspBpSupplyM : m_dto.vspBpExhaustM;
							h = supply ? m_dto.vspBpSupplyH : m_dto.vspBpExhaustH;
						} else {
							l = supply ? m_dto.vspSupplyL : m_dto.vspExhaustL;
							m = supply ? m_dto.vspSupplyM : m_dto.vspExhaustM;
							h = supply ? m_dto.vspSupplyH : m_dto.vspExhaustH;
						}
						// 양압/음압: 그 세트에는 설정점 표 (약 = 설정점, 중/강 = 부스트)
						if( m_vspSkew == (bp ? SKEW_BYPASS : SKEW_HEAT) ) m_dto.pressureVspTable(supply, l, m, h);
						const uint8_t sel = bp ? (supply ? PLC::C5_VSP_SUPPLY_BYPASS : PLC::C5_VSP_EXHAUST_BYPASS)
											   : (supply ? PLC::C5_VSP_SUPPLY_HEAT_EXCH : PLC::C5_VSP_EXHAUST_HEAT_EXCH);
						PlcService::toBytes(PlcService::makeC5(sel, l, m, h), out);
						break;
					}
					case TX_RESV: {
						const uint16_t minutes = (m_resvSel == PLC::B5_RUN_RSV_TM) ? m_dto.startMin : m_dto.stopMin;
						PlcService::toBytes(PlcService::makeB5Time(m_dto, m_resvSel, minutes,
							RC_RESERVE_TIME_CTRL_FLAG), out);
						break;
					}
					case TX_FILTER:
						PlcService::toBytes(PlcService::makeB5Filter(m_dto, true), out);
						break;
					case TX_FUNC:
						PlcService::toBytes(PlcService::makeB5Function(m_dto, RC_FUNCTION_FRAME_CTRL_FLAG), out);
						break;
					default:	// TX_CTRL
						normalB5(true);
						break;
				}
				logCmd();
				return true;
			}
			normalB5(false);
			return true;
		}
		case PLC::E5: {
			// E5 반영 후 상태 -> 새 상태를 보고 (제어 FLAG 가 맨 앞이면 같이)
			const bool ctrl = RC_CTRL_FLAG_IN_E5_REPLY && m_txqLen && m_txq[0] == TX_CTRL;
			if( ctrl ) dropTx(TX_CTRL);
			normalB5(ctrl);
			if( ctrl ) logCmd();
			return true;
		}
		case PLC::D6:
			if( !RC_REPLY_TO_D6 ) return false;
			if( RC_D6_REPLY_HEADER == PLC::B8 ) {
				PlcService::toBytes(PlcService::makeB8(m_sensor), out);
			} else {
				PlcService::toBytes(PlcService::makeB6(m_sensor), out);
			}
			return true;
		case PLC::D7:
		case PLC::E7:
			if( !RC_REPLY_TO_D7 ) return false;
			PlcService::toBytes(PlcService::makeB7(m_dto, m_sensor), out);
			return true;
		default:
			return false;	// D8, D9, A6: 응답 없음
	}
}

void RcController::saveSettings(const RcDto& dto, uint8_t vspSkew) {
	SettingsBlob blob;
	memset(&blob, 0, sizeof(blob));	// padding too: the blob is compared byte for byte below
	blob.version = NVS_VERSION;
	blob.mode = dto.mode;
	blob.volume = dto.volume;
	blob.flags = (uint8_t)(
		(dto.bypass    ? FB_BYPASS  : 0) |
		(dto.heater    ? FB_HEATER  : 0) |
		(dto.clean     ? FB_CLEAN   : 0) |
		(dto.autoDrive ? FB_AUTO    : 0) |
		(dto.ahuLock   ? FB_LOCK    : 0) |
		(dto.exhaust   ? FB_EXHAUST : 0) |
		(dto.supply    ? FB_SUPPLY  : 0) |
		(dto.night     ? FB_NIGHT   : 0));
	blob.flags2 = (uint8_t)((dto.dust ? FB2_DUST : 0) | (dto.aiMode ? FB2_AI : 0) |
		(dto.pressure == RC::PRESS_POSITIVE ? FB2_POSITIVE : 0) |
		(dto.pressure == RC::PRESS_NEGATIVE ? FB2_NEGATIVE : 0) |
		(vspSkew == SKEW_HEAT ? FB2_VSP_SKEWED : 0) |
		(vspSkew == SKEW_BYPASS ? FB2_VSP_SKEWED_BP : 0));
	PressBlob press = {};
	press.version = NVS_PRESS_VERSION;
	press.gasWarned = dto.gasWarned;
	packSetup(dto.pressPos, press.pos);
	packSetup(dto.pressNeg, press.neg);
	blob.deviceId = dto.deviceId;
	blob.startMinLo = (uint8_t)(dto.startMin & 0xFF);
	blob.startMinHi = (uint8_t)(dto.startMin >> 8);
	blob.stopMinLo = (uint8_t)(dto.stopMin & 0xFF);
	blob.stopMinHi = (uint8_t)(dto.stopMin >> 8);
	blob.filterInit = dto.filterInit;
	blob.vsp[0] = dto.vspExhaustL;
	blob.vsp[1] = dto.vspExhaustM;
	blob.vsp[2] = dto.vspExhaustH;
	blob.vsp[3] = dto.vspSupplyL;
	blob.vsp[4] = dto.vspSupplyM;
	blob.vsp[5] = dto.vspSupplyH;
	blob.vsp[6] = dto.vspBpExhaustL;
	blob.vsp[7] = dto.vspBpExhaustM;
	blob.vsp[8] = dto.vspBpExhaustH;
	blob.vsp[9] = dto.vspBpSupplyL;
	blob.vsp[10] = dto.vspBpSupplyM;
	blob.vsp[11] = dto.vspBpSupplyH;

	nvs_handle_t h;
	if( nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK ) {
		LOGW("NVS open failed");
		return;
	}
	// Same bytes already stored (e.g. the ERV re-sending its VSP table at boot):
	// no write, no flash wear (user 2026-12-22).
	{
		SettingsBlob oldBlob;
		PressBlob oldPress;
		size_t n1 = sizeof(oldBlob), n2 = sizeof(oldPress);
		if( nvs_get_blob(h, NVS_KEY, &oldBlob, &n1) == ESP_OK && n1 == sizeof(blob) &&
			nvs_get_blob(h, NVS_PRESS_KEY, &oldPress, &n2) == ESP_OK && n2 == sizeof(press) &&
			memcmp(&oldBlob, &blob, sizeof(blob)) == 0 && memcmp(&oldPress, &press, sizeof(press)) == 0 ) {
			nvs_close(h);
			LOGI("RC settings unchanged: not written");
			return;
		}
	}
	esp_err_t err = nvs_set_blob(h, NVS_KEY, &blob, sizeof(blob));
	if( err == ESP_OK ) {
		err = nvs_set_blob(h, NVS_PRESS_KEY, &press, sizeof(press));
	}
	if( err == ESP_OK ) {
		err = nvs_commit(h);
	}
	nvs_close(h);
	LOGI("RC settings saved: %s", err == ESP_OK ? "ok" : esp_err_to_name(err));
}

bool RcController::loadSettings(RcDto& dto, uint8_t& vspSkew) {
	nvs_handle_t h;
	if( nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK ) {
		return false;
	}
	SettingsBlob blob;
	size_t len = sizeof(blob);
	const esp_err_t err = nvs_get_blob(h, NVS_KEY, &blob, &len);
	PressBlob press = {};
	size_t plen = sizeof(press);
	const bool pressOk = nvs_get_blob(h, NVS_PRESS_KEY, &press, &plen) == ESP_OK &&
		plen == sizeof(press) && press.version == NVS_PRESS_VERSION;
	nvs_close(h);
	if( err != ESP_OK || len != sizeof(blob) || blob.version != NVS_VERSION ) {
		return false;
	}
	const uint16_t startMin = (uint16_t)(blob.startMinLo | (blob.startMinHi << 8));
	const uint16_t stopMin = (uint16_t)(blob.stopMinLo | (blob.stopMinHi << 8));
	if( blob.mode > RC::STOP_RESERVE || blob.volume > RC::VOLUME_MAX ||
		startMin > RC_RESERVE_MAX_MIN || stopMin > RC_RESERVE_MAX_MIN ||
		blob.filterInit < RC_FILTER_INIT_MIN || blob.filterInit > RC_FILTER_INIT_MAX ||
		blob.deviceId > DEVICE_ID_MAX ) {
		return false;
	}
	for( int i = 0 ; i < 12 ; i++ ) {
		if( !vspValid(blob.vsp[i]) ) return false;
	}

	dto.mode = blob.mode;
	dto.volume = blob.volume;
	dto.bypass = blob.flags & FB_BYPASS;
	dto.heater = blob.flags & FB_HEATER;
	dto.clean = blob.flags & FB_CLEAN;
	dto.autoDrive = blob.flags & FB_AUTO;
	dto.ahuLock = blob.flags & FB_LOCK;
	dto.exhaust = blob.flags & FB_EXHAUST;
	dto.supply = blob.flags & FB_SUPPLY;
	dto.night = blob.flags & FB_NIGHT;
	dto.dust = blob.flags2 & FB2_DUST;
	dto.aiMode = blob.flags2 & FB2_AI;
	if( pressOk ) {
		dto.pressPos = unpackSetup(press.pos, RC::PRESS_POSITIVE);
		dto.pressNeg = unpackSetup(press.neg, RC::PRESS_NEGATIVE);
		dto.gasWarned = press.gasWarned != 0;
	}
	dto.pressure = (blob.flags2 & FB2_POSITIVE) ? RC::PRESS_POSITIVE :
		((blob.flags2 & FB2_NEGATIVE) ? RC::PRESS_NEGATIVE : RC::PRESS_NONE);
	vspSkew = (blob.flags2 & FB2_VSP_SKEWED) ? SKEW_HEAT :
		((blob.flags2 & FB2_VSP_SKEWED_BP) ? SKEW_BYPASS : SKEW_NONE);
	dto.deviceId = blob.deviceId;
	dto.startMin = startMin;
	dto.stopMin = stopMin;
	dto.filterInit = RC_FILTER_INIT_FIXED ? RC_FILTER_INIT_DEFAULT_X100 : blob.filterInit;
	dto.vspExhaustL = blob.vsp[0];
	dto.vspExhaustM = blob.vsp[1];
	dto.vspExhaustH = blob.vsp[2];
	dto.vspSupplyL = blob.vsp[3];
	dto.vspSupplyM = blob.vsp[4];
	dto.vspSupplyH = blob.vsp[5];
	dto.vspBpExhaustL = blob.vsp[6];
	dto.vspBpExhaustM = blob.vsp[7];
	dto.vspBpExhaustH = blob.vsp[8];
	dto.vspBpSupplyL = blob.vsp[9];
	dto.vspBpSupplyM = blob.vsp[10];
	dto.vspBpSupplyH = blob.vsp[11];
	return true;
}

void onPlcFrame(const uint8_t frame[6]) {
	RcController::instance().handleFrame(frame);
}

bool onPlcReplyDue(uint8_t header, uint8_t out[6]) {
	return RcController::instance().buildReply(header, out);
}

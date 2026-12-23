#include "AiLog.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

#include "driver/uart.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "aim/AcController.h"
#include "dev/screen_shot.h"
#if RC_DEV_TOOLS
#include "dev/vec_bench.h"
#include "io/backlight.h"
#include "io/plc_protocol.h"
#include "io/touch_buttons.h"
#endif

namespace ai_log {

namespace {

using ai_predict::SENSOR_COUNT;

constexpr uint16_t kMagic = 0xA101;	// 기록 형식 버전 1
constexpr uint32_t kEmpty = 0xFFFFFFFFu;
constexpr int kSector = 4096;
constexpr int kPerSector = kSector / 64;
constexpr int16_t kNone = INT16_MIN;	// 값 없음

// 센서별 저장 배율 (int16): CO2 ppm, PM2.5 / PM10 0.1 ug/m3, TVOC ug/m3, 온도 / 습도 0.01
const float kScale[SENSOR_COUNT] = { 1.0f, 10.0f, 10.0f, 1.0f, 100.0f, 100.0f };
const int kDecimals[SENSOR_COUNT] = { 0, 1, 1, 0, 2, 2 };
const char* const kName[SENSOR_COUNT] = { "co2", "pm25", "pm10", "tvoc_ugm3", "temp", "rh" };

struct __attribute__((packed)) Rec {
	uint32_t seq;			// 1 부터 증가, kEmpty = 빈 칸
	uint32_t upMin : 24;	// 부팅 후 분
	uint32_t ac : 8;		// 에어컨 상태 (kAc 순서). 0 = 기록 없음 (2026-12-17 이전 기록)
	uint8_t yy, mo, dd, hh, mi;	// 시계 (state bit5 일 때만)
	uint8_t state;			// bit0-1 운전 (0 정지, 1 전열, 2 바이패스, 3 청정), bit2-3 풍량, bit4 AI 모드, bit5 시계
	uint16_t magic;
	int16_t v[SENSOR_COUNT][4];	// 화면 예측, 모델 예측, "변화 없음", 실제
};
static_assert(sizeof(Rec) == 64, "64-byte record");

const esp_partition_t* s_part = nullptr;
int s_count = 0;			// 영역의 기록 칸 수
int s_next = 0;				// 다음 쓸 칸
uint32_t s_seq = 1;			// 다음 기록 번호
SemaphoreHandle_t s_mutex = nullptr;

bool valid(const Rec& r) { return r.magic == kMagic && r.seq != kEmpty && r.seq != 0; }

bool readRec(int i, Rec& r) {
	return esp_partition_read(s_part, (size_t)i * sizeof(Rec), &r, sizeof(Rec)) == ESP_OK;
}

// 에어컨이 실제로 알려 온 상태 (보내는 중인 값 아님). none = 연동 안 됨
const char* const kAc[] = { "", "none", "off", "auto", "cool", "dry", "fan", "heat" };
constexpr uint32_t kAcCount = sizeof(kAc) / sizeof(kAc[0]);

uint32_t acNow() {
	const aim::AcState a = AcController::instance().snapshot();
	if( !a.controllable() ) return 1;
	if( a.reg[aim::R_POWER] == 0 ) return 2;
	const uint32_t mode = a.reg[aim::R_MODE];	// aim::Mode: Auto, Cool, Dry, Fan, Heat
	return mode <= 4 ? 3 + mode : 0;
}

int16_t pack(float v, int i) {
	if( !std::isfinite(v) ) return kNone;
	const float s = roundf(v * kScale[i]);
	if( s > 32767.0f ) return 32767;
	if( s < -32767.0f ) return -32767;
	return (int16_t)s;
}

// 섹터 첫 기록으로 가장 최근 섹터를 찾고, 그 안에서 마지막 기록 다음 칸
void findHead() {
	const int sectors = s_count / kPerSector;
	int best = -1;
	uint32_t bestSeq = 0;
	Rec r;
	for( int s = 0 ; s < sectors ; s++ ) {
		if( !readRec(s * kPerSector, r) || !valid(r) ) continue;
		if( r.seq > bestSeq ) {
			bestSeq = r.seq;
			best = s;
		}
	}
	if( best < 0 ) {
		s_next = 0;
		s_seq = 1;
		return;
	}
	int last = 0;
	uint32_t lastSeq = bestSeq;
	for( int k = 1 ; k < kPerSector ; k++ ) {
		if( !readRec(best * kPerSector + k, r) || !valid(r) || r.seq != lastSeq + 1 ) break;
		last = k;
		lastSeq = r.seq;
	}
	s_next = (best * kPerSector + last + 1) % s_count;
	s_seq = lastSeq + 1;
}

void printHeader() {
	printf("AILOG,seq,time,uptime_min,ai_mode,run,fan");
	for( int i = 0 ; i < SENSOR_COUNT ; i++ )
		printf(",%s_pred,%s_model,%s_nochange,%s_real", kName[i], kName[i], kName[i], kName[i]);
	printf(",ac");	// 맨 뒤: 앞 칸의 순서는 그대로 (PC 도구)
	printf("\n");
}

void printRec(const Rec& r) {
	static const char* const kRun[4] = { "off", "vent", "bypass", "clean" };
	char t[32] = "";
	if( r.state & 0x20 )
		snprintf(t, sizeof(t), "20%02u-%02u-%02u %02u:%02u", r.yy, r.mo, r.dd, r.hh, r.mi);
	printf("AILOG,%lu,%s,%lu,%d,%s,%d", (unsigned long)r.seq, t, (unsigned long)r.upMin, (r.state >> 4) & 1,
		   kRun[r.state & 3], (r.state >> 2) & 3);
	for( int i = 0 ; i < SENSOR_COUNT ; i++ ) {
		for( int k = 0 ; k < 4 ; k++ ) {
			if( r.v[i][k] == kNone ) printf(",");
			else printf(",%.*f", kDecimals[i], r.v[i][k] / kScale[i]);
		}
	}
	printf(",%s", r.ac < kAcCount ? kAc[r.ac] : "");
	printf("\n");
}

// 오래된 것부터. fromSeq 이상만 (0 = 전체). 반환: 출력 개수
int dump(uint32_t fromSeq) {
	const int sectors = s_count / kPerSector;
	const int headSector = s_next / kPerSector;
	const uint32_t endSeq = s_seq;	// 출력 중 새 기록은 제외
	int n = 0;
	static Rec rec[kPerSector];	// 4 KB: 콘솔 태스크 스택 밖
	printHeader();
	for( int k = 1 ; k <= sectors ; k++ ) {
		const int s = (headSector + k) % sectors;
		if( esp_partition_read(s_part, (size_t)s * kSector, rec, sizeof(rec)) != ESP_OK ) continue;
		for( int j = 0 ; j < kPerSector ; j++ ) {
			const Rec& r = rec[j];
			if( !valid(r) || r.seq < fromSeq || r.seq >= endSeq ) continue;
			printRec(r);
			n++;
			if( (n & 15) == 0 ) vTaskDelay(1);	// 다른 태스크 / 워치독
		}
	}
	return n;
}

int countValid() {
	int n = 0;
	static Rec rec[kPerSector];	// 4 KB: 콘솔 태스크 스택 밖
	for( int s = 0 ; s < s_count / kPerSector ; s++ ) {
		if( esp_partition_read(s_part, (size_t)s * kSector, rec, sizeof(rec)) != ESP_OK ) continue;
		for( int j = 0 ; j < kPerSector ; j++ )
			if( valid(rec[j]) && rec[j].seq < s_seq ) n++;
	}
	return n;
}

void command(char* line) {
	char* arg = line + 5;	// "ailog"
	while( *arg == ' ' ) arg++;
	if( !s_part ) {
		printf("[AILOG] no \"ailog\" partition (flash the new partition table)\n");
		return;
	}
	if( !*arg ) {
		printf("[AILOG] dump start\n");
		printf("[AILOG] dump end: %d records\n", dump(0));
	} else if( !strcmp(arg, "info") ) {
		printf("[AILOG] %d records stored, capacity %d (1 per minute = %d days), next seq %lu\n", countValid(),
			   s_count - kPerSector, (s_count - kPerSector) / 1440, (unsigned long)s_seq);
	} else if( !strcmp(arg, "clear") ) {
		printf("[AILOG] erasing %u KB ...\n", (unsigned)(s_part->size / 1024));
		xSemaphoreTake(s_mutex, portMAX_DELAY);
		const esp_err_t e = esp_partition_erase_range(s_part, 0, s_part->size);
		s_next = 0;
		s_seq = 1;
		xSemaphoreGive(s_mutex);
		printf("[AILOG] clear %s\n", e == ESP_OK ? "done" : "FAILED");
	} else {
		const long n = strtol(arg, nullptr, 10);
		if( n <= 0 ) {
			printf("[AILOG] commands: ailog | ailog N | ailog info | ailog clear\n");
			return;
		}
		const uint32_t from = (uint32_t)n >= s_seq ? 0 : s_seq - (uint32_t)n;
		printf("[AILOG] dump start\n");
		printf("[AILOG] dump end: %d records\n", dump(from));
	}
}

#if RC_DEV_TOOLS  // 시험 명령: 개발용 빌드에만 (dev/dev_tools.h)
// "aim off" / "aim auto": 삼성 연동 끄기 / 자동, PLC health 비교 시험용.
// 부팅하면 다시 AUTO (AcController::loadCfg 가 AUTO 로 고정).
void aimCommand(const char* line) {
	AcController& ac = AcController::instance();
	if( !strcmp(line, "aim off") ) ac.setLinkMode(AcController::LinkMode::Off);
	else if( !strcmp(line, "aim auto") ) ac.setLinkMode(AcController::LinkMode::Auto);
	else printf("[AIM] console: \"aim off\" or \"aim auto\" (now %s, back to AUTO at boot)\n",
				AcController::linkModeName(ac.linkMode()));
}

// "bl" / "bl N" / "bl freq HZ" / "bl dim" / "bl full" / "bl reset":
// 백라이트 깜빡임 시험용 (재부팅하면 기본값 복귀).
void blCommand(const char* line) {
	const char* arg = line + 2;
	while( *arg == ' ' ) arg++;
	if( !*arg ) {
		printf("[BL] on=%d dim=%d level=%u%% duty=%u/255 freq=%luHz  "
			   "(cmd: bl 0..100 | bl freq 50..25000 | bl dim | bl full | bl reset)\n",
			   backlight::isOn(), backlight::isDim(), backlight::brightness(),
			   backlight::currentDuty(), (unsigned long)backlight::freqHz());
		return;
	}
	if( !strcmp(arg, "dim") ) {
		backlight::setDim(true);
	} else if( !strcmp(arg, "full") ) {
		backlight::setDim(false);
	} else if( !strcmp(arg, "reset") ) {
		backlight::setFreq(200);
		backlight::setBrightness(BL_LEVEL_PCT);
		backlight::setDim(false);
	} else if( !strncmp(arg, "freq", 4) && (arg[4] == ' ' || arg[4] == 0) ) {
		const char* farg = arg + 4;
		while( *farg == ' ' ) farg++;
		char* end = nullptr;
		const long hz = strtol(farg, &end, 10);
		if( end == farg || *end != 0 || hz < 50 || hz > 25000 || !backlight::setFreq((uint32_t)hz) ) {
			printf("[BL] invalid freq (use 50..25000 Hz)\n");
			return;
		}
	} else {
		char* end = nullptr;
		const long pct = strtol(arg, &end, 10);
		if( end == arg || *end != 0 || pct < 0 || pct > 100 ) {
			printf("[BL] usage: bl | bl 0..100 | bl freq 50..25000 | bl dim | bl full | bl reset\n");
			return;
		}
		backlight::setBrightness((uint8_t)pct);
	}
	printf("[BL] -> on=%d dim=%d level=%u%% duty=%u/255 freq=%luHz\n",
		   backlight::isOn(), backlight::isDim(), backlight::brightness(),
		   backlight::currentDuty(), (unsigned long)backlight::freqHz());
}

// "key <btn>" / "key hold <btn> <ms>" / "key combo <btn1> <btn2> [ms]":
// 물리 터치 버튼 가상 입력 (자동화/에이전트 디버깅용, 개발 빌드 전용).
bool parseKeyBtn(const char* s, uint8_t* bitOut) {
	using touch::Button;
	Button b;
	if( !strcmp(s, "back") || !strcmp(s, "esc") ) b = Button::Back;
	else if( !strcmp(s, "ok") || !strcmp(s, "enter") ) b = Button::Ok;
	else if( !strcmp(s, "right") || !strcmp(s, "r") ) b = Button::Right;
	else if( !strcmp(s, "down") || !strcmp(s, "d") ) b = Button::Down;
	else if( !strcmp(s, "up") || !strcmp(s, "u") ) b = Button::Up;
	else if( !strcmp(s, "left") || !strcmp(s, "l") ) b = Button::Left;
	else if( !strcmp(s, "set") || !strcmp(s, "setting") ) b = Button::Setting;
	else if( !strcmp(s, "power") || !strcmp(s, "pwr") ) b = Button::Power;
	else return false;
	*bitOut = (uint8_t)(1u << static_cast<uint8_t>(b));
	return true;
}

void keyCommand(const char* line) {
	char a[16] = {}, b[16] = {}, c[16] = {}, d[16] = {};
	const int n = sscanf(line + 3, "%15s %15s %15s %15s", a, b, c, d);
	uint8_t b1 = 0, b2 = 0;
	if( n == 1 && parseKeyBtn(a, &b1) ) {
		touch::injectMask(b1, 80);
		printf("[KEY-SIM] tap %s\n", a);
	} else if( n == 3 && !strcmp(a, "hold") && parseKeyBtn(b, &b1) ) {
		const long ms = strtol(c, nullptr, 10);
		if( ms < 40 || ms > 10000 ) {
			printf("[KEY-SIM] invalid hold ms (40..10000)\n");
			return;
		}
		touch::injectMask(b1, (uint32_t)ms);
		printf("[KEY-SIM] hold %s %ldms\n", b, ms);
	} else if( (n == 3 || n == 4) && !strcmp(a, "combo") && parseKeyBtn(b, &b1) && parseKeyBtn(c, &b2) ) {
		const long ms = n == 4 ? strtol(d, nullptr, 10) : 3100;
		if( ms < 40 || ms > 10000 ) {
			printf("[KEY-SIM] invalid combo ms (40..10000)\n");
			return;
		}
		touch::injectMask((uint8_t)(b1 | b2), (uint32_t)ms);
		printf("[KEY-SIM] combo %s+%s %ldms\n", b, c, ms);
	} else {
		printf("[KEY-SIM] usage: key <power|set|left|up|down|right|ok|back> | key hold <btn> <ms> | key combo <b1> <b2> [ms]\n");
	}
}
#endif  // RC_DEV_TOOLS

// 시리얼 콘솔 (UART0) 한 줄씩. 로그 출력 (printf) 은 그대로.
void consoleTask(void*) {
	char line[48];
	int len = 0;
	for( ;; ) {
		uint8_t ch;
		if( uart_read_bytes(UART_NUM_0, &ch, 1, portMAX_DELAY) != 1 ) continue;
		if( ch == '\r' || ch == '\n' ) {
			line[len] = 0;
			if( !strncmp(line, "ailog", 5) ) command(line);
#if RC_DEV_TOOLS
			else if( !strncmp(line, "shot", 4) && (line[4] == 0 || line[4] == ' ') ) screen_shot::command(line + 4);
			else if( !strcmp(line, "ai table") ) ai_predict::printRule();
			else if( !strncmp(line, "aim", 3) ) aimCommand(line);
			else if( !strcmp(line, "plctime") ) plc_protocol::startTimingLog();  // PLC timing, AIM off, 50 cycles
			else if( !strncmp(line, "plcraw", 6) )  // every PLC burst as hex + gaps: "plcraw", "plcraw on", "plcraw off"
				plc_protocol::setBurstLog(strstr(line, "off") ? false : (strstr(line, "on") ? true : !plc_protocol::burstLog()));
			else if( !strncmp(line, "bl", 2) && (line[2] == 0 || line[2] == ' ') ) blCommand(line);
			else if( !strncmp(line, "key", 3) && (line[3] == 0 || line[3] == ' ') ) keyCommand(line);
			else if( !strncmp(line, "vec", 3) && (line[3] == 0 || line[3] == ' ') ) vec_bench::command(line);
#endif
			len = 0;
		} else if( len < (int)sizeof(line) - 1 ) {
			line[len++] = (char)ch;
		}
	}
}

}  // namespace

void begin() {
	s_mutex = xSemaphoreCreateMutex();
	s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "ailog");
	if( !s_part ) {
		printf("[AILOG] no \"ailog\" partition: prediction log off\n");
	} else {
		s_count = (int)(s_part->size / sizeof(Rec));
		findHead();
		printf("[AILOG] %u KB, %d records, next seq %lu\n", (unsigned)(s_part->size / 1024), s_count,
			   (unsigned long)s_seq);
	}
	if( uart_driver_install(UART_NUM_0, 256, 0, 0, nullptr, 0) == ESP_OK )
		xTaskCreatePinnedToCore(consoleTask, "ailog_con", 4096, nullptr, 1, nullptr, 0);
	else
		printf("[AILOG] serial commands off (UART0 driver)\n");
}

void append(const ai_predict::Check& c, const Meta& m) {
	if( !s_part || !c.done ) return;
	if( xSemaphoreTake(s_mutex, 0) != pdTRUE ) return;	// 지우는 중: 이번 분은 건너뜀
	Rec r;
	memset(&r, 0, sizeof(r));
	r.seq = s_seq;
	r.upMin = (uint32_t)(esp_timer_get_time() / 60000000LL);
	if( m.clock ) {
		r.yy = (uint8_t)(m.year % 100);
		r.mo = (uint8_t)m.month;
		r.dd = (uint8_t)m.day;
		r.hh = (uint8_t)m.hour;
		r.mi = (uint8_t)m.minute;
	}
	const int run = !m.running ? 0 : m.bypass ? 2 : m.clean ? 3 : 1;
	r.state = (uint8_t)(run | ((m.fan & 3) << 2) | (m.aiMode ? 0x10 : 0) | (m.clock ? 0x20 : 0));
	r.ac = acNow();
	r.magic = kMagic;
	for( int i = 0 ; i < SENSOR_COUNT ; i++ ) {
		if( !c.has[i] ) {
			for( int k = 0 ; k < 4 ; k++ ) r.v[i][k] = kNone;
			continue;
		}
		r.v[i][0] = pack(c.shown[i], i);
		r.v[i][1] = pack(c.model[i], i);
		r.v[i][2] = pack(c.naive[i], i);
		r.v[i][3] = pack(c.real[i], i);
	}
	bool ok = true;
	if( s_next % kPerSector == 0 )	// 새 섹터: 가장 오래된 64 개를 지운다
		ok = esp_partition_erase_range(s_part, (size_t)s_next * sizeof(Rec), kSector) == ESP_OK;
	if( ok ) ok = esp_partition_write(s_part, (size_t)s_next * sizeof(Rec), &r, sizeof(r)) == ESP_OK;
	if( ok ) {
		s_next = (s_next + 1) % s_count;
		s_seq++;
	} else {
		printf("[AILOG] flash write failed at %d\n", s_next);
	}
	xSemaphoreGive(s_mutex);
}

}  // namespace ai_log

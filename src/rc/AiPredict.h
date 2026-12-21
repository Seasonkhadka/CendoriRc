#ifndef __AIPREDICT_H__
#define __AIPREDICT_H__

#include <cstdint>

/**
 * @brief AI 모드: 20분 후 센서값 예측 + 자기 학습 (RLS, 장치 내)
 *
 * 1분마다 sample(): 센서값 + 상황 (풍량, 바이패스, 청정, 외기온도, 시각) 을 받아
 *   - 센서별로 kHorizonMin 분 후 값을 예측
 *   - kHorizonMin 분 전에 한 예측과 지금 실제 값을 비교 (오차)
 *   - 오차가 기준보다 크면 (또는 처음 kWarmup 회) 그 센서 모델을 학습
 * 모델: 센서별 선형 모델, 재귀 최소제곱 (RLS). 예측 = 3분 평균 + 변화량 예측.
 * 센서마다 모델 오차와 "변화 없음" 오차를 함께 재서, 모델이 더 정확할 때만 모델 값을 낸다
 * (아니면 3분 평균 유지). 학습은 항상 계속. 학습 전 (가중치 0) 은 "현재값 유지" 예측. 학습 결과는 NVS ("ai"/"model") 에 30분마다 저장.
 * 센서값이 없는 분은 예측 / 학습하지 않는다.
 * TVOC 는 재시작 뒤 1 ~ 5분째 표본을 기록하지 않는다 (센서가 낮게 읽는다): 화면 예측은 지금 값,
 * 검증 / 학습 없음. 그래서 재시작 21 ~ 25분째의 검증에는 TVOC 가 없다.
 */
namespace ai_predict {

constexpr int kHorizonMin = 20;  // 예측 시간 (분), 고정

enum Sensor : uint8_t { CO2 = 0, PM25, PM10, TVOC, TEMP, RH, SENSOR_COUNT };

struct Inputs {
	bool has[SENSOR_COUNT] = {};
	float v[SENSOR_COUNT] = {};	// CO2 ppm, PM ug/m3, TVOC ug/m3, 온도 C, 습도 %
	bool running = false;
	int fan = 0;				// 0 정지, 1~3
	bool bypass = false;
	bool clean = false;
	float outdoorC = 0;
	bool clock = false;			// hour / minute 유효
	int hour = 0, minute = 0;
	int year = 0, month = 0, day = 0;	// clock 일 때의 날짜 (평일 / 주말 구분, rc/AiRule)
};

struct Forecast {
	bool valid[SENSOR_COUNT] = {};	// 이번 분에 예측함
	float v[SENSOR_COUNT] = {};		// kHorizonMin 분 후 예상값
	bool model[SENSOR_COUNT] = {};	// true: 모델 값, false: "변화 없음" (모델이 아직 더 부정확)
	bool ready = false;				// 검증된 예측이 충분 (kReadyCount)
	int accuracyPct = -1;			// 평균 정확도 0~100, -1 = 아직 없음
	uint32_t verified = 0;			// 실제값과 비교한 예측 수 (전체)
	uint32_t trained = 0;			// 학습한 횟수 (전체)
};

// 이번 분의 검증: kHorizonMin 분 전 예측 ↔ 지금 실제값 (예측 로그 AiLog 용)
struct Check {
	bool done = false;				// 이번 sample() 에서 검증함
	bool has[SENSOR_COUNT] = {};	// 이 센서를 비교함
	float shown[SENSOR_COUNT] = {};	// 그때 화면에 낸 예측
	float model[SENSOR_COUNT] = {};	// 그때 모델 예측 (raw)
	float naive[SENSOR_COUNT] = {};	// 그때 "변화 없음" 예측 (3분 평균)
	float real[SENSOR_COUNT] = {};	// 지금 실제값
};

// NVS 에서 학습 결과를 읽는다 (부팅 시 1회).
void begin();

// 1분마다 1회. 새 예측을 만들고, kHorizonMin 분 전 예측을 검증 / 학습한다.
void sample(const Inputs& in);

const Forecast& forecast();

// 마지막 sample() 의 검증 결과 (done = false: 이번 분은 비교할 예측 없음)
const Check& lastCheck();

// 개발용 빌드: 배운 "시각별 평소 변화" 표를 시리얼로 출력 (rc/AiRule). 제품용에서는 아무것도 안 함
void printRule();

}  // namespace ai_predict

#endif

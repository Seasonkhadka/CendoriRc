#ifndef __AIRULE_H__
#define __AIRULE_H__

#include <cstdint>

/**
 * @brief AI 예측의 간단한 규칙 (개발용 빌드에서 시험 중, 2026-12-18). 순수 계산만 (PC 에서도 컴파일).
 *
 * 모델 (AiPredict 의 RLS) 이 더 정확하지 않을 때 화면에 내는 값을 "변화 없음" 에서 아래로 바꾼다.
 *   CO2        : 3분 평균 + 오르내리는 중이면 조금 더 (상승 반영, 상한 있음)
 *                + 그 시각의 평소 변화 (기기가 설치된 곳에서 스스로 배움)
 *   TVOC       : 가장 새 값 + 상승 반영. 모델 값은 화면에 쓰지 않는다 (2026-12-21)
 *   PM2.5, PM10: 최근 kPmMedianMin 분의 중간값. 모델 값은 화면에 쓰지 않는다 (2026-12-21)
 * 온도, 습도는 그대로 "변화 없음".
 *
 * 값의 근거 (20분 예측, 낮 평균 오차, 사무실 앱 기록 평일 6일 / 개발 보드 2일 / 식당 기기 2일):
 *   상승 0.3            사무실에서 가장 좋은 값이 0.3 ~ 0.4. 상한이 없으면 식당 CO2 가 34% 나빠짐
 *   CO2 상한 20 ppm     사무실 -7%, 개발 보드 -5%, 식당 0% (30 이상은 식당이 나빠짐)
 *   TVOC 상한 40        사무실 -12%, 개발 보드 -4%, 식당 -4%
 *   평소 변화 (CO2)     사무실 -17% (상승 반영 포함, 하루씩 배우는 방식으로 계산). TVOC 는 +9% 라 쓰지 않음
 *   1시간 칸            15 / 30 / 60분이 비슷 (69 ~ 72 ppm), 60분이 적은 날수로도 안정
 *   하루 30% 반영       20 ~ 50% 가 비슷
 *   3일 배운 뒤 사용    하루만 배우고 쓰면 식당에서 14% 나빠짐
 *   되돌아가기          평소 변화를 넣은 쪽이 최근 (약 1000분 평균) 에 더 틀리면 넣지 않음.
 *                       평일 표를 주말에 일부러 쓴 시험: 37 ppm -> 10 ppm (넣지 않은 것과 같음)
 * 사무실 한 곳에서만 확인한 값이다. 다른 장소의 기록이 쌓이면 다시 본다.
 *
 * 2026-12-21 에 더한 것 (개발 보드 6일, 식당 기기 2일, docs/ai_check_2026-12-23.md):
 *   CO2 5 ppm 미만은 무시   조용할 때의 흔들림을 상승으로 보지 않게. 개발 보드 주말 4.5 -> 3.7 ppm, 낮은 그대로
 *   TVOC 가장 새 값         낮 정확도 개발 보드 75.0 -> 76.8 %, 식당 70.9 -> 74.9 % (모델은 두 곳 모두 더 틀림)
 *   PM 7분 중간값           낮 정확도 개발 보드 86.8 -> 87.5 % (PM2.5), 88.3 -> 89.0 % (PM10), 식당은 그대로
 */
namespace ai_rule {

constexpr float kGain = 0.3f;			// 상승 반영: 최근 kSlopeMin 분 변화를 예측 시간만큼 늘린 것의 이 비율
constexpr int kSlopeMin = 5;			// 변화를 재는 시간 (분)
constexpr float kCapCo2 = 20.0f;		// 상승 반영으로 더하는 양의 상한 (ppm)
constexpr float kCapTvoc = 40.0f;		// (ug/m3)
constexpr float kMinChangeCo2 = 5.0f;	// kSlopeMin 분 변화가 이보다 작으면 상승 반영 안 함 (ppm)
constexpr int kPmMedianMin = 7;			// PM 예측: 지금까지 이만큼 (분) 의 중간값
constexpr int kSlots = 24;				// 평소 변화 표: 1시간 칸 (예측 대상 시각 기준)
constexpr int kMinDays = 3;				// 그 칸을 이만큼의 날 배운 뒤부터 쓴다
constexpr float kDayWeight = 0.3f;		// 하루가 끝나면 그날 평균을 이 비율로 반영
constexpr int kMinPerSlot = 20;			// 그 시간에 이만큼 (분) 은 재야 그날 값으로 친다
constexpr float kGuardKeep = 0.999f;	// 되돌아가기 판단용 오차 평균 (1분마다, 약 1000분)
constexpr uint32_t kMagic = 0xA12E0001;	// 저장 형식이 바뀌면 올린다 (배운 표 버림)

struct Clock {
	bool valid = false;
	int year = 0, month = 0, day = 0, hour = 0, minute = 0;
};

// NVS ("ai" / "rule") 에 그대로 저장
struct State {
	uint32_t magic;
	float usual[2][kSlots];		// [0 평일, 1 주말][시] 평소 변화 (예측 시간 동안, ppm)
	uint8_t days[2][kSlots];	// 그 칸을 배운 날수
	float sum[kSlots];			// 오늘 지금까지의 합
	uint16_t cnt[kSlots];		// 오늘 지금까지의 개수
	uint32_t dayStamp;			// 오늘 (년 * 10000 + 월 * 100 + 일), 0 = 아직 없음
	uint8_t dayKind;			// 오늘이 0 평일, 1 주말
	uint8_t guardInit;			// errRise / errTable 에 값이 있음
	uint8_t ruleInit[2];		// errRule 에 값이 있음 (0 CO2, 1 TVOC)
	float errRise;				// 상승 반영만 한 예측의 |오차| 평균 (CO2)
	float errTable;				// 평소 변화까지 넣은 예측의 |오차| 평균 (CO2)
	float errRule[2];			// 규칙 예측의 |오차| 평균 (모델과 비교용, 모델과 같은 0.98)
};

void reset(State& s);

// 상승 반영으로 더할 양: kGain * (horizonMin / kSlopeMin) * (base - base5), +-cap 안.
// |base - base5| < minChange 이면 0
float rise(float base, float base5, float cap, int horizonMin, float minChange = 0.0f);

// v[0..n-1] 의 중간값 (n 이 짝수면 가운데 두 값의 평균). v 의 순서를 바꾼다. n >= 1
float median(float* v, int n);

// t 로부터 horizonMin 분 뒤 시각의 평소 변화. 그 칸을 kMinDays 이상 배웠을 때만 true
bool usual(const State& s, const Clock& t, int horizonMin, float* out);

// 평소 변화를 넣어도 되는지 (최근에 넣은 쪽이 더 틀리지 않았는지)
bool tableTrusted(const State& s);

// 지금 (예측 대상 시각) 의 실제 변화 = 실제값 - 예측할 때의 3분 평균. 날이 바뀌면 어제를 표에 반영
void learn(State& s, const Clock& now, float change);

// 같은 시각에 대한 두 예측의 |오차|: 상승 반영만 / 평소 변화까지
void guard(State& s, float errRise, float errTable);

}  // namespace ai_rule

#endif

#include "AiPredict.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "esp_timer.h"
#include "dev/dev_tools.h"
#include "port/nvs_util.h"
#if RC_AI_RULE
#include "AiRule.h"
#endif

namespace ai_predict {
namespace {

constexpr int N = 11;									// 특징 수
constexpr int S = SENSOR_COUNT;
constexpr int kHist = kHorizonMin + 1;					// 0 ~ kHorizonMin 분 전
constexpr uint32_t kMagic = 0xA1100A04;					// 특징 / 구조가 바뀌면 올린다 (옛 학습 버림)
constexpr float kLambda = 0.9995f;						// RLS 망각 계수 (오래된 데이터 서서히 잊음)
constexpr float kP0 = 100.0f;							// RLS 초기 P (대각)
constexpr float kPMax = 1.0e4f;							// P 대각 상한 (발산 방지)
constexpr uint32_t kWarmup = 60;						// 처음 60회는 오차와 관계없이 학습
constexpr uint32_t kReadyCount = 30;					// 검증 30회 이후 정확도 표시
constexpr uint32_t kSaveMs = 30u * 60u * 1000u;			// NVS 저장 간격
constexpr int64_t kMinuteUs = 60LL * 1000000LL;
// TVOC 는 재시작 직후 낮게 읽힌다 (실측 2026-12-17 ~ 18, 재시작 11회: 1분째 45 ~ 140, 실제 414 ~ 432,
// 3분째부터 정상; 다른 센서는 그렇지 않다). 그 값으로 낸 예측은 20분 뒤 54 ~ 81 % 틀려 정확도가
// 약 1점 내려가고 모델도 그 "상승" 을 배운다. 그래서 부팅 후 6분이 되기 전의 표본 (1 ~ 5분째)
// 은 기록하지 않는다: 화면 예측은 지금 값 그대로, 검증 / 학습 / 기울기 계산에는 안 쓴다.
constexpr int64_t kTvocSettleUs = 6 * kMinuteUs;

// 센서별: 정규화 크기, 학습 기준 오차 (이보다 크면 학습, 센서 잡음 정도), 정확도 계산 하한
const float kScale[S] = { 1000.0f, 100.0f, 100.0f, 1000.0f, 30.0f, 100.0f };
const float kTrainErr[S] = { 2.0f, 0.5f, 1.0f, 5.0f, 0.05f, 0.3f };
const float kAccFloor[S] = { 400.0f, 10.0f, 15.0f, 100.0f, 10.0f, 20.0f };
const char *const kName[S] = { "CO2", "PM2.5", "PM10", "TVOC", "T", "RH" };

struct Model {
	uint32_t magic;
	float w[S][N];
	float P[S][N][N];
	uint32_t updates[S];	// 학습 횟수
	uint32_t checks[S];		// 검증 횟수
	float relErr[S];		// 화면에 낸 예측의 상대 오차 이동 평균 (0~1)
	float errModel[S];		// 모델 예측 |오차| 이동 평균
	float errNaive[S];		// "변화 없음" (3분 평균 유지) |오차| 이동 평균
	uint32_t verified;
	uint32_t trained;
};

struct Slot {				// 1분 전, 2분 전 ... 의 기록
	bool used;
	int64_t us;
	bool has[S];
	float v[S];				// 그때 실제값
	float base[S];			// 그때 3분 평균 (잡음 줄인 현재값, 예측 기준)
	bool predicted[S];
	float x[S][N];			// 그때 특징 (학습용)
	float pred[S];			// 그때 모델 예측 (kHorizonMin 분 후, 학습 / 비교용)
	float shown[S];			// 그때 화면에 낸 예측 (모델 또는 "변화 없음")
#if RC_AI_RULE
	float rule[S];			// 그때 규칙 예측 (rc/AiRule; 온도, 습도는 base 와 같음)
	float ruleRise;			// CO2: 상승 반영만
	float ruleTable;		// CO2: 평소 변화까지 (표를 못 쓰면 ruleRise 와 같음)
#endif
};

Model s_m;
Check s_check;				// 이번 분의 검증 (lastCheck)
Slot s_hist[kHist];			// 원형 버퍼
int s_head = -1;			// 가장 최근 칸
Forecast s_fc;
bool s_dirty = false;
uint32_t s_lastSaveMs = 0;

#if RC_AI_RULE
// 규칙 예측 (rc/AiRule): CO2 는 모델이 더 정확하지 않을 때, TVOC 와 PM 은 항상 이 값을 낸다
ai_rule::State s_rule;

int ruleIdx(int i) {
	return i == CO2 ? 0 : i == TVOC ? 1 : -1;
}

float s_ruleUp = 0;			// 마지막 CO2 규칙 예측의 내역 (로그용)
float s_ruleUsual = 0;
int s_ruleTable = 0;		// 0 표 없음 (덜 배움), 1 표는 있으나 최근에 더 틀려서 안 씀, 2 씀

ai_rule::Clock ruleClock(const Inputs& in) {
	ai_rule::Clock c;
	c.valid = in.clock && in.year >= 2024;
	c.year = in.year;
	c.month = in.month;
	c.day = in.day;
	c.hour = in.hour;
	c.minute = in.minute;
	return c;
}
#endif

void resetModel() {
	memset(&s_m, 0, sizeof(s_m));
	s_m.magic = kMagic;
	for( int i = 0 ; i < S ; i++ )
		for( int j = 0 ; j < N ; j++ ) s_m.P[i][j][j] = kP0;
}

// n 분 전 칸 (0 = 방금), 없으면 nullptr
const Slot* ago(int n) {
	if( s_head < 0 || n >= kHist ) return nullptr;
	const Slot& sl = s_hist[(s_head - n + kHist) % kHist];
	return sl.used ? &sl : nullptr;
}

// 3분 평균: 지금 값 + 1, 2분 전 값 (있는 것만)
float smooth(int i, float v) {
	float sum = v;
	int n = 1;
	for( int k = 0 ; k < 2 ; k++ ) {
		const Slot* a = ago(k);
		if( a && a->has[i] ) {
			sum += a->v[i];
			n++;
		}
	}
	return sum / (float)n;
}

#if RC_AI_RULE
// 최근 minutes 분의 중간값: 지금 값 + 1 ~ (minutes - 1) 분 전 값 (있는 것만)
float medianOf(int i, float v, int minutes) {
	float a[kHist];
	int n = 0;
	a[n++] = v;
	for( int k = 0 ; k < minutes - 1 && k < kHist - 1 ; k++ ) {
		const Slot* s = ago(k);
		if( s && s->has[i] ) a[n++] = s->v[i];
	}
	return ai_rule::median(a, n);
}
#endif

void features(int i, const Inputs& in, float base, float* x) {
	const float sc = kScale[i];
	const Slot* a5 = ago(4);	// 새 칸을 넣기 전: 4 = 5분 전
	const Slot* a10 = ago(9);	// 9 = 10분 전
	x[0] = 1.0f;
	x[1] = base / sc;
	x[2] = (a5 && a5->has[i]) ? (base - a5->base[i]) / sc : 0.0f;
	x[3] = (a10 && a10->has[i]) ? (base - a10->base[i]) / sc : 0.0f;
	x[4] = in.running ? (float)in.fan / 3.0f : 0.0f;
	x[5] = (in.running && in.bypass) ? 1.0f : 0.0f;
	x[6] = (in.running && in.clean) ? 1.0f : 0.0f;
	x[7] = in.outdoorC / 40.0f;
	if( in.clock ) {
		const float a = 6.2831853f * ((float)in.hour + (float)in.minute / 60.0f) / 24.0f;
		x[8] = sinf(a);
		x[9] = cosf(a);
	} else {
		x[8] = x[9] = 0.0f;
	}
	x[10] = x[4] * x[1];	// 풍량 x 현재값 (환기로 빠지는 양은 농도에 비례)
}

float dot(const float* a, const float* b) {
	float s = 0;
	for( int j = 0 ; j < N ; j++ ) s += a[j] * b[j];
	return s;
}

// RLS 1단계: 특징 x 일 때 정답 y (정규화 변화량)
void rlsUpdate(int i, const float* x, float y) {
	float (&P)[N][N] = s_m.P[i];
	float* w = s_m.w[i];
	float Px[N];
	for( int r = 0 ; r < N ; r++ ) Px[r] = dot(P[r], x);
	const float denom = kLambda + dot(x, Px);
	if( !(denom > 1e-6f) ) return;
	const float e = y - dot(w, x);
	float k[N];
	for( int r = 0 ; r < N ; r++ ) {
		k[r] = Px[r] / denom;
		w[r] += k[r] * e;
	}
	for( int r = 0 ; r < N ; r++ )
		for( int c = 0 ; c < N ; c++ ) P[r][c] = (P[r][c] - k[r] * Px[c]) / kLambda;
	// 발산 방지: 대각이 너무 크면 P 를 다시 시작 (가중치는 유지)
	for( int r = 0 ; r < N ; r++ ) {
		if( !std::isfinite(P[r][r]) || P[r][r] > kPMax ) {
			memset(P, 0, sizeof(P));
			for( int j = 0 ; j < N ; j++ ) P[j][j] = kP0;
			break;
		}
	}
	for( int r = 0 ; r < N ; r++ ) {
		if( !std::isfinite(w[r]) ) {	// 숫자가 깨지면 이 센서 모델만 처음부터
			memset(w, 0, sizeof(float) * N);
			break;
		}
	}
}

// kHorizonMin 분 전 예측 ↔ 지금 실제값
void verify(const Inputs& in, int64_t nowUs) {
	const Slot* old = ago(kHorizonMin - 1);	// 새 칸을 넣기 전: kHorizonMin - 1 = kHorizonMin 분 전
	if( !old ) return;
	const int64_t age = nowUs - old->us;
	if( age < kHorizonMin * kMinuteUs - 30 * 1000000LL || age > kHorizonMin * kMinuteUs + 30 * 1000000LL )
		return;

	char line[200];
	int len = snprintf(line, sizeof(line), "[AI] check %d min:", kHorizonMin);
	for( int i = 0 ; i < S ; i++ ) {
		if( !old->predicted[i] || !in.has[i] ) continue;
		const float real = in.v[i];
		s_check.done = true;
		s_check.has[i] = true;
		s_check.shown[i] = old->shown[i];
		s_check.model[i] = old->pred[i];
		s_check.naive[i] = old->base[i];
		s_check.real[i] = real;
		const float err = real - old->pred[i];
		const float errNaive = real - old->base[i];
#if RC_AI_RULE
		const int ri = ruleIdx(i);
		if( ri >= 0 ) {
			const float e = fabsf(real - old->rule[i]);
			s_rule.errRule[ri] = s_rule.ruleInit[ri] ? 0.98f * s_rule.errRule[ri] + 0.02f * e : e;
			s_rule.ruleInit[ri] = 1;
			if( i == CO2 ) {
				ai_rule::guard(s_rule, fabsf(real - old->ruleRise), fabsf(real - old->ruleTable));
				ai_rule::learn(s_rule, ruleClock(in), real - old->base[i]);
			}
			s_dirty = true;
		}
#endif
		const float rel = fabsf(real - old->shown[i]) / fmaxf(fabsf(real), kAccFloor[i]);
		const bool first = s_m.checks[i] == 0;
		s_m.relErr[i] = first ? rel : 0.95f * s_m.relErr[i] + 0.05f * rel;
		s_m.errModel[i] = first ? fabsf(err) : 0.98f * s_m.errModel[i] + 0.02f * fabsf(err);
		s_m.errNaive[i] = first ? fabsf(errNaive) : 0.98f * s_m.errNaive[i] + 0.02f * fabsf(errNaive);
		s_m.checks[i]++;
		s_m.verified++;
		const bool train = s_m.updates[i] < kWarmup || fabsf(err) > kTrainErr[i];
		if( train ) {
			rlsUpdate(i, old->x[i], (real - old->base[i]) / kScale[i]);
			s_m.updates[i]++;
			s_m.trained++;
			s_dirty = true;
		}
		if( len < (int)sizeof(line) )
			len += snprintf(line + len, sizeof(line) - len, " %s %.1f/%.1f%s", kName[i], old->shown[i], real,
							train ? "*" : "");
	}
	printf("%s  (shown/real, * = trained)\n", line);
}

void updateAccuracy() {
	float sum = 0;
	int n = 0;
	for( int i = 0 ; i < S ; i++ ) {
		if( !s_m.checks[i] ) continue;
		sum += s_m.relErr[i];
		n++;
	}
	s_fc.verified = s_m.verified;
	s_fc.trained = s_m.trained;
	s_fc.ready = n > 0 && s_m.verified >= kReadyCount;
	if( !n ) {
		s_fc.accuracyPct = -1;
		return;
	}
	float acc = 100.0f * (1.0f - sum / (float)n);
	if( acc < 0 ) acc = 0;
	s_fc.accuracyPct = (int)lroundf(acc);
}

void save() {
	if( nvs_util::saveBlob("ai", "model", &s_m, sizeof(s_m)) )
		printf("[AI] model saved (verified %u, trained %u)\n", (unsigned)s_m.verified, (unsigned)s_m.trained);
#if RC_AI_RULE
	nvs_util::saveBlob("ai", "rule", &s_rule, sizeof(s_rule));
#endif
	s_dirty = false;
}

}  // namespace

void begin() {
	if( !nvs_util::loadBlob("ai", "model", &s_m, sizeof(s_m)) || s_m.magic != kMagic ) {
		resetModel();
		printf("[AI] new model\n");
	} else {
		printf("[AI] model loaded (verified %u, trained %u)\n", (unsigned)s_m.verified, (unsigned)s_m.trained);
	}
#if RC_AI_RULE
	if( !nvs_util::loadBlob("ai", "rule", &s_rule, sizeof(s_rule)) || s_rule.magic != ai_rule::kMagic ) {
		ai_rule::reset(s_rule);
		printf("[AI] rule: new (nothing learned yet)\n");
	} else {
		printf("[AI] rule: loaded\n");
	}
#endif
	updateAccuracy();
	s_lastSaveMs = (uint32_t)(esp_timer_get_time() / 1000);
}

void sample(const Inputs& in) {
	const int64_t nowUs = esp_timer_get_time();
	// Gap (loop stalled, > 1.5 min): old slots no longer line up minute by minute.
	if( s_head >= 0 && nowUs - s_hist[s_head].us > 90LL * 1000000LL ) {
		memset(s_hist, 0, sizeof(s_hist));
		s_head = -1;
	}

	s_check = Check();
	verify(in, nowUs);

	Slot sl;
	memset(&sl, 0, sizeof(sl));
	sl.used = true;
	sl.us = nowUs;
	const bool tvocSettling = nowUs < kTvocSettleUs && in.has[TVOC];
	for( int i = 0 ; i < S ; i++ ) {
		const bool settling = i == TVOC && tvocSettling;
		sl.has[i] = in.has[i] && !settling;
		sl.v[i] = in.v[i];
		s_fc.valid[i] = false;
		if( !in.has[i] ) continue;
		if( settling ) {	// kTvocSettleUs: 화면에는 지금 값, 이 칸은 비워 둔다 (predicted = false)
			s_fc.model[i] = false;
			s_fc.v[i] = in.v[i];
			s_fc.valid[i] = true;
			continue;
		}
		sl.base[i] = smooth(i, in.v[i]);
		features(i, in, sl.base[i], sl.x[i]);
		float p = sl.base[i] + kScale[i] * dot(s_m.w[i], sl.x[i]);
		if( i != TEMP && p < 0 ) p = 0;
		if( i == RH && p > 100 ) p = 100;
		sl.pred[i] = p;
		sl.predicted[i] = true;
#if RC_AI_RULE
		// 규칙 예측 (rc/AiRule): CO2 3분 평균 + 상승 반영 + 그 시각의 평소 변화, TVOC 가장 새 값 + 상승 반영,
		// PM 최근 몇 분의 중간값. 기록의 "변화 없음" (naive) 과 모델의 기준은 모두 3분 평균 그대로
		float fallback = sl.base[i];
		float errFallback = s_m.errNaive[i];
		const int ri = ruleIdx(i);
		if( ri >= 0 ) {
			const Slot* a5 = ago(ai_rule::kSlopeMin - 1);	// 새 칸을 넣기 전: 4 = 5분 전
			float up = 0.0f;
			if( a5 && a5->has[i] )
				up = i == CO2 ? ai_rule::rise(sl.base[i], a5->base[i], ai_rule::kCapCo2, kHorizonMin,
											  ai_rule::kMinChangeCo2)
							  : ai_rule::rise(in.v[i], a5->v[i], ai_rule::kCapTvoc, kHorizonMin);
			fallback = fmaxf(0.0f, (i == CO2 ? sl.base[i] : in.v[i]) + up);
			if( i == CO2 ) {
				float usual = 0;
				const bool have = ai_rule::usual(s_rule, ruleClock(in), kHorizonMin, &usual);
				sl.ruleRise = fallback;
				sl.ruleTable = have ? fmaxf(0.0f, sl.base[i] + up + usual) : fallback;
				if( have && ai_rule::tableTrusted(s_rule) ) fallback = sl.ruleTable;
				s_ruleUp = up;
				s_ruleUsual = have ? usual : 0.0f;
				s_ruleTable = have ? (fallback == sl.ruleTable ? 2 : 1) : 0;
			}
			if( s_rule.ruleInit[ri] ) errFallback = s_rule.errRule[ri];
		} else if( i == PM25 || i == PM10 ) {
			fallback = medianOf(i, in.v[i], ai_rule::kPmMedianMin);
		}
		sl.rule[i] = fallback;
		// TVOC, PM 은 항상 규칙 예측. CO2, 온도, 습도는 모델이 규칙 예측 ("변화 없음") 보다 정확할 때만
		// 모델 값을 낸다 (학습은 모두 계속)
		const bool ruleOnly = i == TVOC || i == PM25 || i == PM10;
		const bool useModel = !ruleOnly && s_m.updates[i] >= kWarmup && s_m.errModel[i] < errFallback;
		sl.shown[i] = useModel ? p : fallback;
#else
		// 모델이 "변화 없음" 보다 정확할 때만 모델 값을 낸다 (학습은 계속)
		const bool useModel = s_m.updates[i] >= kWarmup && s_m.errModel[i] < s_m.errNaive[i];
		sl.shown[i] = useModel ? p : sl.base[i];
#endif
		s_fc.model[i] = useModel;
		s_fc.v[i] = sl.shown[i];
		s_fc.valid[i] = true;
	}
	s_head = (s_head + 1) % kHist;
	s_hist[s_head] = sl;

	updateAccuracy();
	printf("[AI] +%d min: CO2 %.0f PM2.5 %.0f PM10 %.0f TVOC %.0f T %.1f RH %.0f  acc %d%%%s\n", kHorizonMin,
		   s_fc.v[CO2], s_fc.v[PM25], s_fc.v[PM10], s_fc.v[TVOC], s_fc.v[TEMP], s_fc.v[RH], s_fc.accuracyPct,
		   tvocSettling ? "  (TVOC settling after boot: not recorded)" : "");
#if RC_AI_RULE
	if( in.has[CO2] || in.has[TVOC] ) {
		static const char* const kTable[3] = { "not learned", "off", "on" };
		printf("[AI] rule: CO2 %.0f (now %.0f, rise %+.0f, usual %+.0f %s)%s  TVOC %.0f (now %.0f)%s\n", sl.rule[CO2],
			   sl.base[CO2], s_ruleUp, s_ruleUsual, kTable[s_ruleTable], s_fc.model[CO2] ? " model shown" : "",
			   sl.rule[TVOC], in.v[TVOC], s_fc.model[TVOC] ? " model shown" : "");
	}
#endif

	const uint32_t ms = (uint32_t)(nowUs / 1000);
	if( s_dirty && ms - s_lastSaveMs >= kSaveMs ) {
		save();
		s_lastSaveMs = ms;
	}
}

const Forecast& forecast() {
	return s_fc;
}

const Check& lastCheck() {
	return s_check;
}

void printRule() {
#if RC_AI_RULE
	static const char* const kKind[2] = { "weekday", "weekend" };
	printf("[AI] rule: usual CO2 change in %d min by hour, value(days learned); used from %d days\n", kHorizonMin,
		   ai_rule::kMinDays);
	for( int k = 0 ; k < 2 ; k++ ) {
		printf("[AI] rule %s:", kKind[k]);
		for( int b = 0 ; b < ai_rule::kSlots ; b++ ) printf(" %02d:%+.0f(%u)", b, s_rule.usual[k][b], s_rule.days[k][b]);
		printf("\n");
	}
	printf("[AI] rule today %lu:", (unsigned long)s_rule.dayStamp);
	for( int b = 0 ; b < ai_rule::kSlots ; b++ )
		if( s_rule.cnt[b] ) printf(" %02d:%+.0f(%u min)", b, s_rule.sum[b] / (float)s_rule.cnt[b], s_rule.cnt[b]);
	printf("\n[AI] rule errors: rise only %.1f, with usual change %.1f (table %s) | rule CO2 %.1f, TVOC %.1f | model CO2 %.1f, TVOC %.1f\n",
		   s_rule.errRise, s_rule.errTable, ai_rule::tableTrusted(s_rule) ? "trusted" : "not trusted", s_rule.errRule[0],
		   s_rule.errRule[1], s_m.errModel[CO2], s_m.errModel[TVOC]);
#endif
}

}  // namespace ai_predict

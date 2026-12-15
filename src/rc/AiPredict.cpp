#include "AiPredict.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "esp_timer.h"
#include "port/nvs_util.h"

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
};

Model s_m;
Check s_check;				// 이번 분의 검증 (lastCheck)
Slot s_hist[kHist];			// 원형 버퍼
int s_head = -1;			// 가장 최근 칸
Forecast s_fc;
bool s_dirty = false;
uint32_t s_lastSaveMs = 0;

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
	for( int i = 0 ; i < S ; i++ ) {
		sl.has[i] = in.has[i];
		sl.v[i] = in.v[i];
		s_fc.valid[i] = false;
		if( !in.has[i] ) continue;
		sl.base[i] = smooth(i, in.v[i]);
		features(i, in, sl.base[i], sl.x[i]);
		float p = sl.base[i] + kScale[i] * dot(s_m.w[i], sl.x[i]);
		if( i != TEMP && p < 0 ) p = 0;
		if( i == RH && p > 100 ) p = 100;
		sl.pred[i] = p;
		sl.predicted[i] = true;
		// 모델이 "변화 없음" 보다 정확할 때만 모델 값을 낸다 (학습은 계속)
		const bool useModel = s_m.updates[i] >= kWarmup && s_m.errModel[i] < s_m.errNaive[i];
		sl.shown[i] = useModel ? p : sl.base[i];
		s_fc.model[i] = useModel;
		s_fc.v[i] = sl.shown[i];
		s_fc.valid[i] = true;
	}
	s_head = (s_head + 1) % kHist;
	s_hist[s_head] = sl;

	updateAccuracy();
	printf("[AI] +%d min: CO2 %.0f PM2.5 %.0f PM10 %.0f TVOC %.0f T %.1f RH %.0f  acc %d%%\n", kHorizonMin,
		   s_fc.v[CO2], s_fc.v[PM25], s_fc.v[PM10], s_fc.v[TVOC], s_fc.v[TEMP], s_fc.v[RH], s_fc.accuracyPct);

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

}  // namespace ai_predict

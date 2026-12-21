#include "AiRule.h"

#include <cstring>

#include "sched/WeeklySchedule.h"

namespace ai_rule {
namespace {

// 0 평일, 1 주말 (토, 일)
int kindOf(int year, int month, int day) {
	return sched::weekday(year, month, day) >= 5 ? 1 : 0;
}

// 어제 (s.dayKind) 를 표에 반영하고 오늘 합을 비운다
void fold(State& s) {
	const int k = s.dayKind ? 1 : 0;
	for( int b = 0 ; b < kSlots ; b++ ) {
		if( s.cnt[b] >= kMinPerSlot ) {
			const float mean = s.sum[b] / (float)s.cnt[b];
			s.usual[k][b] = s.days[k][b] == 0 ? mean : (1.0f - kDayWeight) * s.usual[k][b] + kDayWeight * mean;
			if( s.days[k][b] < 255 ) s.days[k][b]++;
		}
		s.sum[b] = 0;
		s.cnt[b] = 0;
	}
}

}  // namespace

void reset(State& s) {
	memset(&s, 0, sizeof(s));
	s.magic = kMagic;
}

float rise(float base, float base5, float cap, int horizonMin, float minChange) {
	const float change = base - base5;
	if( change < minChange && change > -minChange ) return 0.0f;
	float d = kGain * ((float)horizonMin / (float)kSlopeMin) * change;
	if( d > cap ) d = cap;
	if( d < -cap ) d = -cap;
	return d;
}

float median(float* v, int n) {
	for( int i = 1 ; i < n ; i++ ) {	// 삽입 정렬 (n 은 작다)
		const float x = v[i];
		int j = i - 1;
		for( ; j >= 0 && v[j] > x ; j-- ) v[j + 1] = v[j];
		v[j + 1] = x;
	}
	return n % 2 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
}

bool usual(const State& s, const Clock& t, int horizonMin, float* out) {
	if( !t.valid ) return false;
	int kind = kindOf(t.year, t.month, t.day);
	int m = t.hour * 60 + t.minute + horizonMin;
	if( m >= 1440 ) {	// 자정을 넘으면 다음 날 (금 -> 토, 일 -> 월 에서 바뀜)
		m -= 1440;
		const int wd = (sched::weekday(t.year, t.month, t.day) + 1) % 7;
		kind = wd >= 5 ? 1 : 0;
	}
	const int b = (m / 60) % kSlots;
	if( s.days[kind][b] < kMinDays ) return false;
	*out = s.usual[kind][b];
	return true;
}

bool tableTrusted(const State& s) {
	return !s.guardInit || s.errTable <= s.errRise;
}

void learn(State& s, const Clock& now, float change) {
	if( !now.valid ) return;
	const uint32_t stamp = (uint32_t)now.year * 10000u + (uint32_t)now.month * 100u + (uint32_t)now.day;
	if( s.dayStamp != stamp ) {
		if( s.dayStamp != 0 ) fold(s);
		s.dayStamp = stamp;
		s.dayKind = (uint8_t)kindOf(now.year, now.month, now.day);
	}
	const int b = now.hour % kSlots;
	if( s.cnt[b] < 65535 ) {
		s.sum[b] += change;
		s.cnt[b]++;
	}
}

void guard(State& s, float errRise, float errTable) {
	if( !s.guardInit ) {
		s.errRise = errRise;
		s.errTable = errTable;
		s.guardInit = 1;
		return;
	}
	s.errRise = kGuardKeep * s.errRise + (1.0f - kGuardKeep) * errRise;
	s.errTable = kGuardKeep * s.errTable + (1.0f - kGuardKeep) * errTable;
}

}  // namespace ai_rule

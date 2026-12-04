#include "AirIndex.h"

#include <cmath>

#include "RcConfig.h"

namespace {

struct Breakpoints {
	float lo[4];
	float hi[4];
};

// 통합대기환경지수 (CAI, 에어코리아) 농도 구간. 연속 실수 구간: 구간 i 의 상한 = 구간 i+1 의 하한
// (소수 측정값이 구간 사이에 빠지지 않음). 마지막 상한 이상은 500.
const Breakpoints kTable[AQI::POLLUTANT_COUNT] = {
	{ { 0, 30, 80, 150 }, { 30, 80, 150, 600 } },				// PM10 ug/m3
	{ { 0, 15, 35, 75 }, { 15, 35, 75, 500 } },					// PM2.5 ug/m3
	{ { 0, 400, 500, 1000 }, { 400, 500, 1000, 5000 } },		// TVOC ug/m3 (실내공기질 권고)
	{ { 400, 700, 1000, 2000 }, { 700, 1000, 2000, 5000 } },	// CO2 ppm (실내공기질관리법 1000 ppm)
	{ { 0, 2, 9, 15 }, { 2, 9, 15, 50 } },						// CO ppm
};

const float kILo[4] = { 0, 51, 101, 251 };
const float kIHi[4] = { 50, 100, 250, 500 };
const float kCaiBad = 101;	// 나쁨 이상 부속 지수 (다중 오염 가산점 기준)

// 색만: 농도 → 0~100 (앱 표). AQI 0~500 표와 별개.
const Breakpoints kColor[AQI::POLLUTANT_COUNT] = {
	{ { 0, 31, 81, 151 }, { 31, 81, 151, 5000 } },			// PM10 ug/m3
	{ { 0, 16, 36, 76 }, { 16, 36, 76, 5000 } },				// PM2.5 ug/m3
	{ { 0, 201, 401, 1001 }, { 201, 401, 1001, 10000 } },	// TVOC ug/m3
	{ { 0, 700, 1001, 2001 }, { 700, 1001, 2001, 10000 } },	// CO2 ppm
	{ { 0, 2, 10, 30 }, { 2, 10, 30, 200 } },				// CO ppm
};
const float kCLo[4] = { 0, 25, 50, 75 };
const float kCHi[4] = { 25, 50, 75, 100 };

float round2(double v) {
	return (float)(std::floor(v * 100.0 + 0.5 + 1e-7) / 100.0);
}

float mapBands(float value, const Breakpoints& b, const float* iLo, const float* iHi, float cap) {
	if( value <= b.lo[0] ) return 0;
	for( int i = 0 ; i < 4 ; i++ ) {
		if( value <= b.hi[i] ) {
			const double clo = b.lo[i];
			const double chi = b.hi[i];
			if( chi <= clo ) return iHi[i];
			const double v = value < clo ? clo : value;
			return round2((iHi[i] - iLo[i]) / (chi - clo) * (v - clo) + iLo[i]);
		}
	}
	return cap;
}

float colorScore(AQI::Pollutant p, float value) {
	return mapBands(value, kColor[p], kCLo, kCHi, 100);
}

AQI::Level colorLevelOf(float avg) {
	if( avg <= 25.0f ) return AQI::GOOD;
	if( avg <= 50.0f ) return AQI::NORMAL;
	if( avg <= 75.0f ) return AQI::BAD;
	return AQI::VERY_BAD;
}

} // namespace

namespace AQI {

float score(Pollutant p, float value) {
	return mapBands(value, kTable[p], kILo, kIHi, 500);
}

Result evaluate(const RC::SensorCache& s) {
	Result r;
	float best = 0;
	int badCount = 0;	// 부속 지수 >= 101 (나쁨 이상) 항목 수
	float colorSum = 0;
	bool any = false;

	auto takeAqi = [&](Pollutant p, float value) {
		const float sc = score(p, value);
		if( sc > best ) best = sc;
		if( sc >= kCaiBad ) badCount++;
	};
	auto takeColor = [&](Pollutant p, float value) {
		const float cs = colorScore(p, value);
		if( cs > 0 ) {
			r.count++;
			colorSum += cs;
		}
	};

	if( s.hasPm ) {
		takeAqi(PM10, (float)s.pm10);
		takeAqi(PM25, (float)s.pm25);
		takeColor(PM10, (float)s.pm10);
		takeColor(PM25, (float)s.pm25);
		any = true;
	}
	if( s.hasCo2 ) {
		takeAqi(CO2, (float)s.co2);
		takeColor(CO2, (float)s.co2);
		any = true;
	}
	if( RC_AQI_USE_TVOC && s.hasVoc ) {
		takeAqi(TVOC, (float)s.tvoc);			// ug/m3 (CAI 표)
		takeColor(TVOC, (float)s.tvoc);			// ug/m3 (색 표)
		any = true;
	}
	if( RC_AQI_USE_CO && s.hasCo ) {
		takeAqi(CO, (float)s.co);
		takeColor(CO, (float)s.co);
		any = true;
	}
	if( !any ) return r;

	// CAI: 최대 부속 지수 + 다중 오염 가산점 (나쁨 이상 2개 +50, 3개 이상 +75), 0~500
	if( badCount >= 3 ) best += 75;
	else if( badCount == 2 ) best += 50;
	r.aqi = best > 500 ? 500 : best;
	r.level = r.count ? colorLevelOf(colorSum / (float)r.count) : GOOD;
	return r;
}

} // namespace AQI

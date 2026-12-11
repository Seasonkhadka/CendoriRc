#include "AirIndex.h"

#include <cmath>

#include "RcConfig.h"

namespace {

struct Breakpoints {
	float lo[4];
	float hi[4];
};

// 실내 종합 공기질 지수 표 (0~500). 농도 구간 하한/상한; 구간 사이 값 (예: 15.5) 은
// 다음 구간 하한으로 본다. 마지막 상한 이상은 500.
const Breakpoints kTable[AQI::POLLUTANT_COUNT] = {
	{ { 0, 31, 81, 151 }, { 30, 80, 150, 600 } },					// PM10 ug/m3
	{ { 0, 16, 36, 76 }, { 15, 35, 75, 500 } },						// PM2.5 ug/m3
	{ { 0, 0.21f, 0.41f, 1.01f }, { 0.2f, 0.4f, 1.0f, 10.0f } },	// TVOC mg/m3
	{ { 0, 701, 1001, 2001 }, { 700, 1000, 2000, 5000 } },			// CO2 ppm
	{ { 0, 2.1f, 9.1f, 25.1f }, { 2.0f, 9.0f, 25.0f, 50.0f } },		// CO ppm
};

const float kILo[4] = { 0, 51, 101, 201 };
const float kIHi[4] = { 50, 100, 200, 500 };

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

// 등급/색: AQI 숫자 기준 (0~50 좋음, 51~100 보통, 101~200 나쁨, 201~500 매우 나쁨)
AQI::Level levelOf(float aqi) {
	if( aqi < 50.5f ) return AQI::GOOD;
	if( aqi < 100.5f ) return AQI::NORMAL;
	if( aqi < 200.5f ) return AQI::BAD;
	return AQI::VERY_BAD;
}

} // namespace

namespace AQI {

float score(Pollutant p, float value) {
	return mapBands(value, kTable[p], kILo, kIHi, 500);
}

Level level(Pollutant p, float value) {
	return levelOf(score(p, value));
}

Result evaluate(const RC::SensorCache& s) {
	Result r;
	float best = 0;
	bool any = false;

	auto takeAqi = [&](Pollutant p, float value) {
		const float sc = score(p, value);
		if( sc > best ) best = sc;
	};

	if( s.hasPm ) {
		takeAqi(PM10, (float)s.pm10);
		takeAqi(PM25, (float)s.pm25);
		any = true;
	}
	if( s.hasCo2 ) {
		takeAqi(CO2, (float)s.co2);
		any = true;
	}
	if( RC_AQI_USE_TVOC && s.hasVoc ) {
		takeAqi(TVOC, (float)s.tvoc / 1000.0f);	// ug/m3 -> mg/m3 (표)
		any = true;
	}
	if( RC_AQI_USE_CO && s.hasCo ) {
		takeAqi(CO, (float)s.co);
		any = true;
	}
	if( !any ) return r;

	r.aqi = best;	// 가장 나쁜 항목의 지수가 최종 AQI
	r.level = levelOf(r.aqi);
	return r;
}

} // namespace AQI

#ifndef __AIRINDEX_H__
#define __AIRINDEX_H__

#include <cstdint>

#include "RcDto.h"

/**
 * @brief 실내 종합 공기질 지수 (AQI, 0~500)
 *
 * 숫자: 각 센서 0~500 부속 지수 중 최대 (가장 나쁜 항목). 게이지 채움도 이 값.
 * 등급/색: 위 숫자 기준. 0~50 좋음 (파랑), 51~100 보통 (초록), 101~200 나쁨 (주황),
 *   201~500 매우 나쁨 (빨강).
 * 센서가 하나도 없으면 NONE ("-").
 */
namespace AQI {
	enum Pollutant : uint8_t {
		PM10 = 0, PM25, TVOC, CO2, CO, POLLUTANT_COUNT
	};

	enum Level : uint8_t {
		NONE = 0,		// 센서값 없음 ("-", 회색)
		GOOD,			// AQI 0 ~ 50
		NORMAL,			// AQI 51 ~ 100
		BAD,			// AQI 101 ~ 200
		VERY_BAD		// AQI 201 ~ 500
	};

	struct Result {
		Level level = NONE;
		float aqi = 0;		// 0 ~ 500, 부속 지수 중 최대 (숫자 / 게이지)
	};

	/**
	 * @brief 오염물질 1개 부속 지수 (0 ~ 500, 소수 2자리). 값 <= 0 이면 0
	 */
	float score(Pollutant p, float value);

	/**
	 * @brief 오염물질 1개 등급 (표 구간 그대로). TVOC 는 mg/m3
	 */
	Level level(Pollutant p, float value);

	/**
	 * @brief 룸콘 센서값으로 지수 계산 (TVOC / CO 는 RcConfig 설정에 따라 제외)
	 */
	Result evaluate(const RC::SensorCache& s);
}

#endif

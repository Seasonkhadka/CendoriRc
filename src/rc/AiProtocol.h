#ifndef __AIPROTOCOL_H__
#define __AIPROTOCOL_H__

#include <cstdint>

#include "AirIndex.h"

/**
 * @brief AI 모드 환기 프로토콜: 공기질 등급 -> 운전 (전열 / 바이패스 / 내부순환) + 풍량
 *
 * 등급은 AQI 표 그대로: best = 좋음, good = 보통, bad = 나쁨, worst = 매우 나쁨.
 * 실내 CO2 / TVOC / PM2.5 / 온도는 20분 후 예측값, 실내 CO 는 현재값 (안전, 예측 안 함).
 * 값이 없는 항목 (NONE) 은 best 로 본다 - 지금 실외는 온도만 있고 CO / TVOC / CO2 / PM2.5
 * 센서가 없다. 실외 값이 생기면 AiAir 의 o* 만 채우면 된다.
 */
namespace RC {

	enum AiRun : uint8_t {
		AI_HEAT_EXCHANGE = 0,	// 전열환기
		AI_BYPASS,				// 바이패스
		AI_RECIRC				// 내부순환 (= 청정 모드)
	};

	struct AiAir {
		AQI::Level oCo = AQI::NONE, oTvoc = AQI::NONE, oCo2 = AQI::NONE, oPm25 = AQI::NONE;	// 실외
		AQI::Level iCo = AQI::NONE, iTvoc = AQI::NONE, iCo2 = AQI::NONE, iPm25 = AQI::NONE;	// 실내
		bool hasTempDiff = false;
		float tempDiff = 0;		// |실내 - 실외| C. 없으면 전열환기
	};

	struct AiDecision {
		AiRun run = AI_HEAT_EXCHANGE;
		uint8_t volume = 0;		// 0 정지, 1 약, 2 중, 3 강
		const char* why = "";	// 로그용
	};

	AiDecision aiDecide(const AiAir& a);
}

#endif

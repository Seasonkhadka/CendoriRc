#include "AiProtocol.h"

#include "RcConfig.h"

namespace RC {

namespace {

using AQI::BAD;
using AQI::NORMAL;
using AQI::VERY_BAD;

bool best(AQI::Level l) { return l <= AQI::GOOD; }	// 값 없음 포함

// 내부순환 풍량: 실내 PM2.5 worst 강 / bad 중 / good 약 / best 정지
uint8_t recircFan(AQI::Level pm25) {
	if( pm25 == VERY_BAD ) return 3;
	if( pm25 == BAD ) return 2;
	if( pm25 == NORMAL ) return 1;
	return 0;
}

}

AiDecision aiDecide(const AiAir& a) {
	// 온도차 3도 이상: 전열환기, 아니면 바이패스
	const AiRun vent = (!a.hasTempDiff || a.tempDiff >= RC_AI_TEMP_DIFF_C) ? AI_HEAT_EXCHANGE : AI_BYPASS;

	// 1. 실외 CO: 외기를 들이지 않음 (프로토콜에 풍량 없음 -> 실내 PM2.5 풍량)
	if( !best(a.oCo) ) return { AI_RECIRC, recircFan(a.iPm25), "outdoor CO" };

	// 2. 실내 CO: 바이패스 강제
	if( !best(a.iCo) ) return { AI_BYPASS, (uint8_t)(a.iCo == NORMAL ? 2 : 3), "indoor CO" };

	// 3. 실외 TVOC / CO2
	if( !best(a.oTvoc) || !best(a.oCo2) ) return { AI_RECIRC, recircFan(a.iPm25), "outdoor TVOC/CO2" };

	// 4. 실내 가스
	if( a.iTvoc == VERY_BAD || a.iCo2 == VERY_BAD ) return { vent, 3, "indoor TVOC/CO2 worst" };
	if( a.iTvoc == BAD || (RC_AI_CO2_BAD_FAN2 && a.iCo2 == BAD) ) return { vent, 2, "indoor TVOC/CO2 bad" };

	// 5. PM2.5
	if( a.oPm25 == BAD || a.oPm25 == VERY_BAD ) return { AI_RECIRC, recircFan(a.iPm25), "outdoor PM2.5" };
	if( a.iPm25 == VERY_BAD ) return { vent, 3, "indoor PM2.5 worst" };
	if( a.iPm25 == BAD ) return { vent, 2, "indoor PM2.5 bad" };
	if( a.iPm25 == NORMAL ) return { AI_RECIRC, 1, "indoor PM2.5 good" };
	return { AI_HEAT_EXCHANGE, 0, "all best" };
}

}

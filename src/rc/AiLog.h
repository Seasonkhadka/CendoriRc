#ifndef __AILOG_H__
#define __AILOG_H__

#include <cstdint>

#include "AiPredict.h"

/**
 * @brief AI 예측 로그: 1분마다 "kHorizonMin 분 전 예측 ↔ 지금 실제값" 을 flash 에 저장
 *
 * partitions.csv 의 "ailog" 영역 (2 MB) 을 원형 버퍼로 쓴다: 기록 64 바이트, 32,768 개
 * (1분마다 약 22일). 가득 차면 가장 오래된 섹터 (64 개) 부터 지운다. 전원이 꺼져도,
 * 펌웨어를 다시 올려도 남는다 (영역이 그대로인 한).
 *
 * 시리얼 (UART0, 115200, 모니터와 같은 포트) 명령 - 한 줄 입력 후 Enter:
 *   ailog          전체를 CSV 로 출력 (오래된 것부터). 줄마다 "AILOG," 로 시작
 *   ailog N        마지막 N 개만
 *   ailog info     저장 개수 / 용량
 *   ailog clear    전체 삭제
 * 마지막 칸 "ac" = 에어컨 상태: none (연동 안 됨) / off / auto / cool / dry / fan / heat,
 * 빈칸 = 이 칸이 생기기 전 (2026-12-17) 의 기록.
 * 시험 명령 (shot, aim off / aim auto, bl ...) 은 개발용 빌드에만 있다: dev/dev_tools.h
 */
namespace ai_log {

struct Meta {
	bool aiMode = false;
	bool running = false;
	int fan = 0;			// 0~3
	bool bypass = false;
	bool clean = false;
	bool clock = false;		// 아래 날짜 / 시각 유효
	int year = 0, month = 0, day = 0, hour = 0, minute = 0;
};

// 부팅 시 1회: 영역을 찾고 다음 쓸 위치를 정한다. 시리얼 명령 태스크 시작.
void begin();

// ai_predict::sample() 직후, lastCheck().done 일 때.
void append(const ai_predict::Check& c, const Meta& m);

}  // namespace ai_log

#endif

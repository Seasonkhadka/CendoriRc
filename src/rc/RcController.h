#ifndef __RCCONTROLLER_H__
#define __RCCONTROLLER_H__

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "RcDto.h"

/**
 * @brief 룸콘 상태 단일 소유자
 *
 * - UI -> 상태: set*() 이 RcDto 를 바꾸고 다음 응답이 MAIN 에 전달 (직접 송신 없음)
 * - MAIN -> 상태: handleFrame() 이 RcDto 를 갱신하고 UI 태스크에 갱신 요청
 * - 상태 -> MAIN: buildReply() 가 상태 복사본으로 응답 프레임 생성
 * mutex 는 필드 복사/변경 동안만 잡는다 (그리기, I/O 중에는 잡지 않음).
 */
class RcController {
public:
	typedef std::function<void(const RcDto&)> DataCallback;

	static RcController& instance();

	/**
	 * @brief NVS 에서 사용자 설정 로드 - 첫 응답 전에 호출
	 */
	void init();

	/**
	 * @brief 전원 On: 가동 (풍량 0 이면 1) / Off: 정지 (풍량 유지)
	 */
	bool setPowerState(bool powerOn);

	/**
	 * @brief "ventilation", "bypass", "clean", "auto", "ai", "positive", "negative",
	 *        "bypass_positive", "bypass_negative"
	 *        - 모드 비트만 변경. 전원 Off 상태에서는 거부 (구 RC 2.4.1)
	 *        양압 / 음압은 설정점이 없으면 거부 (UI 가 먼저 마법사를 연다)
	 */
	bool setModeState(const std::string& mode);

	/**
	 * @brief 양압 / 음압 설정 마법사 [적용]: 설정점 저장 후 그 모드 시작
	 *        (전원 Off / 잠금이면 저장만). bypassPath: 바이패스 경로로 시작. 계산 결과는 out
	 * @return 모드가 시작되었으면 true
	 */
	bool applyPressureSetup(uint8_t kind, uint8_t room, uint8_t count, bool bypassPath,
				RC::PressureSetup* out = nullptr);

	/**
	 * @brief 음압 가스기기 경고를 보여줌 (한 번만 표시, NVS)
	 */
	void markGasWarned();

	/**
	 * @brief "1" ~ "3" - 풍량만 변경 (정지는 전원 Off)
	 *        자동 / 취침 / 양압 / 음압 중에는 거부 (구 RC 2.6.1, 2.3.6)
	 */
	bool setVolumeState(const std::string& volume);

	/**
	 * @brief B5 Data1 ID (1~99, 값 그대로 98 -> 0x62)
	 */
	bool setDeviceId(int id);

	/**
	 * @brief 구 RC 예약 순서: "start_reserve_X", "stop_reserve_X" (X: 분, 10분 단위, 10~1440),
	 *        "sleep" (취침, 항상 약풍), "cancel" (예약/취침 취소)
	 */
	bool setReservationState(const std::string& reservation);

	/**
	 * @brief 전열 VSP 전압 설정 (V, 0.05V 단위 "2.45"). 0.5V < 값 < 5.5V
	 */
	bool setVspSetting(const std::string& exhstH, const std::string& exhstM, const std::string& exhstL,
				const std::string& airSplH, const std::string& airSplM, const std::string& airSplL);

	/**
	 * @brief 바이패스 VSP 전압 설정 (형식 동일, C5 mode 3/4 로 전송)
	 */
	bool setVspBypassSetting(const std::string& exhstH, const std::string& exhstM, const std::string& exhstL,
				const std::string& airSplH, const std::string& airSplM, const std::string& airSplL);

	/**
	 * @brief 필터 초기화 - 필터시간을 초기값으로 (B5 Data2 = 5)
	 */
	bool setFilterReset();

	/**
	 * @brief 필터 초기값 설정 (x100h, 1~99) 후 MAIN 에 전송
	 */
	bool setFilterInitial(int x100);

	/**
	 * @brief "exhaust", "supply", "sleep", "heater", "lock", "clean", "dust"
	 */
	bool setFunctionState(const std::string& func, bool on);

	/**
	 * @brief UI 갱신용 - UI 태스크에서만 호출됨
	 */
	void setDataCallback(DataCallback callback);

	/**
	 * @brief 룸콘 자체 센서 최신값 (B6/B7/B8 응답용)
	 */
	void setLocalSensors(const RC::SensorCache& sensor);

	/**
	 * @brief AI 모드용 20분 후 예측값 (1분마다). AI 모드면 프로토콜로 모드 / 풍량 결정
	 */
	void setAiForecast(const RC::AiForecast& f);

	/**
	 * @brief 현재 상태 복사본
	 */
	RcDto getState();
	// 가동/정지 예약 남은 분 (화면 카운트다운용). 예약이 없으면 -1.
	int reserveLeftMin();
	// 취침모드 남은 분 (8시간부터 카운트다운), -1 = 취침 아님
	int sleepLeftMin();
	// 취침이 끝났으면 한 번 true (8시간 끝, 청정/자동/AI 로 바꿈): "취침 모드가 종료되었습니다"
	bool takeSleepEnded();
	// 예약 때문에 화면을 켜야 하면 1, 꺼야 하면 2, 어둡게 3 (한 번만 반환), 아니면 0.
	// 가동예약 설정 → 어둡게, 가동예약 실행 → 켬, 정지예약 실행 → 끔.
	int takeScreenRequest();

	/**
	 * @brief 룸콘 자체 센서 최신값 복사본 (RS-485 응답용)
	 */
	RC::SensorCache getSensors();

	/**
	 * @brief UI 태스크 루프에서 호출: 갱신 요청 처리, 링크 상태, NVS 지연 저장
	 */
	void uiTick();

	/**
	 * @brief PLC 수신 프레임 처리 (체크섬 확인 완료)
	 */
	void handleFrame(const uint8_t frame[6]);

	/**
	 * @brief header 에 대한 응답 생성. 응답 없으면 false
	 */
	bool buildReply(uint8_t header, uint8_t out[6]);

private:
	enum ReserveState { RESV_NONE = 0, RESV_ARMED };	// ARMED: 모드 B5 를 보낸 뒤 시간 프레임 큐에 넣기
	// 사용자 명령 프레임 (D5 응답 자리에 보냄). 큐 순서 = 사용자가 한 순서.
	enum TxCmd {
		TX_CTRL = 0,		// B5 + 제어 FLAG (전원, 모드, 풍량, 잠금 ...)
		TX_VSP_EXH,			// C5 전열 배기
		TX_VSP_SUP,			// C5 전열 급기
		TX_VSP_BP_EXH,		// C5 바이패스 배기
		TX_VSP_BP_SUP,		// C5 바이패스 급기
		TX_RESV,			// B5 예약 시간
		TX_FILTER,			// B5 필터
		TX_FUNC,			// B5 Function (급기/배기 단독, 취침 ...)
		TX_CMD_COUNT
	};

	RcController();

	// 아래 함수들은 mutex 잡은 상태에서 호출
	bool lockedOut(bool unlocking) const;
	void markLocalChange();
	bool setVsp(bool bypass, const std::string* volts);
	// 명령을 큐 끝에 넣음 (이미 있으면 자리 유지 - 보낼 때 최신 값으로 만듦)
	void queueTx(uint8_t cmd);
	void dropTx(uint8_t cmd);	// 큐에서 뺌 (예약 취소 등)
	void queueVspSet(bool bypass);	// 그 세트의 배기 + 급기 C5
	bool evaluateAuto();		// 자동 모드 결과 갱신 (Table 4), 바뀌면 true
	bool evaluateAi();			// AI 모드 결과 갱신 (AiProtocol), 바뀌면 true
	bool evaluatePressureBoost();	// 양압/음압 CO2 부스트 갱신, 바뀌면 true
	void syncPressureVsp(bool force);	// MAIN 전열 VSP 표: 양압/음압 표 <-> 원래 표 (C5 대기)

	void countFilterTime();				// UI 태스크: RC 자체 필터 사용시간 (분)
	// 가동/정지 예약: RC 가 직접 분 단위로 카운트 (프로토콜 시간 단위는 1시간이라
	// 10분 예약을 MAIN 이 정확히 지킬 수 없음). 남은 분은 NVS 에 저장 (정전 대비).
	void armReserve(uint16_t minutes);	// mutex 잡은 상태
	void tickReserve();					// UI 태스크
	void tickSleep();					// UI 태스크: 취침 8시간 카운트, 끝나면 해제
	void saveReserveLeft(uint16_t minutes);
	uint16_t loadReserveLeft();
	void saveFilterMinutes(uint32_t minutes);
	uint32_t loadFilterMinutes();

	void notifyUi();		// UI 갱신 요청만 등록 (어느 태스크에서든 호출 가능)
	void dispatchUi();		// UI 태스크: 상태 복사 후 콜백
	void saveSettings(const RcDto& dto, uint8_t vspSkew);
	bool loadSettings(RcDto& dto, uint8_t& vspSkew);

	SemaphoreHandle_t m_mutex;
	RcDto m_dto;
	RC::SensorCache m_sensor;
	DataCallback m_callback;

	uint8_t m_txq[TX_CMD_COUNT];	// 보낼 명령 (TxCmd), 앞에서부터 하나씩 - 같은 명령은 한 번만
	uint8_t m_txqLen = 0;
	uint8_t m_resvState;		// ReserveState
	uint8_t m_resvSel;			// B5_RUN_RSV_TM / B5_STOP_RSV_TM
	uint8_t m_vspSkew;			// MAIN 에 양압/음압 표가 있는 VSP 세트: 0 없음, 1 전열, 2 바이패스 (NVS 저장, 정전 후 복구용)
	uint32_t m_co2HighMs;		// CO2 > 부스트 기준 시작 시각 (0: 아님)
	bool m_autoValid = false;		// 자동 결과 계산됨 (자동 진입 시 false -> 즉시 계산)
	RC::AiForecast m_aiForecast;	// 20분 후 예측 (없는 값은 현재 센서값)
	uint32_t m_aiChangedMs = 0;		// 마지막 AI 결과 변경 시각
	uint32_t m_autoChangedMs = 0;	// 마지막 자동 결과 변경 시각
	uint32_t m_co2LowMs;		// CO2 < 해제 기준 시작 시각 (0: 아님)
	bool m_nvsDirty;
	uint32_t m_lastChangeMs;

	std::atomic<bool> m_refreshPending;
	bool m_linkLost;

	bool m_resvActive = false;		// RC 예약 카운트 중
	bool m_resvStart = false;		// true 가동예약 / false 정지예약
	uint8_t m_resvFired = 0;		// takeScreenRequest 용: 1 켬 / 2 끔 / 3 어둡게
	uint16_t m_resvMin = 0;			// 사용자가 고른 예약 시간 (분, 화면 표시용)
	uint32_t m_resvDueMs = 0;		// 예약 실행 시각 (millis)
	bool m_sleepActive = false;		// 취침 카운트 중
	uint32_t m_sleepDueMs = 0;		// 취침 해제 시각 (millis)
	int m_sleepShownMin = -1;		// 화면에 마지막으로 알린 남은 분
	bool m_sleepEnded = false;		// 화면 알림 대기 (takeSleepEnded)
	uint16_t m_resvSavedMin = 0;	// NVS 에 마지막으로 저장한 남은 분

	uint32_t m_filterTickMs;	// countFilterTime 마지막 호출 시각
	uint32_t m_filterRunMs;		// 아직 1분이 안 된 사용시간 (ms)
};

// ---- PLC 계층 연결 (plc_protocol 에서 호출) ----

// 유효한 프레임 수신 시 호출 (복호화 + 체크섬 확인 완료, 6바이트)
void onPlcFrame(const uint8_t frame[6]);

// 응답 시점(MAIN 프레임 후 140 ms)에 호출 - 보낼 6바이트를 채워서 true 반환
bool onPlcReplyDue(uint8_t header, uint8_t out[6]);

#endif

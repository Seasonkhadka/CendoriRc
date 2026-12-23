#pragma once

/*
 * TEMP 로그 확인용 와이파이 (임시) — src/net/AimWifiLog.cpp
 *
 * 시리얼을 못 꽂을 때 AIM 모드 쓰기/읽기만 RAM에 모아 둔다.
 * Wi-Fi STA가 붙으면 http://<IP>:8080/aimlog  (같은 망 휴대폰/PC).
 * 재부팅하면 지워진다. 끝나면 AimConfig.h AIM_WIFI_LOG 0.
 */
namespace AimWifiLog {

void add(const char *fmt, ...);
// staUp: IP 받은 STA. ip는 안내 출력용 (mutex 밖에서 복사한 값).
void tick(bool staUp, const char *ip);

}  // namespace AimWifiLog

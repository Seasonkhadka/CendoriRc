#include "AimWifiLog.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "aim/AimConfig.h"

#if AIM_WIFI_LOG

namespace {

constexpr int kCap = 96;
constexpr int kLine = 160;

char s_line[kCap][kLine];
int s_next = 0;
int s_count = 0;
SemaphoreHandle_t s_mu = nullptr;
httpd_handle_t s_server = nullptr;
char s_ip[16] = {};
uint32_t s_failMs = 0;
bool s_announced = false;

uint32_t nowMs() { return (uint32_t)(esp_timer_get_time() / 1000); }

void ensureMu() {
  if (!s_mu) s_mu = xSemaphoreCreateMutex();
}

void copyLine(int i, char *out, size_t n) {
  const int idx = (s_next - s_count + i + kCap) % kCap;
  snprintf(out, n, "%s", s_line[idx]);
}

esp_err_t handleAimlog(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/plain; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");

  char hdr[320];
  int n = 0;
  ensureMu();
  xSemaphoreTake(s_mu, portMAX_DELAY);
  n = s_count;
  xSemaphoreGive(s_mu);

  snprintf(hdr, sizeof(hdr),
           "# TEMP 로그 확인용 와이파이 (임시) AIM_WIFI_LOG\n"
           "# http://%s:%d/aimlog\n"
           "# shown=화면 값  reg=AIM이 읽은 모드  want=패드로 보낸 모드\n"
           "# RAM %d/%d줄. 재부팅하면 없음.\n\n",
           s_ip[0] ? s_ip : "-", AIM_WIFI_LOG_PORT, n, kCap);
  httpd_resp_sendstr_chunk(req, hdr);

  char line[kLine + 4];
  for (int i = 0; i < n; i++) {
    xSemaphoreTake(s_mu, portMAX_DELAY);
    copyLine(i, line, kLine);
    xSemaphoreGive(s_mu);
    httpd_resp_sendstr_chunk(req, line);
    httpd_resp_sendstr_chunk(req, "\n");
  }
  httpd_resp_sendstr_chunk(req, nullptr);
  return ESP_OK;
}

esp_err_t handleRoot(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  char page[512];
  snprintf(page, sizeof(page),
           "<!DOCTYPE html><meta charset=utf-8>"
           "<title>TEMP AIM log</title>"
           "<body style='font-family:sans-serif;padding:16px'>"
           "<p>임시 로그 확인용 와이파이</p>"
           "<p><a href='/aimlog'>/aimlog</a></p>"
           "<p>http://%s:%d/aimlog</p>"
           "</body>",
           s_ip[0] ? s_ip : "-", AIM_WIFI_LOG_PORT);
  return httpd_resp_send(req, page, HTTPD_RESP_USE_STRLEN);
}

bool startServer() {
  if (s_server) return true;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port = AIM_WIFI_LOG_PORT;
  cfg.ctrl_port = AIM_WIFI_LOG_PORT + 1;
  cfg.lru_purge_enable = true;
  cfg.max_open_sockets = 3;
  if (httpd_start(&s_server, &cfg) != ESP_OK) {
    s_server = nullptr;
    return false;
  }
  httpd_uri_t root = {};
  root.uri = "/";
  root.method = HTTP_GET;
  root.handler = handleRoot;
  httpd_register_uri_handler(s_server, &root);
  httpd_uri_t log = {};
  log.uri = "/aimlog";
  log.method = HTTP_GET;
  log.handler = handleAimlog;
  httpd_register_uri_handler(s_server, &log);
  return true;
}

void stopServer() {
  if (!s_server) return;
  httpd_stop(s_server);
  s_server = nullptr;
  s_announced = false;
}

}  // namespace

namespace AimWifiLog {

void add(const char *fmt, ...) {
  ensureMu();
  char tmp[kLine];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  xSemaphoreTake(s_mu, portMAX_DELAY);
  snprintf(s_line[s_next], kLine, "%s", tmp);
  s_next = (s_next + 1) % kCap;
  if (s_count < kCap) s_count++;
  xSemaphoreGive(s_mu);
}

void tick(bool staUp, const char *ip) {
  if (ip && ip[0]) snprintf(s_ip, sizeof(s_ip), "%s", ip);
  if (!staUp) {
    stopServer();
    return;
  }
  if (s_server) return;
  const uint32_t now = nowMs();
  if (s_failMs && now - s_failMs < 5000) return;
  if (!startServer()) {
    s_failMs = now;
    printf("[WLOG] TEMP Wi-Fi log: port %d failed\n", AIM_WIFI_LOG_PORT);
    return;
  }
  s_failMs = 0;
  if (!s_announced) {
    s_announced = true;
    printf("[WLOG] TEMP 로그 확인용 와이파이 http://%s:%d/aimlog\n", s_ip[0] ? s_ip : "-", AIM_WIFI_LOG_PORT);
    add("%lu wifi log up http://%s:%d/aimlog", (unsigned long)now, s_ip[0] ? s_ip : "-", AIM_WIFI_LOG_PORT);
  }
}

}  // namespace AimWifiLog

#else

namespace AimWifiLog {
void add(const char *, ...) {}
void tick(bool, const char *) {}
}  // namespace AimWifiLog

#endif

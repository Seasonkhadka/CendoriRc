/*
 * Sensors on the I2C bus (SDA 40, SCL 41) and the CO analog input.
 *   SHT40   0x44  temperature / humidity
 *   SGP40   0x59  VOC (Sensirion VOC Index)
 *   SCD40   0x62  CO2 ppm (0x64 also tried)
 *   MCP7940 0x6F  RTC
 *   PM2012  0x28  PM1.0 / PM2.5 / PM10
 *
 * poll(): call every loop(). Reads at most one sensor per call, each on its
 * own interval; returns true when a value changed.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

namespace sensors {

void init(int coAdcPin);
bool poll();

// Each getX() is valid once hasX() is true.
bool hasTemp();
float getTempC();
float getHumidityPct();

bool hasCo2();
int getCo2Ppm();

bool hasVocRaw();
int getVocIndex();  // 1-500, 100 = normal
int getTvocUg();    // ug/m3: sent to the ERV (B6 / D9) and used for the AQI
int getTvocPpb();   // ppb: shown on the dashboards

bool hasRtc();
// Sets the RTC (24 h, local) and re-reads it. Same task as poll(); false if no RTC.
bool setRtcTime(int year, int month, int day, int hour, int minute, int second);
int getHour24();
int getMinute();
int getDay();
int getMonth();
int getYear();

bool hasCo();
int getCoMilliVolts();  // filtered sensor mV (log)
float getCoPpm();       // valid after warm-up

bool hasPm();
int getPm1Ug();
int getPm25Ug();
int getPm10Ug();

} // namespace sensors

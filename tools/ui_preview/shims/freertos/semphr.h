#pragma once
#include "FreeRTOS.h"

typedef void *SemaphoreHandle_t;
static inline int xSemaphoreTake(SemaphoreHandle_t, TickType_t) { return 1; }
static inline int xSemaphoreGive(SemaphoreHandle_t) { return 1; }

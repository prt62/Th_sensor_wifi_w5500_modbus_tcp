#pragma once
#include "FreeRTOS.h"
SemaphoreHandle_t xSemaphoreCreateMutex(); int xSemaphoreTake(SemaphoreHandle_t, uint32_t); int xSemaphoreGive(SemaphoreHandle_t);

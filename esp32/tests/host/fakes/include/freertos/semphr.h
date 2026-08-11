#pragma once

#include "freertos/FreeRTOS.h"

typedef struct {
    bool available;
} StaticSemaphore_t;

typedef StaticSemaphore_t *SemaphoreHandle_t;

SemaphoreHandle_t xSemaphoreCreateMutexStatic(
    StaticSemaphore_t *storage);
BaseType_t xSemaphoreTake(
    SemaphoreHandle_t semaphore, TickType_t ticks_to_wait);
BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore);
void vSemaphoreDelete(SemaphoreHandle_t semaphore);

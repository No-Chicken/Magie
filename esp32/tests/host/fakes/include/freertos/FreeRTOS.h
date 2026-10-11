#pragma once
#include <stdint.h>
#include <stddef.h>
#include "portmacro.h"
typedef void *SemaphoreHandle_t;
typedef void *TaskHandle_t;
typedef void *QueueHandle_t;
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned UBaseType_t;
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(n) (n)
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define configMAX_PRIORITIES 25

typedef struct { _Alignas(16) unsigned char bytes[128]; } StaticSemaphore_t;

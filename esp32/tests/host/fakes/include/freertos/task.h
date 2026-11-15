#pragma once
#include "FreeRTOS.h"
#include <stdint.h>
typedef uint8_t StackType_t;
typedef struct {unsigned reserved;} StaticTask_t;
typedef enum {eRunning,eSuspended} eTaskState;
TaskHandle_t xTaskGetCurrentTaskHandle(void);
TaskHandle_t xTaskCreateStaticPinnedToCore(void (*)(void *),const char *,unsigned,void *,unsigned,StackType_t *,StaticTask_t *,int);
eTaskState eTaskGetState(TaskHandle_t);
void vTaskSuspend(TaskHandle_t);
void vTaskDelete(TaskHandle_t);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t);
void vTaskDelay(unsigned);
BaseType_t xTaskCreateWithCaps(void (*)(void *),const char *,unsigned,void *,unsigned,TaskHandle_t *,unsigned);
BaseType_t xTaskCreate(void (*)(void *),const char *,unsigned,void *,unsigned,void *);

uint32_t ulTaskNotifyTake(BaseType_t,TickType_t);
BaseType_t xTaskNotifyGive(TaskHandle_t);
void vTaskNotifyGiveFromISR(TaskHandle_t,BaseType_t *);

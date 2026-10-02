#pragma once
void vSemaphoreDelete(int mutex);
typedef int SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
int xSemaphoreTake(SemaphoreHandle_t mutex,int ticks);
int xSemaphoreGive(SemaphoreHandle_t mutex);

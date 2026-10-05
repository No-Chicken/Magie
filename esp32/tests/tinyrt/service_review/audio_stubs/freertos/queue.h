#pragma once
#include "FreeRTOS.h"
typedef struct fake_queue *QueueHandle_t;
QueueHandle_t xQueueCreate(unsigned,unsigned);
int xQueueSend(QueueHandle_t,const void *,int);
int xQueueReceive(QueueHandle_t,void *,int);
void vQueueDelete(QueueHandle_t);

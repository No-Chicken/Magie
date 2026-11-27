#pragma once
#include "svc_apps_mic.h"

int32_t svc_apps_mic_open(uint32_t rate, uint32_t flags);
void svc_apps_mic_guest_allowed(bool allowed);
int32_t svc_apps_mic_read(void *dst, uint32_t length);
int32_t svc_apps_mic_features(void *dst, uint32_t length);
int32_t svc_apps_mic_gain(int32_t db);
int32_t svc_apps_mic_close(void);
bool svc_apps_mic_take_level(int32_t out[3]);

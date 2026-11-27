#pragma once
#include "svc_ota.h"
#include "ble_ota.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c); exit(1); } } while(0)
extern bool enabled,app_owns;
extern unsigned opens,closes,pairs,usb_opens;
extern esp_err_t open_error,pair_error,close_error;
extern ble_ota_security_status_t fake_security;

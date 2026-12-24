#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "svc_ota.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); exit(1); } } while(0)
extern int lock_depth,commits,open_error,set_error,commit_error;
extern char stored[16];
extern bool have_stored,write_then_fail;
extern int stored_brightness,stored_volume;
extern int32_t stored_actions,stored_transport,stored_charge_screen,stored_lock_timeout;
extern bool have_actions,have_transport,have_charge_screen,have_lock_timeout;
extern bool have_screen_off;
extern int32_t stored_screen_off;
extern bool have_wallpaper_index;
extern int32_t stored_wallpaper_index;
extern svc_ota_state_t ota_state;
extern esp_err_t brightness_error;
extern int applied_brightness,boot_confirmations;
void fake_settings_reset(void);
void fake_settings_fire_timer(void);

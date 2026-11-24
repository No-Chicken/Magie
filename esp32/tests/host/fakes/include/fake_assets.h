#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "svc_assets.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
extern uint8_t flash_bytes[65536];
extern int lock_depth,posted,fail_erase;
extern bool require_directory_lock, interrupt_directory_erase;
void fake_assets_reset(void);

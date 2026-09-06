#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "codex_usage_model.h"

size_t codex_usage_demo_count(void);
const char *codex_usage_demo_name(size_t index);
bool codex_usage_demo_get(size_t index, codex_usage_snapshot_t *output);

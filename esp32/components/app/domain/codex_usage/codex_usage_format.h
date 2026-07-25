#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CODEX_USAGE_TOKEN_TEXT_CAPACITY 16U

bool codex_usage_format_tokens(uint64_t tokens,
                               char *buffer,
                               size_t buffer_capacity);

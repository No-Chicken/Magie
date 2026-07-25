#include "codex_usage_format.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static uint64_t rounded_ratio(uint64_t value,
                              uint64_t multiplier,
                              uint64_t divisor)
{
    return (value * multiplier + divisor / 2U) / divisor;
}

static int format_scaled(char *output, size_t output_capacity,
                         uint64_t value, uint64_t unit, char suffix)
{
    const uint64_t hundredths = rounded_ratio(value, 100U, unit);
    if (hundredths < 1000U) {
        return snprintf(output, output_capacity,
                        "%" PRIu64 ".%02" PRIu64 "%c",
                        hundredths / 100U, hundredths % 100U, suffix);
    }
    const uint64_t tenths = rounded_ratio(value, 10U, unit);
    if (tenths < 1000U) {
        return snprintf(output, output_capacity,
                        "%" PRIu64 ".%" PRIu64 "%c",
                        tenths / 10U, tenths % 10U, suffix);
    }
    return snprintf(output, output_capacity, "%" PRIu64 "%c",
                    rounded_ratio(value, 1U, unit), suffix);
}

bool codex_usage_format_tokens(uint64_t tokens,
                               char *buffer,
                               size_t buffer_capacity)
{
    char formatted[CODEX_USAGE_TOKEN_TEXT_CAPACITY];
    int length;
    if (buffer == NULL || buffer_capacity == 0U) {
        return false;
    }
    if (tokens < UINT64_C(1000)) {
        length = snprintf(formatted, sizeof(formatted), "%" PRIu64, tokens);
    } else if (tokens < UINT64_C(999500)) {
        length = format_scaled(formatted, sizeof(formatted), tokens,
                               UINT64_C(1000), 'K');
    } else if (tokens < UINT64_C(999500000)) {
        length = format_scaled(formatted, sizeof(formatted), tokens,
                               UINT64_C(1000000), 'M');
    } else if (tokens < UINT64_C(9995000000)) {
        length = format_scaled(formatted, sizeof(formatted), tokens,
                               UINT64_C(1000000000), 'B');
    } else {
        length = snprintf(formatted, sizeof(formatted), ">9.99B");
    }
    if (length < 0 || (size_t)length >= sizeof(formatted) ||
        (size_t)length + 1U > buffer_capacity) {
        return false;
    }
    memcpy(buffer, formatted, (size_t)length + 1U);
    return true;
}

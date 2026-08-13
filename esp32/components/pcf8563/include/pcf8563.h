/*
 * PCF8563 real-time clock, on the new-style I2C master bus.
 *
 * Written locally because nothing in the component registry fits: esp-idf-lib's
 * driver needs the legacy i2cdev layer, zorxx/rtci2c insists on creating its own
 * bus (we share one with five other chips), and lewisxhe/sensorlib is a 62 MB
 * C++ tree. The chip only needs a hundred lines anyway.
 *
 * Alarm and timer interrupts are deliberately not implemented: on this board the
 * PCF8563's INT pin carries no net, so nothing could observe them.
 */
#pragma once

#include <stdbool.h>
#include <time.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Default 7-bit address. The PCF8563 has no address pins. */
#define PCF8563_I2C_ADDR  (0x51)

/** @brief Opaque device handle. */
typedef struct pcf8563_t *pcf8563_handle_t;

/**
 * @brief Attach to a PCF8563 on an already-initialized I2C master bus.
 *
 * Does not write to the chip, so it cannot tell a missing part from a present
 * one -- call pcf8563_is_valid() or pcf8563_get_time() to find out.
 *
 * @param bus           an open i2c_master_bus_handle_t
 * @param addr          7-bit address, normally PCF8563_I2C_ADDR
 * @param scl_speed_hz  bus speed for this device
 * @param[out] out      receives the handle
 */
esp_err_t pcf8563_create(i2c_master_bus_handle_t bus, uint8_t addr,
                         uint32_t scl_speed_hz, pcf8563_handle_t *out);

/** @brief Detach and free. Safe to call with NULL. */
esp_err_t pcf8563_delete(pcf8563_handle_t handle);

/**
 * @brief Read the current time.
 *
 * Only tm_sec/min/hour/mday/mon/year/wday are filled; tm_yday and tm_isdst are
 * zeroed. The returned time is meaningless if pcf8563_is_valid() says the
 * oscillator has stopped -- this function does not check that for you, so that
 * a caller can still see what the chip holds.
 *
 * Years are represented as 2000..2099 (see pcf8563_set_time()).
 */
esp_err_t pcf8563_get_time(pcf8563_handle_t handle, struct tm *out);

/**
 * @brief Write the time, stopping the counter chain for the duration.
 *
 * The chip stores a two-digit year plus a one-bit century flag whose meaning is
 * left to software by the datasheet. This driver picks the simplest workable
 * convention: the flag is always written as 0 and ignored on read, so the
 * representable range is 2000-01-01 .. 2099-12-31. Anything outside that is
 * rejected with ESP_ERR_INVALID_ARG.
 *
 * Writing also clears the voltage-low flag, so pcf8563_is_valid() reports true
 * afterwards until the chip next loses power.
 */
esp_err_t pcf8563_set_time(pcf8563_handle_t handle, const struct tm *in);

/**
 * @brief Read the voltage-low flag: false means the time cannot be trusted.
 *
 * The chip sets VL whenever its supply has dropped low enough that the
 * oscillator may have stopped, and only a write clears it. So false means
 * "never set, or lost power since it was" -- which on first boot is the normal
 * state, not a fault.
 */
esp_err_t pcf8563_is_valid(pcf8563_handle_t handle, bool *valid);

#ifdef __cplusplus
}
#endif

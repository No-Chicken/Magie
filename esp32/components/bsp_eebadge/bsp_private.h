/*
 * BSP-internal API. NOT part of the public interface: only files inside
 * components/bsp_eebadge may include this. Exists so the peripheral wrappers
 * and bsp_selftest.c can reach the shared bus and the panel state without
 * exposing either to callers above the BSP.
 */
#pragma once

#include <stdbool.h>

#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The shared I2C bus handle, or NULL if not initialized yet. */
i2c_master_bus_handle_t bsp_priv_i2c_bus(void);

/** @brief Bring up the shared I2C bus if it is not already up. */
esp_err_t bsp_priv_i2c_init(void);

/** @brief True once the panel and its IO handle are both initialized. */
bool bsp_priv_display_ready(void);

#ifdef __cplusplus
}
#endif

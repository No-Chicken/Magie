/*
 * Board selector — includes the board.h chosen by Kconfig.
 * Add a new board by adding a boards/<name>/board.h and a case here + a
 * Kconfig choice entry. Defaults to eebadge_s3 when Kconfig is absent.
 */
#pragma once

#include "sdkconfig.h"

#if defined(CONFIG_EEBADGE_BOARD_EEBADGE_S3)
#include "eebadge_s3/board.h"
#elif defined(CONFIG_EEBADGE_BOARD_EEBADGE_V1)
#include "eebadge_v1/board.h"
#else
/* No board selected (e.g. Kconfig not yet processed): default to eebadge_v1. */
#include "eebadge_v1/board.h"
#endif

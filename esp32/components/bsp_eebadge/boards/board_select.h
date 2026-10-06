/*
 * 板型选择器 —— include 由 Kconfig 选中的那个 board.h。
 * 加一块新板子：加一个 boards/<名字>/board.h，在这里加一个分支，再在 Kconfig 里加一个
 * choice 项。没有 Kconfig 时默认用 eebadge_v1。
 */
#pragma once

#include "sdkconfig.h"

#if defined(CONFIG_EEBADGE_BOARD_EEBADGE_S31_V2)
#include "eebadge_s31_v2/board.h"
#elif defined(CONFIG_EEBADGE_BOARD_EEBADGE_S3)
#include "eebadge_s3/board.h"
#elif defined(CONFIG_EEBADGE_BOARD_EEBADGE_V1)
#include "eebadge_v1/board.h"
#else
/* 没有选中任何板型（比如 Kconfig 还没处理）：默认 eebadge_v1。 */
#include "eebadge_v1/board.h"
#endif

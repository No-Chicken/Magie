#pragma once

#include "sdkconfig.h"

#if !defined(CONFIG_EEBADGE_BOARD_EEBADGE_S31_V2)
#error "Magie firmware requires the S31 V2 board"
#endif
#include "eebadge_s31_v2/board.h"

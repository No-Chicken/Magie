#pragma once

#include "sdkconfig.h"

#if !defined(CONFIG_MAGIE_BOARD_S31_V2)
#error "Magie firmware requires the S31 V2 board"
#endif
#include "magie_s31_v2/board.h"

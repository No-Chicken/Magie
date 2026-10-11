#include "fake_ota.h"
int64_t esp_timer_get_time(void) {return atomic_fetch_add(&test_clock,1);}

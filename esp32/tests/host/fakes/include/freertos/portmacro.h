#pragma once
#include <stdatomic.h>
typedef struct { atomic_flag flag; } portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED { ATOMIC_FLAG_INIT }
#ifdef FAKE_CRITICAL_OBSERVER
void fake_port_critical_enter(void *);
void fake_port_critical_exit(void *);
#define portENTER_CRITICAL(mux) fake_port_critical_enter(mux)
#define portEXIT_CRITICAL(mux) fake_port_critical_exit(mux)
#else
static inline void fake_port_enter(portMUX_TYPE *mux) {
    while (atomic_flag_test_and_set_explicit(&mux->flag, memory_order_acquire)) { }
}
static inline void fake_port_exit(portMUX_TYPE *mux) {
    atomic_flag_clear_explicit(&mux->flag, memory_order_release);
}
#define portENTER_CRITICAL(mux) fake_port_enter(mux)
#define portEXIT_CRITICAL(mux) fake_port_exit(mux)
#endif

#define portYIELD_FROM_ISR() ((void)0)

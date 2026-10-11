/* 主机测试使用真实互斥锁，让跨线程服务测试也能检测丢失更新。 */
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
typedef SRWLOCK portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED SRWLOCK_INIT
#define portENTER_CRITICAL(mux) AcquireSRWLockExclusive(mux)
#define portEXIT_CRITICAL(mux) ReleaseSRWLockExclusive(mux)

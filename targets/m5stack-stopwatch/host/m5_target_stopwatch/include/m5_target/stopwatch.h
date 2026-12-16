/* SPDX-License-Identifier: MIT */
#pragma once

#include "m5_stopwatch/bsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Returns the initialized StopWatch BSP handles after board bring-up. */
m5_stopwatch_handles_t *m5_target_stopwatch_handles(void);

/** Internal: called by StopWatch host main.c after `m5_stopwatch_init`. */
void m5_target_stopwatch_set_handles(m5_stopwatch_handles_t *handles);

#ifdef __cplusplus
}
#endif

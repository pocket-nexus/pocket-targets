/* SPDX-License-Identifier: MIT */
#pragma once

#include "m5_papers3/bsp.h"
#include "m5_target/epd_display.h"

#ifdef __cplusplus
extern "C" {
#endif

void m5_target_papers3_set_handles(m5_papers3_handles_t *handles);
m5_papers3_handles_t *m5_target_papers3_handles(void);

void m5_target_papers3_set_display(m5_papers3_epd_display_t *display);
m5_papers3_epd_display_t *m5_target_papers3_display(void);

#ifdef __cplusplus
}
#endif

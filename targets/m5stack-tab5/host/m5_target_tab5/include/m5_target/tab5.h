/* SPDX-License-Identifier: MIT */
#pragma once

#include "esp_lcd_touch.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Returns the initialized Tab5 touch handle after board bring-up. */
esp_lcd_touch_handle_t m5_target_tab5_touch(void);

/** Returns the detected Tab5 panel IC name (e.g. "ST7121" or "ILI9881C"). */
const char *m5_target_tab5_panel_name(void);

/** Internal: called by Tab5 host main.c after display/touch bring-up. */
void m5_target_tab5_set_handles(esp_lcd_touch_handle_t touch,
                                const char *panel_name);

#ifdef __cplusplus
}
#endif

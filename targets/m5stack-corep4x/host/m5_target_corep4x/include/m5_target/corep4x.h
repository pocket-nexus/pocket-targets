/* SPDX-License-Identifier: MIT */
#pragma once

#include "esp_lcd_touch.h"
#include "m5_corep4x/bsp.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Returns the initialized CoreP4X display handle after board bring-up. */
m5_corep4x_display_t *m5_target_corep4x_display(void);

/** Returns the initialized CoreP4X touch handle (may be NULL if absent). */
esp_lcd_touch_handle_t m5_target_corep4x_touch(void);

/** Reads up to `max` rotated logical contacts from the last `esp_lcd_touch_read_data`. */
size_t m5_target_corep4x_contacts(uint16_t *xs, uint16_t *ys, size_t max);

/** Internal: called by CoreP4X host main.c after display/touch bring-up. */
void m5_target_corep4x_set_handles(m5_corep4x_display_t *display,
                                   esp_lcd_touch_handle_t touch);

#ifdef __cplusplus
}
#endif

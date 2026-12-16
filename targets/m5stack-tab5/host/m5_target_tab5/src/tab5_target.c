/* SPDX-License-Identifier: MIT */
#include "m5_target/tab5.h"

static esp_lcd_touch_handle_t s_touch;
static const char *s_panel_name = "";

void m5_target_tab5_set_handles(esp_lcd_touch_handle_t touch,
                                const char *panel_name) {
  s_touch = touch;
  s_panel_name = panel_name ? panel_name : "";
}

esp_lcd_touch_handle_t m5_target_tab5_touch(void) { return s_touch; }

const char *m5_target_tab5_panel_name(void) { return s_panel_name; }

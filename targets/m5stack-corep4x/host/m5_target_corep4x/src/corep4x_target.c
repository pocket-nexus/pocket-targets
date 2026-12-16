/* SPDX-License-Identifier: MIT */
#include "m5_target/corep4x.h"

static m5_corep4x_display_t *s_display;
static esp_lcd_touch_handle_t s_touch;

void m5_target_corep4x_set_handles(m5_corep4x_display_t *display,
                                   esp_lcd_touch_handle_t touch) {
  s_display = display;
  s_touch = touch;
}

m5_corep4x_display_t *m5_target_corep4x_display(void) { return s_display; }

esp_lcd_touch_handle_t m5_target_corep4x_touch(void) { return s_touch; }

size_t m5_target_corep4x_contacts(uint16_t *xs, uint16_t *ys, size_t max) {
  if (!s_touch || !xs || !ys || max == 0)
    return 0;
  esp_lcd_touch_point_data_t points[5];
  const uint8_t want = max > 5 ? 5 : (uint8_t)max;
  uint8_t count = 0;
  if (esp_lcd_touch_get_data(s_touch, points, &count, want) != ESP_OK ||
      count == 0)
    return 0;
  for (uint8_t i = 0; i < count; i++) {
    /* Net mapping matches M5CoreP4X-UserDemo (driver mirror + 180-deg rotation). */
    xs[i] = points[i].x > 0 ? (uint16_t)(points[i].x - 1) : 0;
    ys[i] = points[i].y > 0 ? (uint16_t)(points[i].y - 1) : 0;
    if (xs[i] >= M5_COREP4X_LCD_WIDTH)
      xs[i] = M5_COREP4X_LCD_WIDTH - 1;
    if (ys[i] >= M5_COREP4X_LCD_HEIGHT)
      ys[i] = M5_COREP4X_LCD_HEIGHT - 1;
  }
  return count;
}

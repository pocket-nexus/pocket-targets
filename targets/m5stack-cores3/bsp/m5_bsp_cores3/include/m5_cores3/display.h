// SPDX-License-Identifier: MIT
//
// CoreS3 LCD: 320x240 landscape, RGB565 big-endian on the wire.
#pragma once

#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  esp_lcd_panel_io_handle_t io;
  esp_lcd_panel_handle_t panel;
  uint32_t width, height;
} m5_cores3_display_t;

/// Resets the panel, asks it whether it is an ILI9342C or an ILI9342E, sends
/// that controller's settings and switches it on. After m5_cores3_power_init.
/// `max_transfer_bytes` bounds one color transfer (a strip of rows).
esp_err_t m5_cores3_display_init(size_t max_transfer_bytes,
                                 m5_cores3_display_t *out);

/// Fills the screen with one RGB565 color, before a renderer owns the panel
/// IO's color transfers.
esp_err_t m5_cores3_display_clear(const m5_cores3_display_t *display,
                                  uint16_t rgb565);

#ifdef __cplusplus
}
#endif

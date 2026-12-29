// SPDX-License-Identifier: MIT
#pragma once

#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include <stdbool.h>

/// `reset` is called by esp_lcd_panel_reset. `variant_e`: an ILI9342E.
esp_err_t m5_cores3_new_panel_ili9342(esp_lcd_panel_io_handle_t io,
                                      bool variant_e, esp_err_t (*reset)(void),
                                      esp_lcd_panel_handle_t *out);

// SPDX-License-Identifier: MIT
//
// CoreS3 touch panel: FT6336 at 0x38, in the coordinates of the screen. The
// strip below the screen reads as y >= 240.
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t m5_cores3_touch_init(void);

/// Reads the first contact over I2C (about 1 ms). *down is false without one.
esp_err_t m5_cores3_touch_read(bool *down, uint16_t *x, uint16_t *y);

#ifdef __cplusplus
}
#endif

/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* The SSD1677 on SPI2: registers, windows of its two RAM planes, scans. All
 * calls are from one task. */
#pragma once

#include <stdint.h>

#include "epd_drive.h"
#include "esp_err.h"

esp_err_t epd_panel_open(void);
/* After a hardware reset: registers and RAM as this driver expects them, the
 * analog supply off. */
esp_err_t epd_panel_reset(void);

/* Memory for one column's planes, which `epd_panel_write` sends in the
 * background. Waits until the one handed out before the last is sent. */
typedef struct {
  uint32_t bw[DRIVE_SIDE * DRIVE_ROWS];
  uint32_t red[DRIVE_SIDE * DRIVE_ROWS];
} epd_panel_planes;
epd_panel_planes *epd_panel_planes_get(void);
void epd_panel_write(const epd_panel_planes *planes, unsigned column, unsigned first,
                     unsigned end);
/* Wait until all of it is sent. */
void epd_panel_flush(void);

/* Send the waveform, scan once and wait for the end. Switches the analog supply
 * on when it is off. `border` drives the frame around the pixels with code 0 of
 * the waveform; it rests otherwise. ESP_ERR_TIMEOUT: BUSY did not end in time.
 * `busy_us` is the time from the start to the end of BUSY. */
esp_err_t epd_panel_scan(const uint8_t lut[DRIVE_LUT_BYTES], bool border, uint32_t *busy_us);
bool epd_panel_powered(void);
esp_err_t epd_panel_power(bool on);

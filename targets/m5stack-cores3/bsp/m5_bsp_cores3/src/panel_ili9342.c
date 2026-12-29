/*
 * SPDX-FileCopyrightText: 2021-2024 Espressif Systems (Shanghai) CO LTD
 * SPDX-FileCopyrightText: lovyan03 (LovyanGFX, as shipped in M5GFX)
 *
 * SPDX-License-Identifier: Apache-2.0 AND BSD-2-Clause
 *
 * esp_lcd panel driver for the ILI9342C and ILI9342E of the M5Stack CoreS3
 * family. The esp_lcd panel structure follows ESP-IDF components/esp_lcd/src/
 * esp_lcd_panel_st7789.c; the vendor init sequences are Panel_ILI9342 and
 * Panel_ILI9342E from M5GFX src/lgfx/v1/panel/Panel_ILI9342.hpp (LovyanGFX,
 * FreeBSD licence).
 */
#include "panel_ili9342.h"

#include "esp_check.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <sys/cdefs.h>

static const char *TAG = "m5_cores3_ili9342";

// Command, argument count (bit 7: a delay in ms follows the arguments),
// arguments: getInitCommands list 0 of each.
#define INIT_DELAY 0x80
// clang-format off
static const uint8_t ili9342c_init[] = {
    0xC8, 3, 0xFF, 0x93, 0x42, // the settings below take effect
    0xC0, 2, 0x12, 0x12,
    0xC1, 1, 0x03,
    0xC5, 1, 0xF2,
    0xB0, 1, 0xE0,
    0xF6, 3, 0x01, 0x00, 0x00,
    0xE0, 15, 0x00, 0x0C, 0x11, 0x04, 0x11, 0x08, 0x37, 0x89, 0x4C, 0x06, 0x0C, 0x0A, 0x2E, 0x34, 0x0F,
    0xE1, 15, 0x00, 0x0B, 0x11, 0x05, 0x13, 0x09, 0x33, 0x67, 0x48, 0x07, 0x0E, 0x0B, 0x2E, 0x33, 0x0F,
    0xB6, 4, 0x08, 0x82, 0x1D, 0x04,
    0x38, 0,
    0x29, 0,
    0x11, 0 | INIT_DELAY, 120,
};
static const uint8_t ili9342e_init[] = {
    0xDD, 1, 0x01, // the settings below take effect
    0xD5, 1, 0x00,
    0xB1, 1, 0x22,
    0xC8, 1, 0x38,
    0xCB, 1, 0x1C,
    0xC9, 1, 0x1A,
    0xCA, 1, 0x1A,
    0xB7, 4, 0x5A, 0x41, 0x11, 0x19,
    0xE4, 15, 0x04, 0x08, 0x11, 0x06, 0x12, 0x07, 0x3A, 0x76, 0x47, 0x07, 0x0F, 0x0A, 0x11, 0x19, 0x05,
    0xE5, 15, 0x02, 0x03, 0x07, 0x06, 0x12, 0x07, 0x36, 0x5F, 0x48, 0x06, 0x10, 0x0C, 0x16, 0x14, 0x09,
    0x38, 0,
    0x29, 0,
    0x11, 0 | INIT_DELAY, 120,
};
// clang-format on

typedef struct {
  esp_lcd_panel_t base;
  esp_lcd_panel_io_handle_t io;
  bool variant_e;
  esp_err_t (*reset)(void);
  int x_gap;
  int y_gap;
  uint8_t madctl_val;
} ili9342_panel_t;

static esp_err_t tx(esp_lcd_panel_io_handle_t io, int cmd, const void *data,
                    size_t size) {
  return esp_lcd_panel_io_tx_param(io, cmd, data, size);
}

static esp_err_t panel_del(esp_lcd_panel_t *panel) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  free(lcd);
  return ESP_OK;
}

static esp_err_t panel_reset(esp_lcd_panel_t *panel) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  return lcd->reset();
}

static esp_err_t panel_init(esp_lcd_panel_t *panel) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  const uint8_t *init = lcd->variant_e ? ili9342e_init : ili9342c_init;
  const size_t size =
      lcd->variant_e ? sizeof(ili9342e_init) : sizeof(ili9342c_init);
  size_t i = 0;
  while (i < size) {
    uint8_t cmd = init[i++];
    uint8_t count = init[i++];
    uint8_t delay = count & INIT_DELAY;
    count &= (uint8_t)~INIT_DELAY;
    ESP_RETURN_ON_ERROR(tx(lcd->io, cmd, count ? &init[i] : NULL, count),
                        TAG, "init 0x%02x", cmd);
    i += count;
    if (delay) {
      vTaskDelay(pdMS_TO_TICKS(init[i++]));
    }
  }
  // Panel_LCD::setRotation(0) and setColorDepth(16): MADCTL with BGR order,
  // COLMOD RGB565, inverted colours (Panel_M5StackCoreS3).
  ESP_RETURN_ON_ERROR(tx(lcd->io, LCD_CMD_COLMOD, (uint8_t[]){0x55}, 1), TAG,
                      "colmod");
  ESP_RETURN_ON_ERROR(tx(lcd->io, LCD_CMD_MADCTL, &lcd->madctl_val, 1), TAG,
                      "madctl");
  ESP_RETURN_ON_ERROR(tx(lcd->io, LCD_CMD_INVON, NULL, 0), TAG, "invon");
  return ESP_OK;
}

static esp_err_t panel_draw_bitmap(esp_lcd_panel_t *panel, int x_start,
                                   int y_start, int x_end, int y_end,
                                   const void *color_data) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  x_start += lcd->x_gap;
  x_end += lcd->x_gap;
  y_start += lcd->y_gap;
  y_end += lcd->y_gap;
  const uint8_t caset[] = {(x_start >> 8) & 0xFF, x_start & 0xFF,
                           ((x_end - 1) >> 8) & 0xFF, (x_end - 1) & 0xFF};
  const uint8_t raset[] = {(y_start >> 8) & 0xFF, y_start & 0xFF,
                           ((y_end - 1) >> 8) & 0xFF, (y_end - 1) & 0xFF};
  ESP_RETURN_ON_ERROR(tx(lcd->io, LCD_CMD_CASET, caset, sizeof(caset)), TAG,
                      "caset");
  ESP_RETURN_ON_ERROR(tx(lcd->io, LCD_CMD_RASET, raset, sizeof(raset)), TAG,
                      "raset");
  size_t len = (size_t)(x_end - x_start) * (size_t)(y_end - y_start) * 2;
  return esp_lcd_panel_io_tx_color(lcd->io, LCD_CMD_RAMWR, color_data, len);
}

static esp_err_t panel_invert_color(esp_lcd_panel_t *panel, bool invert) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  return tx(lcd->io, invert ? LCD_CMD_INVON : LCD_CMD_INVOFF, NULL, 0);
}

static esp_err_t panel_mirror(esp_lcd_panel_t *panel, bool mirror_x,
                              bool mirror_y) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  lcd->madctl_val &= (uint8_t)~(LCD_CMD_MX_BIT | LCD_CMD_MY_BIT);
  lcd->madctl_val |=
      (mirror_x ? LCD_CMD_MX_BIT : 0) | (mirror_y ? LCD_CMD_MY_BIT : 0);
  return tx(lcd->io, LCD_CMD_MADCTL, &lcd->madctl_val, 1);
}

static esp_err_t panel_swap_xy(esp_lcd_panel_t *panel, bool swap_axes) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  lcd->madctl_val &= (uint8_t)~LCD_CMD_MV_BIT;
  lcd->madctl_val |= swap_axes ? LCD_CMD_MV_BIT : 0;
  return tx(lcd->io, LCD_CMD_MADCTL, &lcd->madctl_val, 1);
}

static esp_err_t panel_set_gap(esp_lcd_panel_t *panel, int x_gap, int y_gap) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  lcd->x_gap = x_gap;
  lcd->y_gap = y_gap;
  return ESP_OK;
}

static esp_err_t panel_disp_on_off(esp_lcd_panel_t *panel, bool on) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  return tx(lcd->io, on ? LCD_CMD_DISPON : LCD_CMD_DISPOFF, NULL, 0);
}

static esp_err_t panel_sleep(esp_lcd_panel_t *panel, bool sleep) {
  ili9342_panel_t *lcd = __containerof(panel, ili9342_panel_t, base);
  ESP_RETURN_ON_ERROR(
      tx(lcd->io, sleep ? LCD_CMD_SLPIN : LCD_CMD_SLPOUT, NULL, 0), TAG,
      "sleep");
  vTaskDelay(pdMS_TO_TICKS(120));
  return ESP_OK;
}

esp_err_t m5_cores3_new_panel_ili9342(esp_lcd_panel_io_handle_t io,
                                      bool variant_e, esp_err_t (*reset)(void),
                                      esp_lcd_panel_handle_t *out) {
  ESP_RETURN_ON_FALSE(io && reset && out, ESP_ERR_INVALID_ARG, TAG,
                      "invalid argument");
  ili9342_panel_t *lcd = calloc(1, sizeof(*lcd));
  ESP_RETURN_ON_FALSE(lcd, ESP_ERR_NO_MEM, TAG, "no memory for panel");
  lcd->io = io;
  lcd->variant_e = variant_e;
  lcd->reset = reset;
  lcd->madctl_val = LCD_CMD_BGR_BIT;
  lcd->base.del = panel_del;
  lcd->base.reset = panel_reset;
  lcd->base.init = panel_init;
  lcd->base.draw_bitmap = panel_draw_bitmap;
  lcd->base.invert_color = panel_invert_color;
  lcd->base.set_gap = panel_set_gap;
  lcd->base.mirror = panel_mirror;
  lcd->base.swap_xy = panel_swap_xy;
  lcd->base.disp_on_off = panel_disp_on_off;
  lcd->base.disp_sleep = panel_sleep;
  *out = &lcd->base;
  return ESP_OK;
}

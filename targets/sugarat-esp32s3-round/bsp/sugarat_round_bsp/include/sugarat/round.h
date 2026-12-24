/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Board support for Sugarat, the SDGOODS ESP32-S3 round badge (ESP32-S3R8,
 * 1.85" 360x360 ST77916 QSPI LCD, CST816 touch, QMI8658 IMU, I2S speaker and
 * microphone, one key, latched power). Pins, init table and power sequence
 * follow SDGOODS/SDGOODS-ESP32S3 components/sdgoods_board; the README lists
 * the source revisions. No PocketJS dependency.
 */
#pragma once

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Round 360x360 panel; the visible circle is inscribed in the square. */
#define SUGARAT_ROUND_LCD_H_RES 360
#define SUGARAT_ROUND_LCD_V_RES 360

/* ST77916 on QSPI (SPI2), 80 MHz. */
#define SUGARAT_ROUND_PIN_LCD_SCLK GPIO_NUM_40
#define SUGARAT_ROUND_PIN_LCD_D0 GPIO_NUM_46
#define SUGARAT_ROUND_PIN_LCD_D1 GPIO_NUM_45
#define SUGARAT_ROUND_PIN_LCD_D2 GPIO_NUM_42
#define SUGARAT_ROUND_PIN_LCD_D3 GPIO_NUM_41
#define SUGARAT_ROUND_PIN_LCD_CS GPIO_NUM_21
#define SUGARAT_ROUND_PIN_LCD_RST GPIO_NUM_9
#define SUGARAT_ROUND_PIN_LCD_TE GPIO_NUM_18
#define SUGARAT_ROUND_PIN_LCD_POWER GPIO_NUM_12 /* low = panel powered */
#define SUGARAT_ROUND_PIN_BACKLIGHT GPIO_NUM_13 /* LEDC timer 0 channel 0 */

/* Shared I2C bus (port 1): CST816 at 0x15, QMI8658 at 0x6B. */
#define SUGARAT_ROUND_I2C_PORT I2C_NUM_1
#define SUGARAT_ROUND_PIN_I2C_SDA GPIO_NUM_11
#define SUGARAT_ROUND_PIN_I2C_SCL GPIO_NUM_10
#define SUGARAT_ROUND_PIN_TOUCH_RST GPIO_NUM_5
#define SUGARAT_ROUND_PIN_TOUCH_INT GPIO_NUM_4 /* not used: the BSP polls */

/* Power. */
#define SUGARAT_ROUND_PIN_POWER_LATCH GPIO_NUM_7 /* high keeps the board powered */
#define SUGARAT_ROUND_PIN_KEY GPIO_NUM_6         /* the one key, active low */
#define SUGARAT_ROUND_PIN_BATTERY_ADC GPIO_NUM_8 /* ADC1 channel 7, divider x3 */
#define SUGARAT_ROUND_PIN_USB_DETECT GPIO_NUM_14 /* high = USB 5 V present */

/* Speaker on I2S0, microphone on I2S1. */
#define SUGARAT_ROUND_PIN_SPK_MCLK GPIO_NUM_15
#define SUGARAT_ROUND_PIN_SPK_BCLK GPIO_NUM_48
#define SUGARAT_ROUND_PIN_SPK_WS GPIO_NUM_38
#define SUGARAT_ROUND_PIN_SPK_DOUT GPIO_NUM_47
#define SUGARAT_ROUND_PIN_SPK_PA GPIO_NUM_3 /* amplifier enable, active high */
#define SUGARAT_ROUND_PIN_MIC_BCLK GPIO_NUM_16
#define SUGARAT_ROUND_PIN_MIC_WS GPIO_NUM_2
#define SUGARAT_ROUND_PIN_MIC_DIN GPIO_NUM_17

#define SUGARAT_ROUND_AUDIO_SAMPLE_RATE 16000

/* Handles returned by sugarat_round_init. The BSP keeps ownership. */
typedef struct {
  i2c_master_bus_handle_t i2c;
  esp_lcd_panel_io_handle_t lcd_io;
  esp_lcd_panel_handle_t lcd;
  bool touch_ok; /* CST816 answered at 0x15 */
  bool imu_ok;   /* QMI8658 answered WHO_AM_I 0x05 */
} sugarat_round_handles_t;

typedef struct {
  /* Largest QSPI pixel transfer in bytes; 0 selects 32 rows. */
  size_t lcd_max_transfer_bytes;
  /* Backlight in percent after the panel is cleared (0..100). */
  uint8_t brightness;
} sugarat_round_config_t;

#define SUGARAT_ROUND_CONFIG_DEFAULT() {.lcd_max_transfer_bytes = 0, .brightness = 60}

/*
 * Bring up the board: power latch high, key input, panel power, reset,
 * QSPI bus, ST77916 init (cleared to black, TE output on), backlight,
 * I2C bus, CST816 reset and probe, QMI8658 probe and configuration,
 * battery ADC and USB detect.
 */
esp_err_t sugarat_round_init(const sugarat_round_config_t *config, sugarat_round_handles_t *out);

/* ------------------------------- Display -------------------------------- */

/* LEDC duty on GPIO13, 13-bit, 5 kHz; 0..100 percent. */
esp_err_t sugarat_round_backlight_set(uint8_t percent);
uint8_t sugarat_round_backlight_get(void);

/* Blocks until the panel signals the end of a scan (rising TE edge on
 * GPIO18), at most timeout_ms. start_us is the esp_timer time of that edge
 * and period_us the time since the edge before it. Returns false without an
 * edge or before two plausible edges were seen. One task may wait at a time. */
bool sugarat_round_display_wait_refresh(uint32_t timeout_ms, int64_t *start_us,
                                  uint32_t *period_us);

/* -------------------------------- Touch --------------------------------- */

/* One CST816 read (register 0x02, 5 bytes), mapped to panel coordinates
 * (x = raw_y, y = 359 - raw_x). Returns false with no contact or on a bus
 * error. */
bool sugarat_round_touch_read(uint16_t *x, uint16_t *y);

/* ------------------------------- Power ---------------------------------- */

/* Key level, debounced by the caller; true while pressed. */
bool sugarat_round_key_pressed(void);

typedef struct {
  uint16_t battery_mv; /* ADC reading x3, curve-fit calibrated when available */
  uint8_t level;       /* 0..100, linear 3000..4280 mV */
  bool usb_power;      /* GPIO14 high */
} sugarat_round_battery_t;

esp_err_t sugarat_round_battery_read(sugarat_round_battery_t *out);

/* Drives the latch low. Power stays on while the key is held: the key
 * powers the board directly, so this cuts power at the key's release. */
void sugarat_round_power_off(void);

/* --------------------------------- IMU ---------------------------------- */

typedef struct {
  float accel[3]; /* g, device frame: +X right, +Y up, +Z out of the screen */
  float gyro[3];  /* degrees per second, same frame */
} sugarat_round_imu_sample_t;

/* QMI8658 at ±8 g and ±2048 dps, 224 Hz ODR, low-pass on. */
esp_err_t sugarat_round_imu_read(sugarat_round_imu_sample_t *out);

/* -------------------------------- Audio --------------------------------- */

/* I2S0 Philips, 16 kHz, 16-bit stereo, MCLK 384 x fs. The amplifier is off
 * until sugarat_round_audio_write starts it. */
esp_err_t sugarat_round_audio_init(void);
/* Writes interleaved stereo samples; turns the amplifier on first (80 ms of
 * silence, then PA on, 50 ms settle). Blocks until queued. */
esp_err_t sugarat_round_audio_write(const int16_t *frames, size_t frame_count,
                              uint32_t timeout_ms);
/* Plays 60 ms of silence, then turns the amplifier off. */
esp_err_t sugarat_round_audio_idle(void);

#ifdef __cplusplus
}
#endif

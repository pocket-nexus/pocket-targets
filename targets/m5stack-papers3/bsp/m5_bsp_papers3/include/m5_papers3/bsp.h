/* SPDX-License-Identifier: MIT */
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Logical portrait resolution (rotated 90 deg from 960x540 physical panel). */
#define M5_PAPERS3_WIDTH 540
#define M5_PAPERS3_HEIGHT 960
#define M5_PAPERS3_PHYS_WIDTH 960
#define M5_PAPERS3_PHYS_HEIGHT 540

/* Internal I2C bus (shared by GT911 touch, BMI270 IMU, BM8563 RTC). */
#define M5_PAPERS3_I2C_SDA_GPIO 41
#define M5_PAPERS3_I2C_SCL_GPIO 42
#define M5_PAPERS3_I2C_FREQ_HZ 400000
#define M5_PAPERS3_TOUCH_INT_GPIO 48

/* microSD card SPI pins. */
#define M5_PAPERS3_SD_SCK_GPIO 39
#define M5_PAPERS3_SD_MISO_GPIO 40
#define M5_PAPERS3_SD_MOSI_GPIO 38
#define M5_PAPERS3_SD_CS_GPIO 47
#define M5_PAPERS3_SD_MOUNT_POINT "/sdcard"

/* Onboard passive buzzer (LEDC PWM). */
#define M5_PAPERS3_BUZZER_GPIO 21

typedef enum {
  M5_PAPERS3_EPD_MODE_4BPP = 0, /* 16-level grayscale */
  M5_PAPERS3_EPD_MODE_1BPP = 1, /* 1-bit fast streaming black/white */
} m5_papers3_epd_mode_t;

typedef struct {
  uint32_t scans;
  uint32_t last_scan_us;
  m5_papers3_epd_mode_t mode;
} m5_papers3_epd_stats_t;

typedef struct {
  int rotation; /* 0, 90, 180, 270; default 90 (portrait 540x960) */
  bool init_touch;
} m5_papers3_config_t;

#define M5_PAPERS3_CONFIG_DEFAULT() \
  ((m5_papers3_config_t){.rotation = 90, .init_touch = true})

typedef struct {
  i2c_master_bus_handle_t i2c_bus;
  i2c_master_dev_handle_t touch_dev;
  int rotation;
  bool touch_ready;
  bool epd_ready;
  bool touch_down;
  float touch_x;
  float touch_y;
  int touch_not_ready_polls;
} m5_papers3_handles_t;

esp_err_t m5_papers3_init(const m5_papers3_config_t *config,
                          m5_papers3_handles_t *out);

/* Poll GT911 touch directly over I2C (returns true while finger is down). */
bool m5_papers3_touch_read(m5_papers3_handles_t *handles, float *x, float *y);

/* Pure-C streaming parallel EPD driver (ED047TC1 over ESP32-S3 LCD_CAM i80). */
esp_err_t m5_papers3_epd_init(int rotation);
esp_err_t m5_papers3_epd_set_mode(m5_papers3_epd_mode_t mode);
m5_papers3_epd_mode_t m5_papers3_epd_get_mode(void);
void m5_papers3_epd_clear_white(void);
void m5_papers3_epd_full_update(void);
void m5_papers3_epd_get_stats(m5_papers3_epd_stats_t *out);

/* Write a rectangle of 4-bit grayscale pixels (values 0..15, where 0=black,
 * 15=white; 1 byte per pixel in `gray4`) at logical coordinates
 * [x, x+w) x [y, y+h). Non-blocking: queues into the Core 0 streaming scanner. */
void m5_papers3_epd_write_rect_gray4(int x, int y, int w, int h,
                                     const uint8_t *gray4, int stride);

/* Mount microSD card FATFS at /sdcard.
 * Returns ESP_OK if mounted, or an error if no card is inserted. */
esp_err_t m5_papers3_sdcard_init(void);
bool m5_papers3_sdcard_mounted(void);

/* BMI270 6-axis IMU (accel in g, gyro in deg/s). */
typedef struct {
  float ax, ay, az;
  float gx, gy, gz;
} m5_papers3_imu_data_t;

esp_err_t m5_papers3_imu_init(i2c_master_bus_handle_t bus);
bool m5_papers3_imu_ready(void);
esp_err_t m5_papers3_imu_read(m5_papers3_imu_data_t *out);

/* BM8563 Real-Time Clock. */
esp_err_t m5_papers3_rtc_init(i2c_master_bus_handle_t bus);
bool m5_papers3_rtc_ready(void);
esp_err_t m5_papers3_rtc_get(struct tm *out);
esp_err_t m5_papers3_rtc_set(const struct tm *t);

/* Battery voltage ADC (GPIO 3, ADC1_CH2, 2:1 voltage divider). */
esp_err_t m5_papers3_battery_init(void);
int m5_papers3_battery_read_mv(void);
int m5_papers3_battery_percent(int mv);

/* Onboard passive buzzer (GPIO 21, non-blocking LEDC PWM). */
esp_err_t m5_papers3_buzzer_init(void);
esp_err_t m5_papers3_buzzer_beep(uint32_t freq_hz, uint32_t duration_ms,
                                 uint8_t volume);
void m5_papers3_buzzer_stop(void);

#ifdef __cplusplus
}
#endif

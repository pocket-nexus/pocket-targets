/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* Board support for the M5Stack PaperMono (C153) and PaperMono Lite (C153-Lite). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "m5_papermono/epd.h"

#ifdef __cplusplus
extern "C" {
#endif

#define M5_PAPERMONO_WIDTH 480
#define M5_PAPERMONO_HEIGHT 800

#define M5_PAPERMONO_PIN_KEY1 2
#define M5_PAPERMONO_PIN_KEY2 3
#define M5_PAPERMONO_PIN_TOUCH_INT 4
#define M5_PAPERMONO_PIN_EPD_MOSI 14
#define M5_PAPERMONO_PIN_EPD_SCLK 15
#define M5_PAPERMONO_PIN_EPD_CS 16
#define M5_PAPERMONO_PIN_EPD_DC 17
#define M5_PAPERMONO_PIN_EPD_BUSY 18
#define M5_PAPERMONO_PIN_BUZZER 42
#define M5_PAPERMONO_PIN_I2C_SDA 47
#define M5_PAPERMONO_PIN_I2C_SCL 48

/* Power, I2C bus, keys, touch, front light (off), buzzer and the panel. */
esp_err_t m5_papermono_init(void);

/* The internal bus, for the RTC (0x32), the IMU (0x68) and the NFC reader. */
i2c_master_bus_handle_t m5_papermono_i2c(void);

/* 1 or 2; true while the key is down. */
bool m5_papermono_key(unsigned key);

/* One contact in pixels of the portrait screen; true while touched. From one
 * task, every 8 to 20 ms. */
bool m5_papermono_touch_read(uint16_t *x, uint16_t *y);

/* 0 to 100 percent, 0 is off. */
esp_err_t m5_papermono_frontlight_set(uint8_t percent);
uint8_t m5_papermono_frontlight_get(void);

typedef struct {
  uint16_t battery_mv;
  uint8_t level; /* 0 to 100 percent, from the voltage */
  bool external_power; /* USB or the 5 V port, with or without a battery */
} m5_papermono_battery_t;
esp_err_t m5_papermono_battery_read(m5_papermono_battery_t *out);

/* A square wave of `hz` (40 to 12000) at `volume` 1 to 100; silence when either is 0. */
esp_err_t m5_papermono_buzzer(uint32_t hz, uint8_t volume);

/* The PM1 switches the board off. The panel keeps its picture. Returns only
 * when that fails. */
esp_err_t m5_papermono_power_off(void);

#ifdef __cplusplus
}
#endif

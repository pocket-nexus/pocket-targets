// SPDX-License-Identifier: MIT
//
// M5Stack CoreS3 (K128), CoreS3 SE (K128-SE) and CoreS3 Lite: pins and power.
// The three boards share the chips this component drives.
#pragma once

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Internal I2C: AXP2101 0x34, AW9523B 0x58, FT6336 0x38.
#define M5_CORES3_I2C_PORT I2C_NUM_1
#define M5_CORES3_I2C_SDA GPIO_NUM_12
#define M5_CORES3_I2C_SCL GPIO_NUM_11

// 2.0" 320x240 IPS, ILI9342C or ILI9342E, on SPI2. The panel returns what is
// read from it on MOSI. GPIO35 is also the microSD card's MISO.
#define M5_CORES3_LCD_MOSI GPIO_NUM_37
#define M5_CORES3_LCD_SCLK GPIO_NUM_36
#define M5_CORES3_LCD_CS GPIO_NUM_3
#define M5_CORES3_LCD_DC GPIO_NUM_35
#define M5_CORES3_LCD_WIDTH 320
#define M5_CORES3_LCD_HEIGHT 240

/// Creates the internal I2C bus and switches on the rails of the display, the
/// touch panel and the peripherals. The backlight stays off, and so does the
/// 5 V of the ports. Call it first.
esp_err_t m5_cores3_power_init(void);

/// The bus of m5_cores3_power_init, NULL before it.
i2c_master_bus_handle_t m5_cores3_i2c(void);

/// 5 V on the ports and the M5-Bus. Switching on fails with
/// ESP_ERR_INVALID_STATE when there is no battery and something else feeds
/// 5 V into the ports: the board would cut its own supply.
esp_err_t m5_cores3_set_ext_output(bool on);

/// The same with a log line in place of an error: a PocketJS init hook.
void m5_cores3_ports_power_init(void);

/// 0 (off) to 255. The backlight is dimmed by its supply voltage.
esp_err_t m5_cores3_backlight_set(uint8_t brightness);

/// Pulses the reset line of the panel, which is on the port expander.
esp_err_t m5_cores3_lcd_reset(void);

#ifdef __cplusplus
}
#endif

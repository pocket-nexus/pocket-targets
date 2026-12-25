/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * CST816 at 0x15. Reset: low 11 ms, high, 50 ms. A read takes 5 bytes from
 * register 0x02: finger count in the low nibble of byte 0, then 12-bit raw
 * X and Y. The panel runs with MADCTL MV | MX, so panel x = raw_y and panel
 * y = 359 - raw_x (sdgoods_input.c map_raw_to_lvgl). The INT line (GPIO4)
 * is not used; callers poll.
 */
#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define CST816_ADDR 0x15
#define CST816_REG_DATA 0x02
#define TIMEOUT_MS 20

static i2c_master_dev_handle_t s_dev;

bool sugarat_round_touch_init(i2c_master_bus_handle_t bus) {
  const gpio_config_t rst = {.pin_bit_mask = 1ULL << SUGARAT_ROUND_PIN_TOUCH_RST,
                             .mode = GPIO_MODE_OUTPUT,
                             .pull_up_en = GPIO_PULLUP_ENABLE};
  gpio_config(&rst);
  gpio_set_level(SUGARAT_ROUND_PIN_TOUCH_RST, 0);
  vTaskDelay(pdMS_TO_TICKS(11));
  gpio_set_level(SUGARAT_ROUND_PIN_TOUCH_RST, 1);
  vTaskDelay(pdMS_TO_TICKS(50));
  if (i2c_master_probe(bus, CST816_ADDR, TIMEOUT_MS) != ESP_OK) {
    ESP_LOGW("sugarat_round_touch", "CST816 did not answer at 0x%02x", CST816_ADDR);
    return false;
  }
  const i2c_device_config_t dev = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                   .device_address = CST816_ADDR,
                                   .scl_speed_hz = 400000};
  return i2c_master_bus_add_device(bus, &dev, &s_dev) == ESP_OK;
}

bool sugarat_round_touch_read(uint16_t *x, uint16_t *y) {
  if (!s_dev || !x || !y)
    return false;
  const uint8_t reg = CST816_REG_DATA;
  uint8_t buf[5];
  if (i2c_master_transmit_receive(s_dev, &reg, 1, buf, sizeof(buf),
                                  TIMEOUT_MS) != ESP_OK)
    return false;
  if ((buf[0] & 0x0F) == 0)
    return false;
  uint16_t raw_x = (uint16_t)(((buf[1] & 0x0F) << 8) | buf[2]);
  uint16_t raw_y = (uint16_t)(((buf[3] & 0x0F) << 8) | buf[4]);
  if (raw_x > SUGARAT_ROUND_LCD_H_RES - 1)
    raw_x = SUGARAT_ROUND_LCD_H_RES - 1;
  if (raw_y > SUGARAT_ROUND_LCD_V_RES - 1)
    raw_y = SUGARAT_ROUND_LCD_V_RES - 1;
  *x = raw_y;
  *y = (uint16_t)(SUGARAT_ROUND_LCD_H_RES - 1 - raw_x);
  return true;
}

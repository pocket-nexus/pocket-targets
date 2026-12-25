/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
#include "board.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "sugarat";

esp_err_t sugarat_round_init(const sugarat_round_config_t *config, sugarat_round_handles_t *out) {
  ESP_RETURN_ON_FALSE(config && out, ESP_ERR_INVALID_ARG, TAG, "arguments");
  *out = (sugarat_round_handles_t){0};
  /* First: the latch keeps the board powered once the key is released. */
  ESP_RETURN_ON_ERROR(sugarat_round_power_init(), TAG, "power");
  ESP_RETURN_ON_ERROR(sugarat_round_display_init(config, out), TAG, "display");

  const i2c_master_bus_config_t bus = {
      .i2c_port = SUGARAT_ROUND_I2C_PORT,
      .sda_io_num = SUGARAT_ROUND_PIN_I2C_SDA,
      .scl_io_num = SUGARAT_ROUND_PIN_I2C_SCL,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = 7,
      .flags.enable_internal_pullup = true,
  };
  ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus, &out->i2c), TAG, "I2C bus");
  out->touch_ok = sugarat_round_touch_init(out->i2c);
  out->imu_ok = sugarat_round_imu_init(out->i2c);
  ESP_LOGI(TAG, "touch %s, imu %s", out->touch_ok ? "ok" : "absent",
           out->imu_ok ? "ok" : "absent");
  return ESP_OK;
}

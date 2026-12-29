// SPDX-License-Identifier: MIT
//
// FT6336, polled: registers as M5GFX src/lgfx/v1/touch/Touch_FT5x06.inl reads
// them (LovyanGFX).

#include "m5_cores3/touch.h"

#include "esp_check.h"
#include "m5_cores3/board.h"

static const char *TAG = "m5_cores3_touch";

#define FT6336_ADDRESS 0x38
#define FT_MODE 0x00
#define FT_CONTACTS 0x02 // the count, then XH XL YH YL of the first contact
#define FT_INTERRUPT_MODE 0xA4
#define TIMEOUT_MS 20

static i2c_master_dev_handle_t s_touch;

esp_err_t m5_cores3_touch_init(void) {
  ESP_RETURN_ON_FALSE(m5_cores3_i2c(), ESP_ERR_INVALID_STATE, TAG, "no power");
  const i2c_device_config_t config = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = FT6336_ADDRESS,
      .scl_speed_hz = 400000,
  };
  ESP_RETURN_ON_ERROR(
      i2c_master_bus_add_device(m5_cores3_i2c(), &config, &s_touch), TAG,
      "FT6336");
  const uint8_t normal[] = {FT_MODE, 0}, polled[] = {FT_INTERRUPT_MODE, 0};
  esp_err_t err = i2c_master_transmit(s_touch, normal, 2, TIMEOUT_MS);
  if (err == ESP_OK)
    err = i2c_master_transmit(s_touch, polled, 2, TIMEOUT_MS);
  if (err != ESP_OK) {
    i2c_master_bus_rm_device(s_touch);
    s_touch = NULL;
  }
  return err;
}

esp_err_t m5_cores3_touch_read(bool *down, uint16_t *x, uint16_t *y) {
  *down = false;
  if (!s_touch)
    return ESP_ERR_INVALID_STATE;
  const uint8_t reg = FT_CONTACTS;
  uint8_t data[5];
  const esp_err_t err = i2c_master_transmit_receive(
      s_touch, &reg, 1, data, sizeof(data), TIMEOUT_MS);
  if (err != ESP_OK)
    return err;
  const uint8_t contacts = data[0] & 0x0F;
  if (contacts == 0 || contacts > 2)
    return ESP_OK;
  *down = true;
  *x = (uint16_t)((data[1] & 0x0F) << 8 | data[2]);
  *y = (uint16_t)((data[3] & 0x0F) << 8 | data[4]);
  return ESP_OK;
}

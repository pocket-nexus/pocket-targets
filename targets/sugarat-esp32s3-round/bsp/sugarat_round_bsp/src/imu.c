/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * QMI8658 at 0x6B on the touch bus. Register values follow the kit's
 * sugarat_imu component: CTRL1 0x40 (auto-increment, little endian),
 * CTRL2 0x25 (±8 g, ODR code 5), CTRL3 0x75 (±2048 dps, ODR code 5),
 * CTRL5 0x77 (low-pass filters on), CTRL7 0x43 (accelerometer and gyroscope
 * on). A sample is 12 bytes from AX_L (0x35). The chip-to-device axis map
 * is {2, -1, 3}: device x = chip y, device y = -chip x, device z = chip z.
 */
#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define QMI_ADDR 0x6B
#define QMI_CHIP_ID 0x05
#define REG_WHO_AM_I 0x00
#define REG_AX_L 0x35
#define ACCEL_G_PER_LSB (8.0f / 32768.0f)
#define GYRO_DPS_PER_LSB (2048.0f / 32768.0f)
#define TIMEOUT_MS 20

static i2c_master_dev_handle_t s_dev;

static esp_err_t write_reg(uint8_t reg, uint8_t value) {
  const uint8_t buf[2] = {reg, value};
  return i2c_master_transmit(s_dev, buf, sizeof(buf), TIMEOUT_MS);
}

bool sugarat_round_imu_init(i2c_master_bus_handle_t bus) {
  if (i2c_master_probe(bus, QMI_ADDR, TIMEOUT_MS) != ESP_OK)
    return false;
  const i2c_device_config_t dev = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
                                   .device_address = QMI_ADDR,
                                   .scl_speed_hz = 400000};
  if (i2c_master_bus_add_device(bus, &dev, &s_dev) != ESP_OK)
    return false;
  const uint8_t reg = REG_WHO_AM_I;
  uint8_t id = 0;
  if (i2c_master_transmit_receive(s_dev, &reg, 1, &id, 1, TIMEOUT_MS) !=
          ESP_OK ||
      id != QMI_CHIP_ID) {
    ESP_LOGW("sugarat_round_imu", "WHO_AM_I 0x%02x, expected 0x%02x", id,
             QMI_CHIP_ID);
    return false;
  }
  static const uint8_t config[][2] = {
      {0x02, 0x40}, {0x03, 0x25}, {0x04, 0x75}, {0x06, 0x77}, {0x08, 0x43}};
  for (size_t i = 0; i < sizeof(config) / sizeof(config[0]); i++) {
    if (write_reg(config[i][0], config[i][1]) != ESP_OK)
      return false;
  }
  vTaskDelay(pdMS_TO_TICKS(30)); /* start-up after enabling */
  return true;
}

esp_err_t sugarat_round_imu_read(sugarat_round_imu_sample_t *out) {
  if (!s_dev)
    return ESP_ERR_INVALID_STATE;
  if (!out)
    return ESP_ERR_INVALID_ARG;
  const uint8_t reg = REG_AX_L;
  uint8_t b[12];
  const esp_err_t err =
      i2c_master_transmit_receive(s_dev, &reg, 1, b, sizeof(b), TIMEOUT_MS);
  if (err != ESP_OK)
    return err;
  float chip_a[3], chip_g[3];
  for (int i = 0; i < 3; i++) {
    chip_a[i] = (int16_t)(b[i * 2] | (b[i * 2 + 1] << 8)) * ACCEL_G_PER_LSB;
    chip_g[i] =
        (int16_t)(b[6 + i * 2] | (b[6 + i * 2 + 1] << 8)) * GYRO_DPS_PER_LSB;
  }
  out->accel[0] = chip_a[1];
  out->accel[1] = -chip_a[0];
  out->accel[2] = chip_a[2];
  out->gyro[0] = chip_g[1];
  out->gyro[1] = -chip_g[0];
  out->gyro[2] = chip_g[2];
  return ESP_OK;
}

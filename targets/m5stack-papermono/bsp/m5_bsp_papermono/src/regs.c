/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
#include "regs.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TIMEOUT_MS 50
#define ATTEMPTS 3
#define RETRY_MS 5

static i2c_master_bus_handle_t s_bus;
static SemaphoreHandle_t s_lock;

esp_err_t regs_init(i2c_master_bus_handle_t bus) {
  s_bus = bus;
  if (s_lock == NULL)
    s_lock = xSemaphoreCreateMutex();
  return s_lock != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t regs_add(uint8_t address, uint32_t hz, i2c_master_dev_handle_t *out) {
  const i2c_device_config_t config = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = address,
      .scl_speed_hz = hz,
  };
  return i2c_master_bus_add_device(s_bus, &config, out);
}

static esp_err_t read_locked(i2c_master_dev_handle_t device, uint8_t reg, uint8_t *data,
                             size_t length) {
  esp_err_t err = ESP_FAIL;
  for (int i = 0; i < ATTEMPTS && err != ESP_OK; ++i) {
    if (i > 0)
      vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
    err = i2c_master_transmit_receive(device, &reg, 1, data, length, TIMEOUT_MS);
  }
  return err;
}

static esp_err_t write_locked(i2c_master_dev_handle_t device, uint8_t reg, const uint8_t *data,
                              size_t length) {
  uint8_t bytes[5];
  if (length >= sizeof(bytes))
    return ESP_ERR_INVALID_SIZE;
  bytes[0] = reg;
  memcpy(bytes + 1, data, length);
  esp_err_t err = ESP_FAIL;
  for (int i = 0; i < ATTEMPTS && err != ESP_OK; ++i) {
    if (i > 0)
      vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
    err = i2c_master_transmit(device, bytes, length + 1u, TIMEOUT_MS);
  }
  return err;
}

esp_err_t regs_read(i2c_master_dev_handle_t device, uint8_t reg, uint8_t *data, size_t length) {
  if (device == NULL)
    return ESP_ERR_INVALID_STATE;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const esp_err_t err = read_locked(device, reg, data, length);
  xSemaphoreGive(s_lock);
  return err;
}

esp_err_t regs_write(i2c_master_dev_handle_t device, uint8_t reg, const uint8_t *data,
                     size_t length) {
  if (device == NULL)
    return ESP_ERR_INVALID_STATE;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const esp_err_t err = write_locked(device, reg, data, length);
  xSemaphoreGive(s_lock);
  return err;
}

esp_err_t regs_write8(i2c_master_dev_handle_t device, uint8_t reg, uint8_t value) {
  return regs_write(device, reg, &value, 1);
}

static esp_err_t update(i2c_master_dev_handle_t device, uint8_t reg, uint16_t mask,
                        uint16_t value, size_t length) {
  if (device == NULL)
    return ESP_ERR_INVALID_STATE;
  uint8_t bytes[2] = {0};
  xSemaphoreTake(s_lock, portMAX_DELAY);
  esp_err_t err = read_locked(device, reg, bytes, length);
  if (err == ESP_OK) {
    for (size_t i = 0; i < length; ++i) {
      const uint8_t m = (uint8_t)(mask >> 8 * i);
      bytes[i] = (uint8_t)((bytes[i] & ~m) | ((value >> 8 * i) & m));
    }
    err = write_locked(device, reg, bytes, length);
  }
  xSemaphoreGive(s_lock);
  return err;
}

esp_err_t regs_update(i2c_master_dev_handle_t device, uint8_t reg, uint8_t mask, uint8_t value) {
  return update(device, reg, mask, value, 1);
}

esp_err_t regs_update16(i2c_master_dev_handle_t device, uint8_t reg, uint16_t mask,
                        uint16_t value) {
  return update(device, reg, mask, value, 2);
}

// Copyright (c) M5Stack. All rights reserved.
// Licensed under the MIT license. See LICENSE file in the project root for full
// license information.
// SPDX-License-Identifier: MIT
//
// CoreS3 power. The register sequence follows M5GFX
// src/board_detect/m5/pmic_ops.hpp (cores3_vbus_off_power_on) and M5Unified
// src/utility/Power_Class.inl (board_M5StackCoreS3, _core_s3_*); the
// backlight is Light_M5StackCoreS3 of M5GFX src/M5GFX.cpp.

#include "m5_cores3/board.h"

#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "m5_cores3";

#define I2C_HZ 400000
// The on-times of the 5 V ramp are given for a 100 kHz bus.
#define EXPANDER_HZ 100000
#define I2C_TIMEOUT_MS 100

#define AXP2101_ADDRESS 0x34
#define AXP_STATUS1 0x00
#define AXP_PMU_CONFIG 0x10
#define AXP_DCDC_PROTECT 0x23
#define AXP_POWER_KEY 0x27
#define AXP_ADC_ENABLE 0x30
#define AXP_TS_HIGH 0x36
#define AXP_TS_CONTROL 0x50
#define AXP_CHARGE_VOLTAGE 0x64
#define AXP_CHARGE_LED 0x69
#define AXP_LDO_ENABLE 0x90
#define AXP_ALDO1_VOLTAGE 0x92
#define AXP_ALDO2_VOLTAGE 0x93
#define AXP_ALDO3_VOLTAGE 0x94
#define AXP_ALDO4_VOLTAGE 0x95
#define AXP_DLDO1_VOLTAGE 0x99
#define AXP_LDO_DLDO1 0x80
#define AXP_ALDO_3V3 (33 - 5)
#define AXP_ALDO_1V8 (18 - 5)

#define AW9523_ADDRESS 0x58
#define AW_OUTPUT_P0 0x02
#define AW_OUTPUT_P1 0x03
#define AW_DIRECTION_P0 0x04
#define AW_DIRECTION_P1 0x05
#define AW_CONTROL 0x11
#define AW_MODE_P0 0x12
#define AW_MODE_P1 0x13
#define AW_P0_TOUCH_RESET 0x01
#define AW_P0_BUS_OUT_EN 0x02
#define AW_P0_AMPLIFIER_RESET 0x04
#define AW_P1_CAMERA_RESET 0x01
#define AW_P1_LCD_RESET 0x02
#define AW_P1_BOOST_EN 0x80

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_pmic, s_expander;
static SemaphoreHandle_t s_lock; // read-modify-write of the expander

i2c_master_bus_handle_t m5_cores3_i2c(void) { return s_bus; }

static esp_err_t get(i2c_master_dev_handle_t device, uint8_t reg, uint8_t *out,
                     size_t length) {
  return i2c_master_transmit_receive(device, &reg, 1, out, length,
                                     I2C_TIMEOUT_MS);
}

static esp_err_t set(i2c_master_dev_handle_t device, uint8_t reg,
                     uint8_t value) {
  const uint8_t bytes[] = {reg, value};
  return i2c_master_transmit(device, bytes, sizeof(bytes), I2C_TIMEOUT_MS);
}

static esp_err_t update(i2c_master_dev_handle_t device, uint8_t reg,
                        uint8_t clear, uint8_t bits) {
  uint8_t value = 0;
  ESP_RETURN_ON_ERROR(get(device, reg, &value, 1), TAG, "read 0x%02x", reg);
  return set(device, reg, (uint8_t)((value & ~clear) | bits));
}

static esp_err_t update_expander(uint8_t reg, uint8_t clear, uint8_t bits) {
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const esp_err_t err = update(s_expander, reg, clear, bits);
  xSemaphoreGive(s_lock);
  return err;
}

static esp_err_t add_device(uint8_t address, uint32_t hz,
                            i2c_master_dev_handle_t *out) {
  const i2c_device_config_t config = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = address,
      .scl_speed_hz = hz,
  };
  return i2c_master_bus_add_device(s_bus, &config, out);
}

typedef struct {
  uint8_t reg, value;
} setting;

esp_err_t m5_cores3_power_init(void) {
  if (s_bus)
    return ESP_OK;
  s_lock = xSemaphoreCreateMutex();
  ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "lock");
  const i2c_master_bus_config_t config = {
      .i2c_port = M5_CORES3_I2C_PORT,
      .sda_io_num = M5_CORES3_I2C_SDA,
      .scl_io_num = M5_CORES3_I2C_SCL,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = 7,
      .flags.enable_internal_pullup = true,
  };
  ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &s_bus), TAG, "I2C bus");
  ESP_RETURN_ON_ERROR(add_device(AXP2101_ADDRESS, I2C_HZ, &s_pmic), TAG,
                      "AXP2101");
  ESP_RETURN_ON_ERROR(add_device(AW9523_ADDRESS, EXPANDER_HZ, &s_expander), TAG,
                      "AW9523B");

  // A dip of a DCDC would latch the PMIC off.
  ESP_RETURN_ON_ERROR(update(s_pmic, AXP_DCDC_PROTECT, 0x1F, 0), TAG, "AXP2101");
  ESP_RETURN_ON_ERROR(update(s_expander, AW_OUTPUT_P0, 0,
                             AW_P0_TOUCH_RESET | AW_P0_AMPLIFIER_RESET),
                      TAG, "AW9523B");
  ESP_RETURN_ON_ERROR(
      update(s_expander, AW_OUTPUT_P1, 0, AW_P1_CAMERA_RESET | AW_P1_LCD_RESET),
      TAG, "AW9523B");
  static const setting expander[] = {
      {AW_DIRECTION_P0, 0x18}, // P0_3 and P0_4 are inputs
      {AW_DIRECTION_P1, 0x0C}, // P1_2 (touch interrupt) and P1_3 too
      {AW_CONTROL, 0x10},      // port 0 push-pull
      {AW_MODE_P0, 0xFF},      // GPIO, not LED drivers
      {AW_MODE_P1, 0xFF},
  };
  for (size_t i = 0; i < sizeof(expander) / sizeof(expander[0]); i++)
    ESP_RETURN_ON_ERROR(set(s_expander, expander[i].reg, expander[i].value), TAG,
                        "AW9523B 0x%02x", expander[i].reg);
  static const setting pmic[] = {
      {AXP_LDO_ENABLE, 0x3F}, // all but DLDO1, the backlight
      {AXP_ALDO1_VOLTAGE, AXP_ALDO_1V8}, // AW88298
      {AXP_ALDO2_VOLTAGE, AXP_ALDO_3V3}, // ES7210
      {AXP_ALDO3_VOLTAGE, AXP_ALDO_3V3}, // camera
      {AXP_ALDO4_VOLTAGE, AXP_ALDO_3V3}, // microSD
      {AXP_POWER_KEY, 0x00},             // on after 1 s, off after 4 s
      {AXP_CHARGE_LED, 0x11},
      {AXP_PMU_CONFIG, 0x30},
      {AXP_ADC_ENABLE, 0x0F},
      {AXP_CHARGE_VOLTAGE, 0x03}, // 4.2 V, before TS lets the charger start
  };
  for (size_t i = 0; i < sizeof(pmic) / sizeof(pmic[0]); i++)
    ESP_RETURN_ON_ERROR(set(s_pmic, pmic[i].reg, pmic[i].value), TAG,
                        "AXP2101 0x%02x", pmic[i].reg);
  // TS measures the 5 V of the ports, not the battery's temperature.
  ESP_RETURN_ON_ERROR(update(s_pmic, AXP_TS_CONTROL, 0, 0x10), TAG, "AXP2101");
  vTaskDelay(pdMS_TO_TICKS(20));
  return ESP_OK;
}

esp_err_t m5_cores3_lcd_reset(void) {
  ESP_RETURN_ON_FALSE(s_bus, ESP_ERR_INVALID_STATE, TAG, "no power");
  ESP_RETURN_ON_ERROR(update_expander(AW_OUTPUT_P1, AW_P1_LCD_RESET, 0), TAG,
                      "LCD reset");
  vTaskDelay(pdMS_TO_TICKS(10));
  ESP_RETURN_ON_ERROR(update_expander(AW_OUTPUT_P1, 0, AW_P1_LCD_RESET), TAG,
                      "LCD reset");
  vTaskDelay(pdMS_TO_TICKS(120));
  return ESP_OK;
}

esp_err_t m5_cores3_backlight_set(uint8_t brightness) {
  ESP_RETURN_ON_FALSE(s_bus, ESP_ERR_INVALID_STATE, TAG, "no power");
  if (!brightness)
    return update(s_pmic, AXP_LDO_ENABLE, AXP_LDO_DLDO1, 0);
  ESP_RETURN_ON_ERROR(
      set(s_pmic, AXP_DLDO1_VOLTAGE, (uint8_t)((brightness + 641) >> 5)), TAG,
      "backlight");
  return update(s_pmic, AXP_LDO_ENABLE, 0, AXP_LDO_DLDO1);
}

// _core_s3_ext_output_unsafe: without a battery, 5 V that is already there
// comes from outside.
static bool fed_from_outside(uint8_t port0) {
  uint8_t status = 0, ts[2] = {0};
  if (get(s_pmic, AXP_STATUS1, &status, 1) != ESP_OK)
    return true;
  if ((status & 0x08) || !(status & 0x20))
    return false; // a battery, or no USB supply
  if (port0 & AW_P0_BUS_OUT_EN)
    return false; // our own output
  if (get(s_pmic, AXP_TS_HIGH, ts, 2) != ESP_OK)
    return true;
  const unsigned raw = (unsigned)(ts[0] & 0x3F) << 8 | ts[1]; // 0.5 mV
  return raw > 4000;
}

// _core_s3_bus_precharge: connecting the empty 5 V rail at once pulls a weak
// USB supply down so far that the PMIC powers the board off. Pulses of
// growing length charge it first.
static esp_err_t precharge(uint8_t off) {
  for (uint32_t i = 0; i < 8; i++) {
    ESP_RETURN_ON_ERROR(set(s_expander, AW_OUTPUT_P0, off | AW_P0_BUS_OUT_EN),
                        TAG, "5 V");
    esp_rom_delay_us(i * 16);
    esp_err_t err = ESP_FAIL;
    for (int retry = 0; err != ESP_OK && retry < 3; retry++)
      err = set(s_expander, AW_OUTPUT_P0, off);
    ESP_RETURN_ON_ERROR(err, TAG, "5 V");
    esp_rom_delay_us(1000);
  }
  return ESP_OK;
}

static esp_err_t set_ext_output(bool on) {
  uint8_t port0 = 0;
  ESP_RETURN_ON_ERROR(get(s_expander, AW_OUTPUT_P0, &port0, 1), TAG, "AW9523B");
  if (!on) {
    // The boost converter stops first and the rail discharges: the switch
    // would otherwise let USB's 5 V through.
    ESP_RETURN_ON_ERROR(update(s_expander, AW_OUTPUT_P1, AW_P1_BOOST_EN, 0),
                        TAG, "boost");
    vTaskDelay(pdMS_TO_TICKS(200));
    return update(s_expander, AW_OUTPUT_P0, AW_P0_BUS_OUT_EN, 0);
  }
  // The measured voltage lags by up to 0.7 s after the output was on.
  for (int waited = 0; fed_from_outside(port0); waited += 20) {
    if (waited >= 1000)
      return ESP_ERR_INVALID_STATE;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  ESP_RETURN_ON_ERROR(update(s_expander, AW_OUTPUT_P1, 0, AW_P1_BOOST_EN), TAG,
                      "boost");
  if (port0 & AW_P0_BUS_OUT_EN)
    return ESP_OK;
  ESP_RETURN_ON_ERROR(precharge(port0), TAG, "5 V");
  esp_err_t err = ESP_FAIL;
  for (int retry = 0; err != ESP_OK && retry < 3; retry++)
    err = set(s_expander, AW_OUTPUT_P0, port0 | AW_P0_BUS_OUT_EN);
  return err;
}

esp_err_t m5_cores3_set_ext_output(bool on) {
  ESP_RETURN_ON_FALSE(s_bus, ESP_ERR_INVALID_STATE, TAG, "no power");
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const esp_err_t err = set_ext_output(on);
  xSemaphoreGive(s_lock);
  return err;
}

void m5_cores3_ports_power_init(void) {
  const esp_err_t err = m5_cores3_set_ext_output(true);
  if (err != ESP_OK)
    ESP_LOGW(TAG, "5 V of the ports stays off: %s", esp_err_to_name(err));
}

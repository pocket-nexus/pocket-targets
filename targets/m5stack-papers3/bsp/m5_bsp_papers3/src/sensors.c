/* SPDX-License-Identifier: MIT */
/* M5Stack PaperS3 onboard sensors:
 *  - BMI270 6-axis IMU on internal I2C (0x68)
 *  - BM8563 RTC on internal I2C (0x51)
 *  - Battery voltage ADC on GPIO 3 (ADC1_CH2, 2:1 voltage divider)
 */
#include "m5_papers3/bsp.h"
#include "bmi270.h"

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "m5_papers3_sens";

#define BMI270_I2C_ADDR 0x68
#define BM8563_I2C_ADDR 0x51
#define I2C_TIMEOUT_MS 50

/* ---- BMI270 IMU ---- */

static bool s_imu_ready = false;

esp_err_t m5_papers3_imu_init(i2c_master_bus_handle_t bus) {
  if (!bus)
    return ESP_ERR_INVALID_ARG;
  if (s_imu_ready)
    return ESP_OK;
  esp_err_t err = m5_papers3_bmi270_begin(bus, BMI270_I2C_ADDR);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "BMI270 init failed: %s", esp_err_to_name(err));
    return err;
  }
  s_imu_ready = true;
  ESP_LOGI(TAG, "BMI270 IMU ready at 0x%02X", BMI270_I2C_ADDR);
  return ESP_OK;
}

bool m5_papers3_imu_ready(void) { return s_imu_ready; }

esp_err_t m5_papers3_imu_read(m5_papers3_imu_data_t *out) {
  if (!s_imu_ready || !out)
    return ESP_ERR_INVALID_STATE;
  m5_papers3_bmi270_raw_t raw;
  esp_err_t err = m5_papers3_bmi270_read(&raw);
  if (err != ESP_OK)
    return err;
  /* ±4g -> 8192 LSB/g; ±2000 dps -> 16.384 LSB/dps */
  out->ax = (float)raw.acc[0] / 8192.0f;
  out->ay = (float)raw.acc[1] / 8192.0f;
  out->az = (float)raw.acc[2] / 8192.0f;
  out->gx = (float)raw.gyr[0] / 16.384f;
  out->gy = (float)raw.gyr[1] / 16.384f;
  out->gz = (float)raw.gyr[2] / 16.384f;
  return ESP_OK;
}

/* ---- BM8563 RTC ---- */

static i2c_master_dev_handle_t s_rtc_dev = NULL;
static bool s_rtc_ready = false;

static uint8_t bcd_to_bin(uint8_t v) { return (uint8_t)(((v >> 4) * 10) + (v & 0x0F)); }
static uint8_t bin_to_bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

esp_err_t m5_papers3_rtc_init(i2c_master_bus_handle_t bus) {
  if (!bus)
    return ESP_ERR_INVALID_ARG;
  if (s_rtc_ready)
    return ESP_OK;
  if (i2c_master_probe(bus, BM8563_I2C_ADDR, I2C_TIMEOUT_MS) != ESP_OK) {
    ESP_LOGW(TAG, "BM8563 RTC not found at 0x%02X", BM8563_I2C_ADDR);
    return ESP_ERR_NOT_FOUND;
  }
  const i2c_device_config_t cfg = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = BM8563_I2C_ADDR,
      .scl_speed_hz = M5_PAPERS3_I2C_FREQ_HZ,
  };
  esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_rtc_dev);
  if (err != ESP_OK)
    return err;
  /* Normal mode: clear STOP/TEST bits in CTRL1 (0x00) and CTRL2 (0x01). */
  const uint8_t init_cmd[3] = {0x00, 0x00, 0x00};
  err = i2c_master_transmit(s_rtc_dev, init_cmd, sizeof(init_cmd), I2C_TIMEOUT_MS);
  if (err != ESP_OK)
    return err;
  s_rtc_ready = true;
  ESP_LOGI(TAG, "BM8563 RTC ready at 0x%02X", BM8563_I2C_ADDR);
  return ESP_OK;
}

bool m5_papers3_rtc_ready(void) { return s_rtc_ready; }

esp_err_t m5_papers3_rtc_get(struct tm *out) {
  if (!s_rtc_ready || !out)
    return ESP_ERR_INVALID_STATE;
  const uint8_t reg = 0x02;
  uint8_t buf[7] = {0};
  esp_err_t err = i2c_master_transmit_receive(s_rtc_dev, &reg, 1, buf,
                                              sizeof(buf), I2C_TIMEOUT_MS);
  if (err != ESP_OK)
    return err;
  memset(out, 0, sizeof(*out));
  out->tm_sec = bcd_to_bin(buf[0] & 0x7F);
  out->tm_min = bcd_to_bin(buf[1] & 0x7F);
  out->tm_hour = bcd_to_bin(buf[2] & 0x3F);
  out->tm_mday = bcd_to_bin(buf[3] & 0x3F);
  out->tm_wday = buf[4] & 0x07;
  int mon = bcd_to_bin(buf[5] & 0x1F);
  out->tm_mon = mon > 0 ? mon - 1 : 0;
  out->tm_year = 100 + bcd_to_bin(buf[6]); /* 2000 + YY -> tm_year since 1900 */
  return ESP_OK;
}

esp_err_t m5_papers3_rtc_set(const struct tm *t) {
  if (!s_rtc_ready)
    return ESP_ERR_INVALID_STATE;
  if (!t || t->tm_sec < 0 || t->tm_sec > 59 || t->tm_min < 0 || t->tm_min > 59 ||
      t->tm_hour < 0 || t->tm_hour > 23 || t->tm_mday < 1 || t->tm_mday > 31 ||
      t->tm_mon < 0 || t->tm_mon > 11 || t->tm_wday < 0 || t->tm_wday > 6 ||
      t->tm_year < 100 || t->tm_year > 199)
    return ESP_ERR_INVALID_ARG;
  const int yr = t->tm_year - 100;
  const uint8_t cmd[8] = {
      0x02,
      bin_to_bcd((uint8_t)t->tm_sec),
      bin_to_bcd((uint8_t)t->tm_min),
      bin_to_bcd((uint8_t)t->tm_hour),
      bin_to_bcd((uint8_t)t->tm_mday),
      (uint8_t)t->tm_wday,
      bin_to_bcd((uint8_t)(t->tm_mon + 1)),
      bin_to_bcd((uint8_t)yr),
  };
  return i2c_master_transmit(s_rtc_dev, cmd, sizeof(cmd), I2C_TIMEOUT_MS);
}

/* ---- Battery Voltage ADC (GPIO 3 = ADC1_CH2, 2:1 divider) ---- */

static adc_oneshot_unit_handle_t s_adc = NULL;
static adc_cali_handle_t s_adc_cali = NULL;
static bool s_bat_ready = false;

esp_err_t m5_papers3_battery_init(void) {
  if (s_bat_ready)
    return ESP_OK;
  const adc_oneshot_unit_init_cfg_t unit_cfg = {
      .unit_id = ADC_UNIT_1,
      .ulp_mode = ADC_ULP_MODE_DISABLE,
  };
  esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "ADC unit init failed: %s", esp_err_to_name(err));
    return err;
  }
  const adc_oneshot_chan_cfg_t ch_cfg = {
      .atten = ADC_ATTEN_DB_12,
      .bitwidth = ADC_BITWIDTH_DEFAULT,
  };
  err = adc_oneshot_config_channel(s_adc, ADC_CHANNEL_2, &ch_cfg);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "ADC channel config failed: %s", esp_err_to_name(err));
    return err;
  }
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
  const adc_cali_curve_fitting_config_t cali_cfg = {
      .unit_id = ADC_UNIT_1,
      .chan = ADC_CHANNEL_2,
      .atten = ADC_ATTEN_DB_12,
      .bitwidth = ADC_BITWIDTH_DEFAULT,
  };
  if (adc_cali_create_scheme_curve_fitting(&cali_cfg, &s_adc_cali) != ESP_OK) {
    s_adc_cali = NULL;
  }
#endif
  s_bat_ready = true;
  ESP_LOGI(TAG, "Battery ADC ready on GPIO 3 (ADC1_CH2, cali=%s)",
           s_adc_cali ? "yes" : "no");
  return ESP_OK;
}

int m5_papers3_battery_read_mv(void) {
  if (!s_bat_ready || !s_adc)
    return 0;
  int sum = 0;
  int samples = 0;
  for (int i = 0; i < 4; ++i) {
    int raw = 0;
    if (adc_oneshot_read(s_adc, ADC_CHANNEL_2, &raw) == ESP_OK) {
      int mv = 0;
      if (s_adc_cali && adc_cali_raw_to_voltage(s_adc_cali, raw, &mv) == ESP_OK) {
        sum += mv;
      } else {
        sum += (raw * 3100) / 4095;
      }
      samples++;
    }
  }
  if (samples == 0)
    return 0;
  /* PaperS3 uses a 2:1 resistive divider on VBAT -> GPIO 3. */
  return (sum / samples) * 2;
}

int m5_papers3_battery_percent(int mv) {
  if (mv <= 3300)
    return 0;
  if (mv >= 4200)
    return 100;
  return ((mv - 3300) * 100) / (4200 - 3300);
}

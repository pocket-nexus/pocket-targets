/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Bring-up and the small devices. The registers of the PM1 and the IOE1 are
 * those of m5stack/M5PM1 and m5stack/M5IOE1; the order of the power-up is the
 * one of M5GFX (board_detect/m5/pmic_ops.hpp, papermono_power_on).
 */
#include "board.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "m5_papermono/bsp.h"
#include "regs.h"

static const char *TAG = "m5_papermono";

/* M5PM1 power management, 100 kHz. */
#define PM1_ADDRESS 0x6e
#define PM1_PWR_SRC 0x04 /* one bit per supply, several may be set */
#define PM1_PWR_SRC_USB (1u << 0)
#define PM1_PWR_SRC_5V_PORT (1u << 1) /* bit 2: battery */
#define PM1_PWR_CFG 0x06
#define PM1_PWR_CFG_ON 0x17 /* charging, DC-DC, LDO and LED supply */
#define PM1_I2C_CFG 0x09    /* 0: no I2C sleep */
#define PM1_WDT_CNT 0x0a    /* 0: no watchdog */
#define PM1_SYS_CMD 0x0c
#define PM1_SYS_CMD_OFF 0xa1
#define PM1_GPIO_DRV 0x13
#define PM1_GPIO_FUNC0 0x16
#define PM1_VBAT 0x22      /* mV, 16 bits */
#define PM1_PWM0_DUTY 0x30 /* 12 bits, bit 12 enables */
#define PM1_PWM_FREQ 0x34
#define PM1_FRONTLIGHT 3 /* GPIO3, PWM0 */
#define FRONTLIGHT_HZ 5000

/* M5IOE1 I/O expander, 100 kHz. Bits of its 16-bit registers. */
#define IOE1_ADDRESS 0x4f
#define IOE1_MODE 0x03 /* 1: output */
#define IOE1_OUT 0x05
#define IOE1_DRV 0x13 /* 0: push-pull */
#define IOE1_I2C_CFG 0x23
#define IOE1_EPD_POWER (1u << 2)
#define IOE1_EPD_RESET (1u << 4)   /* active low */
#define IOE1_TOUCH_RESET (1u << 5) /* active low */
#define IOE1_TOUCH_POWER (1u << 12)
#define IOE1_OUTPUTS (IOE1_EPD_POWER | IOE1_EPD_RESET | IOE1_TOUCH_RESET | IOE1_TOUCH_POWER)

/* FT6336G touch controller. */
#define TOUCH_ADDRESS 0x38
#define TOUCH_COUNT 0x02 /* then x high, x low, y high, y low of contact 1 */
#define TOUCH_G_MODE 0xa4
/* The interrupt line may go high for a moment while a finger moves. */
#define TOUCH_LINGER_US 60000

#define BATTERY_EMPTY_MV 3300
#define BATTERY_FULL_MV 4200

#define BUZZER_MODE LEDC_LOW_SPEED_MODE
#define BUZZER_TIMER LEDC_TIMER_3
#define BUZZER_CHANNEL LEDC_CHANNEL_7
#define BUZZER_DUTY 512u /* half of 10 bits */

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_pm1, s_ioe1, s_touch;
static int64_t s_touched_at;
static uint8_t s_frontlight;

static void wait_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }

i2c_master_bus_handle_t m5_papermono_i2c(void) { return s_bus; }

/* ---- Power -------------------------------------------------------------------- */

static esp_err_t ioe1_set(uint16_t pins, bool high) {
  return regs_update16(s_ioe1, IOE1_OUT, pins, high ? pins : 0);
}

static esp_err_t power_up(void) {
  ESP_RETURN_ON_ERROR(regs_add(PM1_ADDRESS, 100000, &s_pm1), TAG, "PM1");
  ESP_RETURN_ON_ERROR(regs_add(IOE1_ADDRESS, 100000, &s_ioe1), TAG, "IOE1");
  ESP_RETURN_ON_ERROR(regs_write8(s_pm1, PM1_I2C_CFG, 0), TAG, "PM1 does not answer");
  ESP_RETURN_ON_ERROR(regs_write8(s_pm1, PM1_WDT_CNT, 0), TAG, "PM1");
  ESP_RETURN_ON_ERROR(regs_update(s_pm1, PM1_PWR_CFG, PM1_PWR_CFG_ON, PM1_PWR_CFG_ON), TAG,
                      "PM1");
  /* The IOE1 starts with the supply that the PM1 has just switched on. */
  esp_err_t err = ESP_FAIL;
  for (int i = 0; i < 50 && err != ESP_OK; ++i) {
    if (i > 0)
      wait_ms(10);
    err = regs_write8(s_ioe1, IOE1_I2C_CFG, 0);
  }
  ESP_RETURN_ON_ERROR(err, TAG, "IOE1 does not answer");

  /* A touch controller that was reset while it had power may stay in reset:
   * take its supply away first. */
  ESP_RETURN_ON_ERROR(ioe1_set(IOE1_EPD_RESET | IOE1_TOUCH_RESET | IOE1_TOUCH_POWER, false), TAG,
                      "IOE1");
  ESP_RETURN_ON_ERROR(ioe1_set(IOE1_EPD_POWER, true), TAG, "IOE1");
  ESP_RETURN_ON_ERROR(regs_update16(s_ioe1, IOE1_DRV, IOE1_OUTPUTS, 0), TAG, "IOE1");
  ESP_RETURN_ON_ERROR(regs_update16(s_ioe1, IOE1_MODE, IOE1_OUTPUTS, IOE1_OUTPUTS), TAG, "IOE1");
  wait_ms(30);
  ESP_RETURN_ON_ERROR(ioe1_set(IOE1_TOUCH_POWER, true), TAG, "IOE1");
  wait_ms(20);
  return ioe1_set(IOE1_EPD_RESET | IOE1_TOUCH_RESET, true);
}

esp_err_t board_epd_reset(void) {
  ESP_RETURN_ON_ERROR(ioe1_set(IOE1_EPD_RESET, false), TAG, "IOE1");
  wait_ms(10);
  ESP_RETURN_ON_ERROR(ioe1_set(IOE1_EPD_RESET, true), TAG, "IOE1");
  wait_ms(10);
  return ESP_OK;
}

esp_err_t m5_papermono_power_off(void) {
  (void)m5_papermono_frontlight_set(0);
  ESP_RETURN_ON_ERROR(regs_write8(s_pm1, PM1_SYS_CMD, PM1_SYS_CMD_OFF), TAG, "PM1");
  wait_ms(1000);
  return ESP_FAIL;
}

esp_err_t m5_papermono_battery_read(m5_papermono_battery_t *out) {
  ESP_RETURN_ON_FALSE(out != NULL, ESP_ERR_INVALID_ARG, TAG, "no output");
  uint8_t mv[2], source;
  ESP_RETURN_ON_ERROR(regs_read(s_pm1, PM1_VBAT, mv, sizeof(mv)), TAG, "PM1");
  ESP_RETURN_ON_ERROR(regs_read(s_pm1, PM1_PWR_SRC, &source, 1), TAG, "PM1");
  out->battery_mv = (uint16_t)(mv[0] | mv[1] << 8);
  const int above = out->battery_mv - BATTERY_EMPTY_MV;
  const int level = above * 100 / (BATTERY_FULL_MV - BATTERY_EMPTY_MV);
  out->level = (uint8_t)(level < 0 ? 0 : level > 100 ? 100 : level);
  out->external_power = (source & (PM1_PWR_SRC_USB | PM1_PWR_SRC_5V_PORT)) != 0u;
  return ESP_OK;
}

/* ---- Front light ---------------------------------------------------------------- */

static esp_err_t frontlight_init(void) {
  const uint8_t hz[2] = {FRONTLIGHT_HZ & 0xff, FRONTLIGHT_HZ >> 8};
  ESP_RETURN_ON_ERROR(m5_papermono_frontlight_set(0), TAG, "PM1");
  ESP_RETURN_ON_ERROR(regs_update(s_pm1, PM1_GPIO_DRV, 1u << PM1_FRONTLIGHT, 0), TAG, "PM1");
  ESP_RETURN_ON_ERROR(regs_update(s_pm1, PM1_GPIO_FUNC0, 3u << 2 * PM1_FRONTLIGHT,
                                  3u << 2 * PM1_FRONTLIGHT),
                      TAG, "PM1");
  return regs_write(s_pm1, PM1_PWM_FREQ, hz, sizeof(hz));
}

esp_err_t m5_papermono_frontlight_set(uint8_t percent) {
  if (percent > 100u)
    percent = 100u;
  /* The square of the brightness, so that equal steps look equal. */
  uint32_t duty = (uint32_t)percent * percent * 4095u / 10000u;
  if (percent > 0u && duty == 0u)
    duty = 1u;
  const uint8_t bytes[2] = {(uint8_t)duty, (uint8_t)(duty >> 8 | (percent > 0u ? 0x10u : 0u))};
  const esp_err_t err = regs_write(s_pm1, PM1_PWM0_DUTY, bytes, sizeof(bytes));
  if (err == ESP_OK)
    s_frontlight = percent;
  return err;
}

uint8_t m5_papermono_frontlight_get(void) { return s_frontlight; }

/* ---- Keys and touch --------------------------------------------------------------- */

static esp_err_t inputs_init(void) {
  const gpio_config_t pins = {
      .pin_bit_mask = 1ull << M5_PAPERMONO_PIN_KEY1 | 1ull << M5_PAPERMONO_PIN_KEY2 |
                      1ull << M5_PAPERMONO_PIN_TOUCH_INT,
      .mode = GPIO_MODE_INPUT,
      .pull_up_en = GPIO_PULLUP_ENABLE,
  };
  return gpio_config(&pins);
}

bool m5_papermono_key(unsigned key) {
  return gpio_get_level(key == 1u ? M5_PAPERMONO_PIN_KEY1 : M5_PAPERMONO_PIN_KEY2) == 0;
}

static esp_err_t touch_init(void) {
  ESP_RETURN_ON_ERROR(regs_add(TOUCH_ADDRESS, 400000, &s_touch), TAG, "touch");
  /* It answers about 300 ms after its reset. */
  esp_err_t err = ESP_FAIL;
  for (int i = 0; i < 50 && err != ESP_OK; ++i) {
    wait_ms(10);
    err = i2c_master_probe(s_bus, TOUCH_ADDRESS, 10);
  }
  /* The interrupt line is low for as long as there is a contact. */
  if (err == ESP_OK)
    err = regs_write8(s_touch, TOUCH_G_MODE, 0);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "the touch controller does not answer: %s", esp_err_to_name(err));
    i2c_master_bus_rm_device(s_touch);
    s_touch = NULL;
  }
  return ESP_OK;
}

bool m5_papermono_touch_read(uint16_t *x, uint16_t *y) {
  if (s_touch == NULL)
    return false;
  const int64_t now = esp_timer_get_time();
  if (gpio_get_level(M5_PAPERMONO_PIN_TOUCH_INT) != 0 &&
      (s_touched_at == 0 || now - s_touched_at > TOUCH_LINGER_US))
    return false;
  uint8_t data[5];
  if (regs_read(s_touch, TOUCH_COUNT, data, sizeof(data)) != ESP_OK)
    return false;
  const unsigned count = data[0] & 0x0fu;
  if (count == 0u || count > 2u) {
    s_touched_at = 0;
    return false;
  }
  s_touched_at = now;
  const unsigned px = (data[1] & 0x0fu) << 8 | data[2], py = (data[3] & 0x0fu) << 8 | data[4];
  *x = (uint16_t)(px < M5_PAPERMONO_WIDTH ? px : M5_PAPERMONO_WIDTH - 1);
  *y = (uint16_t)(py < M5_PAPERMONO_HEIGHT ? py : M5_PAPERMONO_HEIGHT - 1);
  return true;
}

/* ---- Buzzer ------------------------------------------------------------------------- */

static esp_err_t buzzer_init(void) {
  const ledc_timer_config_t timer = {
      .speed_mode = BUZZER_MODE,
      .duty_resolution = LEDC_TIMER_10_BIT,
      .timer_num = BUZZER_TIMER,
      .freq_hz = 2000,
      .clk_cfg = LEDC_AUTO_CLK,
  };
  ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "buzzer timer");
  const ledc_channel_config_t channel = {
      .gpio_num = M5_PAPERMONO_PIN_BUZZER,
      .speed_mode = BUZZER_MODE,
      .channel = BUZZER_CHANNEL,
      .timer_sel = BUZZER_TIMER,
  };
  return ledc_channel_config(&channel);
}

esp_err_t m5_papermono_buzzer(uint32_t hz, uint8_t volume) {
  if (volume > 100u)
    volume = 100u;
  uint32_t duty = 0;
  if (hz != 0u && volume != 0u) {
    ESP_RETURN_ON_FALSE(hz >= 40u && hz <= 12000u, ESP_ERR_INVALID_ARG, TAG, "tone");
    ESP_RETURN_ON_ERROR(ledc_set_freq(BUZZER_MODE, BUZZER_TIMER, hz), TAG, "buzzer");
    /* The pulse width sets the loudness; a square makes the steps even. */
    duty = BUZZER_DUTY * volume * volume / 10000u;
    duty = duty != 0u ? duty : 1u;
  }
  ESP_RETURN_ON_ERROR(ledc_set_duty(BUZZER_MODE, BUZZER_CHANNEL, duty), TAG, "buzzer");
  return ledc_update_duty(BUZZER_MODE, BUZZER_CHANNEL);
}

/* ---- Bring-up ----------------------------------------------------------------------- */

esp_err_t m5_papermono_init(void) {
  ESP_RETURN_ON_FALSE(s_bus == NULL, ESP_ERR_INVALID_STATE, TAG, "already started");
  const i2c_master_bus_config_t bus = {
      .i2c_port = I2C_NUM_0,
      .sda_io_num = M5_PAPERMONO_PIN_I2C_SDA,
      .scl_io_num = M5_PAPERMONO_PIN_I2C_SCL,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = 7,
      .flags.enable_internal_pullup = true,
  };
  ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus, &s_bus), TAG, "I2C bus");
  ESP_RETURN_ON_ERROR(regs_init(s_bus), TAG, "I2C lock");
  ESP_RETURN_ON_ERROR(inputs_init(), TAG, "inputs");
  ESP_RETURN_ON_ERROR(power_up(), TAG, "power");
  ESP_RETURN_ON_ERROR(m5_papermono_epd_start(), TAG, "panel");
  ESP_RETURN_ON_ERROR(frontlight_init(), TAG, "front light");
  ESP_RETURN_ON_ERROR(buzzer_init(), TAG, "buzzer");
  return touch_init();
}

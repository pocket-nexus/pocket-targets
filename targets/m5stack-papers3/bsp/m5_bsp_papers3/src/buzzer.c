/* SPDX-License-Identifier: MIT */
/* M5Stack PaperS3 onboard passive buzzer driver (GPIO 21 via LEDC PWM). */
#include "m5_papers3/bsp.h"

#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "m5_papers3_buz";

#define BUZZER_LEDC_MODE LEDC_LOW_SPEED_MODE
#define BUZZER_LEDC_TIMER LEDC_TIMER_0
#define BUZZER_LEDC_CHANNEL LEDC_CHANNEL_0
#define BUZZER_LEDC_RES LEDC_TIMER_10_BIT
#define BUZZER_DUTY_MAX (1u << 9) /* 50% duty for maximum passive buzzer volume */

static bool s_ready = false;
static SemaphoreHandle_t s_lock = NULL;
static esp_timer_handle_t s_timer = NULL;

static void buzzer_hw_set(uint32_t freq_hz, uint8_t volume) {
  if (freq_hz == 0 || volume == 0) {
    (void)ledc_set_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL, 0);
    (void)ledc_update_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL);
    return;
  }
  if (freq_hz < 100u)
    freq_hz = 100u;
  if (freq_hz > 10000u)
    freq_hz = 10000u;
  if (volume > 100u)
    volume = 100u;
  const uint32_t duty = (BUZZER_DUTY_MAX * (uint32_t)volume) / 100u;
  (void)ledc_set_freq(BUZZER_LEDC_MODE, BUZZER_LEDC_TIMER, freq_hz);
  (void)ledc_set_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL, duty);
  (void)ledc_update_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL);
}

static void buzzer_timer_cb(void *arg) {
  (void)arg;
  if (!s_lock)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  buzzer_hw_set(0, 0);
  xSemaphoreGive(s_lock);
}

esp_err_t m5_papers3_buzzer_init(void) {
  if (s_ready)
    return ESP_OK;

  const ledc_timer_config_t timer_cfg = {
      .speed_mode = BUZZER_LEDC_MODE,
      .duty_resolution = BUZZER_LEDC_RES,
      .timer_num = BUZZER_LEDC_TIMER,
      .freq_hz = 2000,
      .clk_cfg = LEDC_AUTO_CLK,
  };
  esp_err_t err = ledc_timer_config(&timer_cfg);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "LEDC timer config failed: %s", esp_err_to_name(err));
    return err;
  }

  const ledc_channel_config_t ch_cfg = {
      .gpio_num = M5_PAPERS3_BUZZER_GPIO,
      .speed_mode = BUZZER_LEDC_MODE,
      .channel = BUZZER_LEDC_CHANNEL,
      .intr_type = LEDC_INTR_DISABLE,
      .timer_sel = BUZZER_LEDC_TIMER,
      .duty = 0,
      .hpoint = 0,
  };
  err = ledc_channel_config(&ch_cfg);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "LEDC channel config failed: %s", esp_err_to_name(err));
    return err;
  }

  s_lock = xSemaphoreCreateMutex();
  if (!s_lock)
    return ESP_ERR_NO_MEM;

  const esp_timer_create_args_t targs = {
      .callback = buzzer_timer_cb,
      .arg = NULL,
      .dispatch_method = ESP_TIMER_TASK,
      .name = "papers3_buz",
  };
  err = esp_timer_create(&targs, &s_timer);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "esp_timer_create failed: %s", esp_err_to_name(err));
    return err;
  }

  s_ready = true;
  ESP_LOGI(TAG, "Buzzer ready on GPIO %d", M5_PAPERS3_BUZZER_GPIO);
  return ESP_OK;
}

esp_err_t m5_papers3_buzzer_beep(uint32_t freq_hz, uint32_t duration_ms,
                                 uint8_t volume) {
  if (!s_ready) {
    esp_err_t err = m5_papers3_buzzer_init();
    if (err != ESP_OK)
      return err;
  }
  if (freq_hz == 0 || duration_ms == 0 || volume == 0) {
    m5_papers3_buzzer_stop();
    return ESP_OK;
  }
  if (duration_ms < 10u)
    duration_ms = 10u;
  if (duration_ms > 5000u)
    duration_ms = 5000u;

  xSemaphoreTake(s_lock, portMAX_DELAY);
  (void)esp_timer_stop(s_timer);
  buzzer_hw_set(freq_hz, volume);
  (void)esp_timer_start_once(s_timer, (uint64_t)duration_ms * 1000ULL);
  xSemaphoreGive(s_lock);
  return ESP_OK;
}

void m5_papers3_buzzer_stop(void) {
  if (!s_ready || !s_lock)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  (void)esp_timer_stop(s_timer);
  buzzer_hw_set(0, 0);
  xSemaphoreGive(s_lock);
}

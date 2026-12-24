/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Sugarat provider of the standard driver interfaces. State and events go
 * out through the generated pocket_drv_* publishers; the generated request
 * dispatcher calls the method functions below on the app task.
 *
 *   battery    level / voltageMv every 1 s; external = USB 5 V detect;
 *              charging = external and level < 100 (the board has no
 *              charge-status pin); low when level falls below 15 % on battery
 *   backlight  LEDC on GPIO13; setLevel(.., persist) stores it in NVS
 *   tone       sine on the I2S speaker, peak 8000 at volume 100
 *   key        GPIO6: click (< 1200 ms), longPress (>= 1200 ms)
 *   power      longPress also posts shutdownRequested; releasing the key
 *              after a long press powers off, as the SDGOODS firmware does
 *   imu        QMI8658 sampled at setRate(hz), 0..100 Hz (0 at boot)
 */
#include "sugarat_round_drivers.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "pocket_drivers_gen.h"
#include "sugarat/round.h"
#include <math.h>

static const char *TAG = "sugarat_round_drivers";

#define POLL_MS 10
#define DEBOUNCE_MS 30
#define LONG_PRESS_MS 1200
#define BATTERY_PERIOD_MS 1000
#define UPTIME_PERIOD_MS 250
#define LOW_BATTERY_LEVEL 15
#define TONE_PEAK 8000.0f
#define TONE_CHUNK_FRAMES 160 /* 10 ms */
#define NVS_NAMESPACE "sugarat"
#define NVS_BACKLIGHT "backlight"

typedef struct {
  int32_t hz;
  int32_t ms; /* 0: stop */
} tone_cmd_t;

static QueueHandle_t s_tones;
static volatile int32_t s_volume = 60;
static volatile int32_t s_imu_period_ms; /* 0: stopped */

/* ------------------------------ methods --------------------------------- */

void pocket_drv_backlight_setLevel(int32_t level, bool persist) {
  if (level < 0)
    level = 0;
  if (level > 100)
    level = 100;
  if (sugarat_round_backlight_set((uint8_t)level) != ESP_OK)
    return;
  pocket_drv_backlight_set_level(level);
  if (!persist)
    return;
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
    (void)nvs_set_u8(nvs, NVS_BACKLIGHT, (uint8_t)level);
    (void)nvs_commit(nvs);
    nvs_close(nvs);
  }
}

void pocket_drv_tone_play(int32_t hz, int32_t ms) {
  if (hz <= 0 || hz >= SUGARAT_ROUND_AUDIO_SAMPLE_RATE / 2 || ms <= 0)
    return;
  const tone_cmd_t cmd = {.hz = hz, .ms = ms};
  (void)xQueueOverwrite(s_tones, &cmd);
}

void pocket_drv_tone_stop(void) {
  const tone_cmd_t cmd = {0};
  (void)xQueueOverwrite(s_tones, &cmd);
}

void pocket_drv_tone_setVolume(int32_t volume) {
  s_volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
  pocket_drv_tone_set_volume(s_volume);
}

void pocket_drv_power_powerOff(void) {
  ESP_LOGI(TAG, "power off");
  sugarat_round_power_off();
  /* On USB power the latch does not cut the supply: deep sleep instead,
   * woken by the key. */
  vTaskDelay(pdMS_TO_TICKS(200));
  esp_sleep_enable_ext0_wakeup(SUGARAT_ROUND_PIN_KEY, 0);
  esp_deep_sleep_start();
}

void pocket_drv_power_reboot(void) { esp_restart(); }

void pocket_drv_power_sleep(int32_t ms) {
  const uint8_t backlight = sugarat_round_backlight_get();
  (void)sugarat_round_backlight_set(0);
  if (ms > 0)
    esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000);
  gpio_wakeup_enable(SUGARAT_ROUND_PIN_KEY, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_light_sleep_start();
  gpio_wakeup_disable(SUGARAT_ROUND_PIN_KEY);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  (void)sugarat_round_backlight_set(backlight);
}

void pocket_drv_imu_setRate(int32_t hz) {
  if (hz <= 0) {
    s_imu_period_ms = 0;
    return;
  }
  if (hz > 100)
    hz = 100;
  s_imu_period_ms = 1000 / hz;
}

/* ------------------------------- tasks ---------------------------------- */

static void tone_task(void *arg) {
  (void)arg;
  static int16_t frames[TONE_CHUNK_FRAMES * 2];
  tone_cmd_t cmd = {0};
  float phase = 0.0f;
  for (;;) {
    if (cmd.ms <= 0) {
      (void)sugarat_round_audio_idle();
      (void)xQueueReceive(s_tones, &cmd, portMAX_DELAY);
      phase = 0.0f;
      continue;
    }
    tone_cmd_t next;
    if (xQueueReceive(s_tones, &next, 0) == pdTRUE) {
      cmd = next;
      continue;
    }
    const float step = 2.0f * (float)M_PI * (float)cmd.hz /
                       (float)SUGARAT_ROUND_AUDIO_SAMPLE_RATE;
    const float amplitude = TONE_PEAK * (float)s_volume / 100.0f;
    for (int i = 0; i < TONE_CHUNK_FRAMES; i++) {
      const int16_t sample = (int16_t)(amplitude * sinf(phase));
      frames[i * 2] = sample;
      frames[i * 2 + 1] = sample;
      phase += step;
      if (phase > 2.0f * (float)M_PI)
        phase -= 2.0f * (float)M_PI;
    }
    (void)sugarat_round_audio_write(frames, TONE_CHUNK_FRAMES, 100);
    cmd.ms -= TONE_CHUNK_FRAMES * 1000 / SUGARAT_ROUND_AUDIO_SAMPLE_RATE;
  }
}

static void publish_battery(bool *low_sent) {
  sugarat_round_battery_t b;
  if (sugarat_round_battery_read(&b) != ESP_OK)
    return;
  pocket_drv_battery_set_level(b.level);
  pocket_drv_battery_set_voltageMv(b.battery_mv);
  pocket_drv_battery_set_external(b.usb_power);
  pocket_drv_battery_set_charging(b.usb_power && b.level < 100);
  if (!b.usb_power && b.level < LOW_BATTERY_LEVEL && !*low_sent) {
    pocket_drv_battery_emit_low(b.level);
    *low_sent = true;
  } else if (b.usb_power || b.level >= LOW_BATTERY_LEVEL + 5) {
    *low_sent = false;
  }
}

static void sample_task(void *arg) {
  (void)arg;
  TickType_t wake = xTaskGetTickCount();
  int64_t battery_at = 0, uptime_at = 0, imu_at = 0;
  int64_t press_start = 0, change_at = 0;
  bool raw_last = false, pressed = false, long_sent = false, low_sent = false;
  for (;;) {
    const int64_t now = esp_timer_get_time() / 1000;

    const bool raw = sugarat_round_key_pressed();
    if (raw != raw_last) {
      raw_last = raw;
      change_at = now;
    }
    if (raw != pressed && now - change_at >= DEBOUNCE_MS) {
      pressed = raw;
      pocket_drv_key_set_pressed(pressed);
      if (pressed) {
        press_start = now;
        long_sent = false;
      } else if (long_sent) {
        pocket_drv_power_powerOff();
      } else {
        pocket_drv_key_emit_click();
      }
    }
    if (pressed && !long_sent && now - press_start >= LONG_PRESS_MS) {
      long_sent = true;
      pocket_drv_key_emit_longPress();
      pocket_drv_power_emit_shutdownRequested();
    }

    if (now - battery_at >= BATTERY_PERIOD_MS) {
      battery_at = now;
      publish_battery(&low_sent);
    }
    if (now - uptime_at >= UPTIME_PERIOD_MS) {
      uptime_at = now;
      pocket_drv_power_set_uptimeMs((double)now);
    }
    const int32_t imu_period = s_imu_period_ms;
    if (imu_period > 0 && now - imu_at >= imu_period) {
      imu_at = now;
      sugarat_round_imu_sample_t s;
      if (sugarat_round_imu_read(&s) == ESP_OK) {
        pocket_drv_imu_set_accel(s.accel, 3);
        pocket_drv_imu_set_gyro(s.gyro, 3);
      }
    }
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(POLL_MS));
  }
}

void sugarat_round_drivers_init(void) {
  uint8_t backlight = sugarat_round_backlight_get();
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
    uint8_t saved;
    if (nvs_get_u8(nvs, NVS_BACKLIGHT, &saved) == ESP_OK && saved <= 100)
      backlight = saved;
    nvs_close(nvs);
  }
  pocket_drv_backlight_setLevel(backlight, false);
  pocket_drv_tone_set_volume(s_volume);
  pocket_drv_key_set_pressed(false);

  s_tones = xQueueCreate(1, sizeof(tone_cmd_t));
  if (!s_tones || sugarat_round_audio_init() != ESP_OK ||
      xTaskCreatePinnedToCore(tone_task, "sugarat_round_tone", 4096, NULL, 5, NULL,
                              0) != pdPASS)
    ESP_LOGE(TAG, "tone output unavailable");
  if (xTaskCreatePinnedToCore(sample_task, "sugarat_round_drv", 4096, NULL, 3, NULL,
                              0) != pdPASS)
    ESP_LOGE(TAG, "sampling task not started");
}

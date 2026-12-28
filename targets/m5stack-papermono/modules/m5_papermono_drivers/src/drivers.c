/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * PaperMono provider of driver interfaces. State and events go out through the
 * generated pocket_drv_* publishers; the generated request dispatcher calls the
 * method functions below.
 *
 *   battery    level / voltageMv every 2 s from the PM1; charging = external and
 *              level < 100 (the charger's status is not read); low when the level
 *              falls below 15 % on battery
 *   backlight  the front light, PM1 PWM0; setLevel(.., persist) stores it in NVS
 *   tone       the buzzer on GPIO42, a square wave
 *   power      powerOff and sleep wait until the panel shows the last frame
 *   epaper     clean and the measuring chart; scans per second
 */
#include "m5_papermono_drivers.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "m5_papermono/bsp.h"
#include "nvs.h"
#include "pocket_drivers_gen.h"

static const char *TAG = "m5_papermono_drv";

#define PERIOD_MS 500
#define BATTERY_PERIODS 4
#define LOW_BATTERY_LEVEL 15
#define REST_TIMEOUT_MS 3000
#define NVS_NAMESPACE "papermono"
#define NVS_FRONTLIGHT "frontlight"

static volatile uint8_t s_volume = 60;
static esp_timer_handle_t s_tone_end;

/* ---- Methods ------------------------------------------------------------------ */

static int32_t percent(int32_t value) { return value < 0 ? 0 : value > 100 ? 100 : value; }

void pocket_drv_backlight_setLevel(int32_t level, bool persist) {
  level = percent(level);
  if (m5_papermono_frontlight_set((uint8_t)level) != ESP_OK)
    return;
  pocket_drv_backlight_set_level(level);
  if (!persist)
    return;
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
    (void)nvs_set_u8(nvs, NVS_FRONTLIGHT, (uint8_t)level);
    (void)nvs_commit(nvs);
    nvs_close(nvs);
  }
}

void pocket_drv_tone_stop(void) {
  (void)esp_timer_stop(s_tone_end);
  (void)m5_papermono_buzzer(0, 0);
}

static void tone_ended(void *arg) {
  (void)arg;
  (void)m5_papermono_buzzer(0, 0);
}

void pocket_drv_tone_play(int32_t hz, int32_t ms) {
  if (hz <= 0 || ms <= 0)
    return;
  (void)esp_timer_stop(s_tone_end);
  if (m5_papermono_buzzer((uint32_t)hz, s_volume) == ESP_OK)
    (void)esp_timer_start_once(s_tone_end, (uint64_t)ms * 1000u);
}

void pocket_drv_tone_setVolume(int32_t volume) {
  s_volume = (uint8_t)percent(volume);
  pocket_drv_tone_set_volume(s_volume);
}

void pocket_drv_power_powerOff(void) {
  ESP_LOGI(TAG, "power off");
  (void)m5_papermono_epd_rest(REST_TIMEOUT_MS);
  (void)m5_papermono_power_off();
}

void pocket_drv_power_reboot(void) {
  (void)m5_papermono_epd_rest(REST_TIMEOUT_MS);
  esp_restart();
}

/* Light sleep, until a key, the touch panel or the timer. */
void pocket_drv_power_sleep(int32_t ms) {
  static const gpio_num_t pins[] = {M5_PAPERMONO_PIN_KEY1, M5_PAPERMONO_PIN_KEY2,
                                    M5_PAPERMONO_PIN_TOUCH_INT};
  (void)m5_papermono_epd_rest(REST_TIMEOUT_MS);
  const uint8_t light = m5_papermono_frontlight_get();
  (void)m5_papermono_frontlight_set(0);
  if (ms > 0)
    esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000u);
  for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i)
    gpio_wakeup_enable(pins[i], GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_light_sleep_start();
  for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i)
    gpio_wakeup_disable(pins[i]);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  (void)m5_papermono_frontlight_set(light);
}

void pocket_drv_epaper_clean(void) { m5_papermono_epd_clean(); }

void pocket_drv_epaper_chart(int32_t ms) {
  if (ms > 0)
    m5_papermono_epd_chart((uint32_t)ms);
}

/* ---- State ---------------------------------------------------------------------- */

static void publish_battery(bool *low_sent) {
  m5_papermono_battery_t b;
  if (m5_papermono_battery_read(&b) != ESP_OK)
    return;
  pocket_drv_battery_set_level(b.level);
  pocket_drv_battery_set_voltageMv(b.battery_mv);
  pocket_drv_battery_set_external(b.external_power);
  pocket_drv_battery_set_charging(b.external_power && b.level < 100);
  if (!b.external_power && b.level < LOW_BATTERY_LEVEL && !*low_sent) {
    pocket_drv_battery_emit_low(b.level);
    *low_sent = true;
  } else if (b.external_power || b.level >= LOW_BATTERY_LEVEL + 5) {
    *low_sent = false;
  }
}

static void sample_task(void *arg) {
  (void)arg;
  TickType_t wake = xTaskGetTickCount();
  bool low_sent = false;
  uint32_t scans = 0;
  for (unsigned i = 0;; ++i) {
    if (i % BATTERY_PERIODS == 0)
      publish_battery(&low_sent);
    pocket_drv_power_set_uptimeMs((double)(esp_timer_get_time() / 1000));
    m5_papermono_epd_stats stats;
    m5_papermono_epd_stats_get(&stats);
    pocket_drv_epaper_set_rate((int32_t)((stats.scans - scans) * 1000u / PERIOD_MS));
    pocket_drv_epaper_set_writeUs((int32_t)stats.write_us);
    scans = stats.scans;
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(PERIOD_MS));
  }
}

void m5_papermono_drivers_init(void) {
  uint8_t light = 0;
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
    uint8_t saved;
    if (nvs_get_u8(nvs, NVS_FRONTLIGHT, &saved) == ESP_OK && saved <= 100u)
      light = saved;
    nvs_close(nvs);
  }
  pocket_drv_backlight_setLevel(light, false);
  pocket_drv_tone_set_volume(s_volume);
  const esp_timer_create_args_t timer = {.callback = tone_ended, .name = "tone"};
  ESP_ERROR_CHECK(esp_timer_create(&timer, &s_tone_end));
  if (xTaskCreatePinnedToCore(sample_task, "papermono_drv", 4096, NULL, 2, NULL, 0) != pdPASS)
    ESP_LOGE(TAG, "sampling task not started");
}

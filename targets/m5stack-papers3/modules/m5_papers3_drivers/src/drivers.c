/* SPDX-License-Identifier: MIT */
/*
 * PaperS3 provider of standard driver interfaces (`battery`, `imu`, `tone`)
 * and `m5stack.papers3.epaper`.
 */
#include "m5_papers3_drivers.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "m5_papers3/bsp.h"
#include "m5_target/papers3.h"
#include "pocket_drivers_gen.h"
#include <stdatomic.h>

static const char *TAG = "m5_papers3_drv";

#define TICK_MS 50
#define BATTERY_TICKS (2000 / TICK_MS)
#define EPAPER_PERIOD_MS 500
#define EPAPER_TICKS (EPAPER_PERIOD_MS / TICK_MS)
#define LOW_BATTERY_LEVEL 15

static atomic_int s_tone_volume = 80;
static atomic_int s_imu_rate_hz = 0;

static int32_t clamp_percent(int32_t value) {
  return value < 0 ? 0 : value > 100 ? 100 : value;
}

/* ---- tone ------------------------------------------------------------------- */

void pocket_drv_tone_play(int32_t hz, int32_t ms) {
  if (hz <= 0 || ms <= 0)
    return;
  const uint8_t vol = (uint8_t)atomic_load(&s_tone_volume);
  (void)m5_papers3_buzzer_beep((uint32_t)hz, (uint32_t)ms, vol);
}

void pocket_drv_tone_stop(void) { m5_papers3_buzzer_stop(); }

void pocket_drv_tone_setVolume(int32_t volume) {
  const int32_t v = clamp_percent(volume);
  atomic_store(&s_tone_volume, (int)v);
  pocket_drv_tone_set_volume(v);
}

/* ---- imu -------------------------------------------------------------------- */

void pocket_drv_imu_setRate(int32_t hz) {
  if (hz < 0)
    hz = 0;
  if (hz > 20)
    hz = 20;
  if (hz > 0 && !m5_papers3_imu_ready()) {
    m5_papers3_handles_t *h = m5_target_papers3_handles();
    if (h && h->i2c_bus)
      (void)m5_papers3_imu_init(h->i2c_bus);
  }
  atomic_store(&s_imu_rate_hz, (int)hz);
}

/* ---- epaper ----------------------------------------------------------------- */

void pocket_drv_epaper_fullRefresh(void) { m5_papers3_epd_full_update(); }

void pocket_drv_epaper_clean(void) { m5_papers3_epd_clear_white(); }

void pocket_drv_epaper_setMode(int32_t mode) {
  const m5_papers3_epd_mode_t m =
      mode == 0 ? M5_PAPERS3_EPD_MODE_4BPP : M5_PAPERS3_EPD_MODE_1BPP;
  (void)m5_papers3_epd_set_mode(m);
  pocket_drv_epaper_set_mode((int32_t)m);
}

/* ---- Periodic state publisher ----------------------------------------------- */

static void publish_battery(bool *low_sent) {
  const int mv = m5_papers3_battery_read_mv();
  if (mv <= 0)
    return;
  const int level = m5_papers3_battery_percent(mv);
  pocket_drv_battery_set_voltageMv(mv);
  pocket_drv_battery_set_level(level);
  pocket_drv_battery_set_charging(false);
  pocket_drv_battery_set_external(false);
  if (level < LOW_BATTERY_LEVEL && !*low_sent) {
    pocket_drv_battery_emit_low(level);
    *low_sent = true;
  } else if (level >= LOW_BATTERY_LEVEL + 5) {
    *low_sent = false;
  }
}

static void sample_task(void *arg) {
  (void)arg;
  TickType_t wake = xTaskGetTickCount();
  bool low_sent = false;
  uint32_t prev_scans = 0;
  uint32_t imu_accum_ms = 0;

  for (uint32_t tick = 0;; ++tick) {
    if (tick % BATTERY_TICKS == 0)
      publish_battery(&low_sent);

    if (tick % EPAPER_TICKS == 0) {
      m5_papers3_epd_stats_t st;
      m5_papers3_epd_get_stats(&st);
      const uint32_t rate = (st.scans - prev_scans) * 1000u / EPAPER_PERIOD_MS;
      prev_scans = st.scans;
      pocket_drv_epaper_set_mode((int32_t)st.mode);
      pocket_drv_epaper_set_scanRate((int32_t)rate);
      pocket_drv_epaper_set_scanUs((int32_t)st.last_scan_us);
    }

    const int rate = atomic_load(&s_imu_rate_hz);
    if (rate > 0 && m5_papers3_imu_ready()) {
      imu_accum_ms += TICK_MS;
      const uint32_t interval_ms = (uint32_t)(1000 / rate);
      if (imu_accum_ms >= interval_ms) {
        imu_accum_ms = 0;
        m5_papers3_imu_data_t imu;
        if (m5_papers3_imu_read(&imu) == ESP_OK) {
          const float accel[3] = {imu.ax, imu.ay, imu.az};
          const float gyro[3] = {imu.gx, imu.gy, imu.gz};
          pocket_drv_imu_set_accel(accel, 3);
          pocket_drv_imu_set_gyro(gyro, 3);
        }
      }
    } else {
      imu_accum_ms = 0;
    }

    vTaskDelayUntil(&wake, pdMS_TO_TICKS(TICK_MS));
  }
}

void m5_papers3_drivers_init(void) {
  (void)m5_papers3_battery_init();
  (void)m5_papers3_buzzer_init();
  pocket_drv_tone_set_volume(atomic_load(&s_tone_volume));
  pocket_drv_epaper_set_mode((int32_t)m5_papers3_epd_get_mode());

  if (xTaskCreatePinnedToCore(sample_task, "papers3_drv", 4096, NULL, 2, NULL,
                              0) != pdPASS) {
    ESP_LOGE(TAG, "sampling task not started");
  }
}

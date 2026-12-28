/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* The task that scans the panel. */
#include "m5_papermono/epd.h"

#include <stdatomic.h>
#include <string.h>

#include "board.h"
#include "epd_diff.h"
#include "epd_drive.h"
#include "epd_panel.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "m5_papermono_epd";

#define TASK_PRIORITY 10
#define TASK_CORE 0
#define TASK_STACK 4096

/* The supply stays on between changes: switching it on delays a change. */
#define KEEP_ALIVE_MS 3000u
#define RETRY_MS 1000u

#if CONFIG_M5_PAPERMONO_EPD_1BPP
static diff_drive *s_diff;
static SemaphoreHandle_t s_submit;
static _Atomic bool s_clean;
#else
static drive s_drive;
#endif
static TaskHandle_t s_task;
static m5_papermono_epd_stats s_stats;
static portMUX_TYPE s_stats_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_scanned_at; /* start of the last scan */
static _Atomic uint32_t s_chart_ms;
static _Atomic bool s_rest_wanted; /* switch the supply off as soon as nothing is left to do */
static _Atomic bool s_resting;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

/* ---- API ----------------------------------------------------------------------------- */

#if CONFIG_M5_PAPERMONO_EPD_1BPP
void m5_papermono_epd_write(unsigned row, unsigned column,
                            const m5_papermono_epd_block *content) {
  if (row < DRIVE_ROWS && column < DRIVE_COLUMNS)
    diff_put(s_diff, row, column, content);
}

void m5_papermono_epd_commit(void) {
  xSemaphoreTake(s_submit, portMAX_DELAY);
  const bool changed = diff_commit(s_diff);
  xSemaphoreGive(s_submit);
  if (changed)
    xTaskNotifyGive(s_task);
}

void m5_papermono_epd_clean(void) {
  atomic_store(&s_clean, true);
  xTaskNotifyGive(s_task);
}
#else
void m5_papermono_epd_write(unsigned row, unsigned column,
                            const m5_papermono_epd_block *content) {
  if (row < DRIVE_ROWS && column < DRIVE_COLUMNS)
    (void)drive_put(&s_drive, row, column, content);
}

void m5_papermono_epd_commit(void) {
  for (unsigned row = 0; row < DRIVE_ROWS; ++row)
    if (atomic_load_explicit(&s_drive.changed[row], memory_order_relaxed) != 0u) {
      xTaskNotifyGive(s_task);
      return;
    }
}

void m5_papermono_epd_clean(void) {
  drive_clean(&s_drive);
  xTaskNotifyGive(s_task);
}
#endif

void m5_papermono_epd_chart(uint32_t ms) {
  atomic_store(&s_chart_ms, ms);
  xTaskNotifyGive(s_task);
}

esp_err_t m5_papermono_epd_rest(uint32_t timeout_ms) {
  const uint32_t start = now_ms();
  atomic_store(&s_rest_wanted, true);
  do {
    /* The task looks at the content again before it says that it rests. */
    atomic_store(&s_resting, false);
    xTaskNotifyGive(s_task);
    vTaskDelay(pdMS_TO_TICKS(20) + 1);
  } while (!atomic_load(&s_resting) && now_ms() - start < timeout_ms);
  atomic_store(&s_rest_wanted, false);
  return atomic_load(&s_resting) ? ESP_OK : ESP_ERR_TIMEOUT;
}

void m5_papermono_epd_stats_get(m5_papermono_epd_stats *out) {
  portENTER_CRITICAL(&s_stats_lock);
  *out = s_stats;
  portEXIT_CRITICAL(&s_stats_lock);
}

/* ---- Scans ---------------------------------------------------------------------------- */

#if CONFIG_M5_PAPERMONO_EPD_1BPP
static esp_err_t wipe(bool border) {
  const esp_err_t err = epd_panel_scan(diff_clear_lut, border, NULL);
  if (err == ESP_OK) {
    xSemaphoreTake(s_submit, portMAX_DELAY);
    diff_restart(s_diff);
    xSemaphoreGive(s_submit);
  }
  return err;
}

static esp_err_t scan_pair(void) {
  const int64_t started = esp_timer_get_time();
  /* An activation uses the entire RAM, even if the previous transfer was a
   * window. Rewrite both images so stale differences cannot fire again. */
  for (unsigned column = 0; column < DRIVE_COLUMNS; ++column) {
    epd_panel_planes *const planes = epd_panel_planes_get();
    diff_column(s_diff, column, planes->bw, planes->red);
    epd_panel_write(planes, column, 0, DRIVE_ROWS);
  }
  epd_panel_flush();
  const int64_t written = esp_timer_get_time();
  uint32_t busy_us = 0;
  const esp_err_t err = epd_panel_scan(diff_lut, false, &busy_us);
  if (err != ESP_OK)
    return err;
  diff_complete(s_diff);
  portENTER_CRITICAL(&s_stats_lock);
  ++s_stats.scans;
  s_stats.frame_us = busy_us / (DIFF_FRAMES + 1u);
  s_stats.period_us = (uint32_t)(started - s_scanned_at);
  s_stats.write_us = (uint32_t)(written - started);
  s_stats.write_bytes = 2u * sizeof(diff_image);
  portEXIT_CRITICAL(&s_stats_lock);
  s_scanned_at = started;
#if CONFIG_M5_PAPERMONO_EPD_LOG
  if (s_stats.scans <= 3u)
    ESP_LOGI(TAG, "1bpp scan %u: RAM %u bytes in %u us, BUSY %u us", (unsigned)s_stats.scans,
             (unsigned)s_stats.write_bytes, (unsigned)s_stats.write_us, (unsigned)busy_us);
#endif
  return ESP_OK;
}

static esp_err_t refresh_binary(uint32_t chart, bool *idle) {
  *idle = false;
  if (atomic_exchange(&s_clean, false)) {
    const esp_err_t err = diff_blank(s_diff) ? scan_pair() : ESP_OK;
    if (err != ESP_OK)
      return err;
    const esp_err_t cleared = wipe(false);
    if (cleared != ESP_OK || !chart)
      return cleared;
  }
  if (chart) {
    diff_chart(s_diff);
    const esp_err_t err = scan_pair();
    if (err != ESP_OK)
      return err;
    const uint32_t start = now_ms();
    while (now_ms() - start < chart && !atomic_load(&s_clean) &&
           !atomic_load(&s_rest_wanted) && atomic_load(&s_chart_ms) == 0u)
      vTaskDelay(pdMS_TO_TICKS(20) + 1);
    /* Restore the newest application image even if the app has been idle. */
    xSemaphoreTake(s_submit, portMAX_DELAY);
    s_diff->pending = true;
    xSemaphoreGive(s_submit);
    return ESP_OK;
  }
  xSemaphoreTake(s_submit, portMAX_DELAY);
  const bool changed = diff_prepare(s_diff);
  xSemaphoreGive(s_submit);
  *idle = !changed;
  return changed ? scan_pair() : ESP_OK;
}
#else
/* Two scans of different length give the length of a frame and what a scan
 * takes besides its frames. */
static void measure(unsigned frames, uint32_t busy_us) {
  static uint32_t of_short, of_long;
  if (frames == DRIVE_SHORT)
    of_short = busy_us;
  else
    of_long = busy_us;
  if (of_short == 0u || of_long <= of_short || s_stats.frame_us != 0u)
    return;
  const uint32_t frame = (of_long - of_short) / (DRIVE_LONG - DRIVE_SHORT);
  const uint32_t whole = frame * (DRIVE_SHORT + 1u);
  portENTER_CRITICAL(&s_stats_lock);
  s_stats.frame_us = frame;
  s_stats.overhead_us = of_short > whole ? of_short - whole : 0u;
  portEXIT_CRITICAL(&s_stats_lock);
  ESP_LOGI(TAG, "a frame takes %u us, a scan %u us more", (unsigned)frame,
           (unsigned)s_stats.overhead_us);
}

static esp_err_t scan_once(const drive_scan *scan) {
  const int64_t started = esp_timer_get_time();
  uint32_t bytes = 0;
  bool any = false;
  for (unsigned column = 0; column < DRIVE_COLUMNS; ++column) {
    const unsigned first = scan->first[column], end = scan->end[column];
    if (first == end)
      continue;
    epd_panel_planes *const planes = epd_panel_planes_get();
    any |= drive_column(&s_drive, scan, column, planes->bw, planes->red);
    epd_panel_write(planes, column, first, end);
    bytes += (end - first) * 2u * DRIVE_SIDE * sizeof(uint32_t);
  }
  epd_panel_flush();
  if (!any && scan->kind != DRIVE_SHAKE)
    return ESP_OK;
  const int64_t written = esp_timer_get_time();
  uint8_t lut[DRIVE_LUT_BYTES];
  uint32_t busy_us = 0;
  drive_waveform(scan, lut);
  const bool was_on = epd_panel_powered();
  const esp_err_t err = epd_panel_scan(lut, false, &busy_us);
  if (err != ESP_OK)
    return err;
  portENTER_CRITICAL(&s_stats_lock);
  ++s_stats.scans;
  if (scan->kind == DRIVE_SHAKE)
    ; /* counted as a scan only */
  else if (scan->kind == DRIVE_GRAYS || scan->kind == DRIVE_GRAYS_2)
    ++s_stats.gray_scans;
  else if (scan->frames == DRIVE_LONG)
    ++s_stats.long_scans;
  else
    ++s_stats.short_scans;
  s_stats.period_us = (uint32_t)(started - s_scanned_at);
  s_stats.write_us = (uint32_t)(written - started);
  s_stats.write_bytes = bytes;
  portEXIT_CRITICAL(&s_stats_lock);
  s_scanned_at = started;
  if (scan->kind == DRIVE_PULSE && was_on)
    measure(scan->frames, busy_us);
  return ESP_OK;
}

/* Every pixel to white from any state, without what it showed before. */
static esp_err_t wipe(bool border) {
  uint8_t lut[DRIVE_LUT_BYTES];
  uint32_t shake_us = 0, clear_us = 0;
  drive_waveform_shake(lut);
  esp_err_t err = epd_panel_scan(lut, border, &shake_us);
  if (err != ESP_OK)
    return err;
  drive_waveform_clear(lut);
  err = epd_panel_scan(lut, border, &clear_us);
  if (err == ESP_OK)
    ESP_LOGI(TAG, "shaken in %u ms, cleared in %u ms", (unsigned)(shake_us / 1000u),
             (unsigned)(clear_us / 1000u));
  return err;
}

/* ---- The measuring chart ------------------------------------------------------------------ */

/* Five patches across. Three rows have the grays as the engine shows them, from black
 * on, and a band below them is white, the last of the 16 tones. Two rows below that
 * have `chart_frames` towards white from deep black in one scan, and deep black. */
#define PATCH_COLUMNS 3u
#define WHITE_PATCH (DRIVE_INKS - 1u)
#define PATCHES (DRIVE_INKS + 10u)
static const uint8_t chart_frames[PATCHES - DRIVE_INKS - 1u] = {4, 5, 6, 7, 8, 10, 13, 17, 23};

static unsigned patch_at(unsigned row, unsigned column) {
  if (row < 15u)
    return row / 5u * 5u + column / PATCH_COLUMNS;
  return row < 17u ? WHITE_PATCH : DRIVE_INKS + (row - 17u) / 4u * 5u + column / PATCH_COLUMNS;
}

/* One scan. A patch's charge changes by `charges` of its code. */
static esp_err_t chart_scan(const uint8_t codes[PATCHES], const uint8_t lut[DRIVE_LUT_BYTES],
                            const int8_t charges[4]) {
  for (unsigned column = 0; column < DRIVE_COLUMNS; ++column) {
    epd_panel_planes *const planes = epd_panel_planes_get();
    for (unsigned row = 0; row < DRIVE_ROWS; ++row) {
      const unsigned code = codes[patch_at(row, column)];
      drive_block *const block = &s_drive.blocks[row * DRIVE_COLUMNS + column];
      s_drive.written[row] |= 1u << column;
      unsigned charge = 0;
      for (unsigned p = 0; p < DRIVE_BITS; ++p)
        charge |= (block->charge[p][0] & 1u) << p;
      charge = (unsigned)((int)charge + charges[code]);
      for (unsigned j = 0; j < DRIVE_SIDE; ++j) {
        planes->bw[j * DRIVE_ROWS + row] = (code & 1u) != 0u ? UINT32_MAX : 0u;
        planes->red[j * DRIVE_ROWS + row] = (code & 2u) != 0u ? UINT32_MAX : 0u;
        for (unsigned p = 0; p < DRIVE_BITS; ++p)
          block->charge[p][j] = (charge >> p & 1u) != 0u ? UINT32_MAX : 0u;
      }
    }
    epd_panel_write(planes, column, 0, DRIVE_ROWS);
  }
  epd_panel_flush();
  return epd_panel_scan(lut, false, NULL);
}

/* The panel is white, and the charges are zero. */
static esp_err_t draw_chart(void) {
  uint8_t codes[PATCHES], lut[DRIVE_LUT_BYTES];
  /* Deep black, except for the white patch. */
  for (unsigned i = 0; i < PATCHES; ++i)
    codes[i] = i != WHITE_PATCH;
  drive_waveform(&(drive_scan){.kind = DRIVE_PULSE, .frames = DRIVE_LONG}, lut);
  esp_err_t err = ESP_OK;
  for (unsigned i = 0; i < DRIVE_DEEP_FRAMES / DRIVE_LONG && err == ESP_OK; ++i)
    err = chart_scan(codes, lut, (const int8_t[4]){0, DRIVE_LONG * DRIVE_FRAME, 0, 0});
  for (unsigned scan = 0; scan < 2u && err == ESP_OK; ++scan) {
    int8_t charges[4];
    for (unsigned code = 0; code < 4u; ++code)
      charges[code] = (int8_t)-(int)drive_gray_charge[scan][code];
    for (unsigned i = 0; i < PATCHES; ++i)
      codes[i] = i < DRIVE_INKS ? drive_grays[WHITE_PATCH - i].code[scan] : 0u;
    drive_waveform(&(drive_scan){.kind = scan == 0u ? DRIVE_GRAYS : DRIVE_GRAYS_2}, lut);
    err = chart_scan(codes, lut, charges);
  }
  for (unsigned first = 0; first < sizeof(chart_frames) && err == ESP_OK; first += 3u) {
    const uint8_t *const frames = &chart_frames[first];
    int8_t charges[4] = {0};
    memset(codes, 0, sizeof(codes));
    for (unsigned i = 0; i < 3u; ++i) {
      codes[DRIVE_INKS + first + i] = (uint8_t)(i + 1u);
      charges[i + 1u] = (int8_t)-(int)(frames[i] * DRIVE_FRAME);
    }
    drive_waveform_steps(frames, true, lut);
    err = chart_scan(codes, lut, charges);
  }
  return err;
}

#endif

/* ---- The task ------------------------------------------------------------------------------ */

/* Bring the panel to a known state: white, without charge. */
static esp_err_t begin(bool reset_pin) {
  if (reset_pin) {
    const esp_err_t err = board_epd_reset();
    if (err != ESP_OK)
      return err;
  }
  const esp_err_t err = epd_panel_reset();
  return err == ESP_OK ? wipe(true) : err;
}

static void begin_until_it_works(bool reset_pin) {
  while (begin(reset_pin) != ESP_OK) {
    portENTER_CRITICAL(&s_stats_lock);
    ++s_stats.faults;
    portEXIT_CRITICAL(&s_stats_lock);
    vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
    reset_pin = true;
  }
#if !CONFIG_M5_PAPERMONO_EPD_1BPP
  drive_restart(&s_drive);
#endif
}

static void recover(esp_err_t err) {
  ESP_LOGE(TAG, "scan failed (%s), restarting the controller", esp_err_to_name(err));
  portENTER_CRITICAL(&s_stats_lock);
  ++s_stats.faults;
  portEXIT_CRITICAL(&s_stats_lock);
  begin_until_it_works(true);
}

#if !CONFIG_M5_PAPERMONO_EPD_1BPP
static void show_chart(uint32_t ms) {
  drive_blank(&s_drive, true, now_ms());
  esp_err_t err = ESP_OK;
  drive_scan scan;
  for (;;) {
    drive_next(&s_drive, now_ms(), &scan);
    if (scan.kind == DRIVE_NONE || err != ESP_OK)
      break;
    err = scan_once(&scan);
  }
  if (err == ESP_OK)
    err = wipe(false);
  if (err == ESP_OK)
    err = draw_chart();
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "chart drawn");
    const uint32_t start = now_ms();
    while (now_ms() - start < ms && !atomic_load(&s_drive.clean_all) &&
           atomic_load(&s_chart_ms) == 0u)
      vTaskDelay(pdMS_TO_TICKS(20) + 1);
  } else {
    recover(err);
  }
  drive_blank(&s_drive, false, now_ms());
  drive_clean(&s_drive);
}
#endif

#if CONFIG_M5_PAPERMONO_EPD_LOG
static int64_t s_slept_us; /* the task had nothing to do */

static void log_rate(void) {
  static m5_papermono_epd_stats last;
  static int64_t logged_at;
  const int64_t now = esp_timer_get_time(), passed = now - logged_at;
  if (passed < 5000000 || s_stats.scans == last.scans)
    return;
  const uint32_t scans = s_stats.scans - last.scans;
#if CONFIG_M5_PAPERMONO_EPD_1BPP
  ESP_LOGI(TAG, "1bpp: %u scans, %u.%u scans/s, idle %u%%, RAM %u us, %u faults",
           (unsigned)s_stats.scans, (unsigned)(scans * 1000000ull / (uint64_t)passed),
           (unsigned)(scans * 10000000ull / (uint64_t)passed % 10u),
           (unsigned)(s_slept_us * 100 / passed), (unsigned)s_stats.write_us,
           (unsigned)s_stats.faults);
#else
  ESP_LOGI(TAG,
           "%u.%u scans/s: %u long, %u short, %u gray; idle %u%%; last: %u bytes in %u us; "
           "%u faults",
           (unsigned)(scans * 1000000ull / (uint64_t)passed),
           (unsigned)(scans * 10000000ull / (uint64_t)passed % 10u),
           (unsigned)(s_stats.long_scans - last.long_scans),
           (unsigned)(s_stats.short_scans - last.short_scans),
           (unsigned)(s_stats.gray_scans - last.gray_scans),
           (unsigned)(s_slept_us * 100 / passed), (unsigned)s_stats.write_bytes,
           (unsigned)s_stats.write_us, (unsigned)s_stats.faults);
#endif
  last = s_stats;
  logged_at = now;
  s_slept_us = 0;
}

static void sleep_for(TickType_t ticks) {
  const int64_t start = esp_timer_get_time();
  (void)ulTaskNotifyTake(pdTRUE, ticks);
  s_slept_us += esp_timer_get_time() - start;
}
#else
static void log_rate(void) {}
static void sleep_for(TickType_t ticks) { (void)ulTaskNotifyTake(pdTRUE, ticks); }
#endif

static void task(void *arg) {
  (void)arg;
  begin_until_it_works(false);
  for (;;) {
    log_rate();
    const uint32_t chart = atomic_exchange(&s_chart_ms, 0u);
#if CONFIG_M5_PAPERMONO_EPD_1BPP
    bool idle;
    const esp_err_t result = refresh_binary(chart, &idle);
    if (result != ESP_OK)
      recover(result);
    if (!idle)
      continue;
    uint32_t wait = UINT32_MAX;
#else
    if (chart != 0u)
      show_chart(chart);
    drive_scan scan;
    drive_next(&s_drive, now_ms(), &scan);
    if (scan.kind != DRIVE_NONE) {
      const esp_err_t err = scan_once(&scan);
      if (err != ESP_OK)
        recover(err);
      continue;
    }
    uint32_t wait = drive_idle_ms(&s_drive, now_ms());
#endif
    if (epd_panel_powered()) {
      const uint32_t rested = (uint32_t)((esp_timer_get_time() - s_scanned_at) / 1000);
      const bool wanted = atomic_load(&s_rest_wanted) && wait > DRIVE_STILL_MS;
      if (rested >= KEEP_ALIVE_MS || wanted) {
        const esp_err_t err = epd_panel_power(false);
#if CONFIG_M5_PAPERMONO_EPD_LOG && CONFIG_M5_PAPERMONO_EPD_1BPP
        if (err == ESP_OK)
          ESP_LOGI(TAG, "analog supply off after %u scans, %u faults", (unsigned)s_stats.scans,
                   (unsigned)s_stats.faults);
#endif
        if (err != ESP_OK)
          recover(err);
        continue;
      }
      if (KEEP_ALIVE_MS - rested < wait)
        wait = KEEP_ALIVE_MS - rested;
    } else if (wait > DRIVE_STILL_MS) {
      atomic_store(&s_resting, true);
    }
    sleep_for(wait == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait) + 1);
  }
}

esp_err_t m5_papermono_epd_start(void) {
  if (s_task != NULL)
    return ESP_ERR_INVALID_STATE;
#if CONFIG_M5_PAPERMONO_EPD_1BPP
  s_diff = heap_caps_aligned_calloc(64, 1, sizeof(*s_diff), MALLOC_CAP_SPIRAM);
  if (s_diff == NULL)
    return ESP_ERR_NO_MEM;
  s_submit = xSemaphoreCreateMutex();
  if (s_submit == NULL) {
    heap_caps_free(s_diff);
    return ESP_ERR_NO_MEM;
  }
  ESP_LOGI(TAG, "1bpp old=0x26 new=0x24 VCOM=0x30 rate=F drive=%u rest=1", DIFF_FRAMES);
#else
  /* 915 KB. The task and the application read and write it with the CPU. */
  drive_block *const blocks = heap_caps_aligned_calloc(
      64, DRIVE_ROWS * DRIVE_COLUMNS, sizeof(drive_block), MALLOC_CAP_SPIRAM);
  if (blocks == NULL)
    return ESP_ERR_NO_MEM;
  drive_init(&s_drive, blocks);
#endif
  s_scanned_at = esp_timer_get_time();
  const esp_err_t err = epd_panel_open();
  if (err != ESP_OK)
    return err;
  return xTaskCreatePinnedToCore(task, "epd", TASK_STACK, NULL, TASK_PRIORITY, &s_task,
                                 TASK_CORE) == pdPASS
             ? ESP_OK
             : ESP_ERR_NO_MEM;
}

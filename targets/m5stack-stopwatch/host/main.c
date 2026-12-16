/* SPDX-License-Identifier: MIT */
/* Composable M5Stack StopWatch host entry: brings up NVS, CO5300 466x466
 * TE-synced QSPI AMOLED, core-0 CST820 touch task, and `m5_pocket_app`
 * (JS or AOT), dispatching lifecycle hooks to composed `PocketNativeModule`s. */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "m5_pocket/app.h"
#include "m5_stopwatch/bsp.h"
#include "m5_target/stopwatch.h"
#include "nvs_flash.h"
#include "pocket_modules_gen.h"

static const char *TAG = "stopwatch";

#define TRANSFER_ROWS 32
#define TOUCH_PERIOD_MS 16

static m5_stopwatch_handles_t board;

static bool wait_refresh(void *context, uint32_t timeout_ms,
                         pocket_display_esp_lcd_refresh *out) {
  (void)context;
  return m5_stopwatch_display_wait_refresh(timeout_ms, &out->start_us,
                                           &out->period_us);
}

static bool touch_read(float *x, float *y) {
  if (!board.touch || esp_lcd_touch_read_data(board.touch) != ESP_OK) {
    return false;
  }
  esp_lcd_touch_point_data_t point;
  uint8_t count = 0;
  if (esp_lcd_touch_get_data(board.touch, &point, &count, 1) != ESP_OK ||
      count == 0) {
    return false;
  }
  *x = point.x;
  *y = point.y;
  return true;
}

static portMUX_TYPE touch_lock = portMUX_INITIALIZER_UNLOCKED;
static struct {
  bool down;
  float x, y;
} touch_latest;

static void touch_task(void *arg) {
  (void)arg;
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    float x = 0, y = 0;
    const bool down = touch_read(&x, &y);
    portENTER_CRITICAL(&touch_lock);
    touch_latest.down = down;
    touch_latest.x = x;
    touch_latest.y = y;
    portEXIT_CRITICAL(&touch_lock);
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(TOUCH_PERIOD_MS));
  }
}

static bool touch(void *context, float *x, float *y) {
  (void)context;
  portENTER_CRITICAL(&touch_lock);
  const bool down = touch_latest.down;
  *x = touch_latest.x;
  *y = touch_latest.y;
  portEXIT_CRITICAL(&touch_lock);
  return down;
}

static void init_nvs(void) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
      err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
}

void app_main(void) {
  init_nvs();
  const m5_stopwatch_config_t board_config = M5_STOPWATCH_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(m5_stopwatch_init(&board_config, &board));
  m5_target_stopwatch_set_handles(&board);
  pocket_modules_init();

  m5_pocket_app_config config;
  m5_pocket_app_config_defaults(&config);
  config.display.kind = M5_POCKET_DISPLAY_ESP_LCD;
  config.display.lcd = (pocket_display_esp_lcd_config){
      .panel = board.lcd,
      .io = board.lcd_io,
      .width = M5_STOPWATCH_LCD_H_RES,
      .height = M5_STOPWATCH_LCD_V_RES,
      .strip_rows = M5_STOPWATCH_LCD_V_RES,
      .buffer_count = 2,
      .frame_buffer_budget =
          2 * M5_STOPWATCH_LCD_H_RES * M5_STOPWATCH_LCD_V_RES * 2,
      .byte_swap = true,
      .transfer_rows = TRANSFER_ROWS,
      .buffer_caps = MALLOC_CAP_SPIRAM,
      .wait_refresh = wait_refresh,
      .presenter_core = 0,
      .column_alignment = 2,
  };
  if (pocket_modules_has_buttons())
    config.input.buttons = pocket_modules_buttons;
  config.input.touch = touch;
  config.before_frame = pocket_modules_before_frame;
  config.after_frame = pocket_modules_after_frame;
  config.on_request = pocket_modules_on_request;
  if (pocket_modules_has_on_guest_ready())
    config.on_guest_ready = pocket_modules_on_guest_ready;
  if (pocket_modules_has_before_present())
    config.before_present = pocket_modules_before_present;
#if CONFIG_M5_POCKET_APP_MODE_AOT
  config.heap_limit = 4 * 1024 * 1024;
  config.task_stack_bytes = 256 * 1024;
  config.task_stack_caps = MALLOC_CAP_SPIRAM;
#else
  config.heap_limit = 12 * 1024 * 1024;
  config.js_heap_limit = 6 * 1024 * 1024;
  config.js_prefer_psram = true;
  config.js_texture_budget = 1024 * 1024;
  config.js_gc_growth = 512 * 1024;
  config.js_stack_limit = 96 * 1024;
  config.task_stack_bytes = 128 * 1024;
  config.task_stack_caps = MALLOC_CAP_SPIRAM;
#endif
  config.task_core = 1;

  ESP_ERROR_CHECK(xTaskCreatePinnedToCore(touch_task, "touch", 4096, NULL, 4,
                                          NULL, 0) == pdPASS
                      ? ESP_OK
                      : ESP_ERR_NO_MEM);
  m5_pocket_app *app = NULL;
  ESP_ERROR_CHECK(m5_pocket_app_start(&config, &app));
  pocket_modules_on_app_start(app);
  ESP_LOGI(TAG, "running, free internal=%u psram=%u",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

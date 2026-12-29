/* SPDX-License-Identifier: MIT */
/* Composable M5Stack CoreS3 / CoreS3 SE / CoreS3 Lite host entry: brings up
 * power, the ILI9342 320x240 display, the FT6336 touch panel and `pocket_app`
 * (JS or AOT), dispatching lifecycle hooks to all composed
 * `PocketNativeModule`s. */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "m5_cores3/board.h"
#include "m5_cores3/display.h"
#include "m5_cores3/touch.h"
#include "pocket_app/app.h"
#include "pocket_modules_gen.h"

static const char *TAG = "cores3";

#define STRIP_ROWS 24
#define STRIP_BUFFERS 2
#define STRIP_BYTES (M5_CORES3_LCD_WIDTH * STRIP_ROWS * 2)
#define BOOT_BRIGHTNESS 200
#define TOUCH_PERIOD_MS 16

static portMUX_TYPE touch_lock = portMUX_INITIALIZER_UNLOCKED;
static struct {
  bool down;
  uint16_t x, y;
} touch_latest;

static void touch_task(void *arg) {
  (void)arg;
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    bool down = false;
    uint16_t x = 0, y = 0;
    /* A failed read keeps the last state; the strip below the screen is no
     * part of it. */
    if (m5_cores3_touch_read(&down, &x, &y) == ESP_OK) {
      portENTER_CRITICAL(&touch_lock);
      touch_latest.down =
          down && x < M5_CORES3_LCD_WIDTH && y < M5_CORES3_LCD_HEIGHT;
      touch_latest.x = x;
      touch_latest.y = y;
      portEXIT_CRITICAL(&touch_lock);
    }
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

void app_main(void) {
  ESP_ERROR_CHECK(m5_cores3_power_init());
  m5_cores3_display_t lcd;
  ESP_ERROR_CHECK(m5_cores3_display_init(STRIP_BYTES, &lcd));
  ESP_ERROR_CHECK(m5_cores3_display_clear(&lcd, 0x0000));
  ESP_ERROR_CHECK(m5_cores3_backlight_set(BOOT_BRIGHTNESS));
  const esp_err_t touch_err = m5_cores3_touch_init();
  if (touch_err != ESP_OK)
    ESP_LOGE(TAG, "no touch: %s", esp_err_to_name(touch_err));

  pocket_modules_init();

  pocket_app_config config;
  pocket_app_config_defaults(&config);
  config.display.kind = POCKET_APP_DISPLAY_ESP_LCD;
  config.display.lcd = (pocket_display_esp_lcd_config){
      .panel = lcd.panel,
      .io = lcd.io,
      .width = lcd.width,
      .height = lcd.height,
      .strip_rows = STRIP_ROWS,
      .buffer_count = STRIP_BUFFERS,
      .frame_buffer_budget = STRIP_BYTES * STRIP_BUFFERS,
      .byte_swap = true,
  };
  if (pocket_modules_has_buttons())
    config.input.buttons = pocket_modules_buttons;
  if (touch_err == ESP_OK)
    config.input.touch = touch;
  config.heap_limit = 2 * 1024 * 1024;
  config.js_heap_limit = 4 * 1024 * 1024;
  config.js_stack_limit = 96 * 1024;
  config.js_prefer_psram = true;
  config.task_stack_bytes = 128 * 1024;
  config.task_stack_caps = MALLOC_CAP_SPIRAM;
  config.task_core = 1;
  config.before_frame = pocket_modules_before_frame;
  config.on_request = pocket_modules_on_request;
  config.after_frame = pocket_modules_after_frame;
  if (pocket_modules_has_on_guest_ready())
    config.on_guest_ready = pocket_modules_on_guest_ready;
  if (pocket_modules_has_before_present())
    config.before_present = pocket_modules_before_present;

  if (touch_err == ESP_OK)
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(touch_task, "touch", 3072, NULL, 4,
                                            NULL, 0) == pdPASS
                        ? ESP_OK
                        : ESP_ERR_NO_MEM);
  pocket_app *app = NULL;
  ESP_ERROR_CHECK(pocket_app_start(&config, &app));
  pocket_modules_on_app_start(app);
  ESP_LOGI(TAG, "cores3 running, free internal %u, PSRAM %u",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

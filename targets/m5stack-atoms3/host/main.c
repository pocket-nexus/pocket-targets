/* SPDX-License-Identifier: MIT */
/* Composable M5Stack AtomS3 / AtomS3R host entry: brings up GC9107 128x128
 * display (runtime board detection via `m5_bsp_atoms3`), internal-RAM strips,
 * and `m5_pocket_app` (AOT mode; no PSRAM). */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "m5_atoms3/board.h"
#include "m5_atoms3/display.h"
#include "m5_pocket/app.h"
#include "pocket_modules_gen.h"

static const char *TAG = "atoms3";

#define STRIP_ROWS 16
#define STRIP_COUNT 2
#define RUNTIME_HEAP_LIMIT (160 * 1024)
#define JS_HEAP_LIMIT (256 * 1024)
#define JS_STACK_LIMIT (16 * 1024)

static void log_heap(const char *stage) {
  ESP_LOGI(TAG, "heap %-8s free %6u largest %6u minimum %6u", stage,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

static void after_frame(void *context, int32_t status) {
  static uint32_t frames;
  pocket_modules_after_frame(context, status);
  if (status != POCKET_STATUS_OK) {
    ESP_LOGE(TAG, "frame status %d", (int)status);
  }
  if (++frames % 300 == 0) {
    log_heap("running");
  }
}

void app_main(void) {
  static m5_atoms3_display_t display;
  ESP_LOGI(TAG, "board %s", m5_atoms3_board_name());
  log_heap("boot");

  ESP_ERROR_CHECK(m5_atoms3_display_init(
      &(m5_atoms3_display_config_t){.max_transfer_bytes =
                                        M5_ATOMS3_LCD_WIDTH * STRIP_ROWS * 2},
      &display));
  ESP_ERROR_CHECK(m5_atoms3_backlight_init(127));
  pocket_modules_init();
  log_heap("board");

  m5_pocket_app_config config;
  m5_pocket_app_config_defaults(&config);
  config.display.kind = M5_POCKET_DISPLAY_ESP_LCD;
  config.display.lcd = (pocket_display_esp_lcd_config){
      .panel = display.panel,
      .io = display.io,
      .width = M5_ATOMS3_LCD_WIDTH,
      .height = M5_ATOMS3_LCD_HEIGHT,
      .strip_rows = STRIP_ROWS,
      .buffer_count = STRIP_COUNT,
      .frame_buffer_budget = M5_ATOMS3_LCD_WIDTH * STRIP_ROWS * 2 * STRIP_COUNT,
      .byte_swap = true,
  };
  if (pocket_modules_has_buttons())
    config.input.buttons = pocket_modules_buttons;
  config.heap_limit = RUNTIME_HEAP_LIMIT;
  config.js_heap_limit = JS_HEAP_LIMIT;
  config.js_stack_limit = JS_STACK_LIMIT;
  config.js_prefer_psram = false;
  config.before_frame = pocket_modules_before_frame;
  config.on_request = pocket_modules_on_request;
  config.after_frame = after_frame;
  if (pocket_modules_has_on_guest_ready())
    config.on_guest_ready = pocket_modules_on_guest_ready;
  if (pocket_modules_has_before_present())
    config.before_present = pocket_modules_before_present;

  m5_pocket_app *app = NULL;
  esp_err_t err = m5_pocket_app_start(&config, &app);
  log_heap(err == ESP_OK ? "started" : "failed");
  ESP_ERROR_CHECK(err);
  pocket_modules_on_app_start(app);
}

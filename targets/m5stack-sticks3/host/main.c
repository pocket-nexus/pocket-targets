/* SPDX-License-Identifier: MIT */
/* Composable M5Stack StickS3 host entry: brings up power, keys, backlight,
 * ST7789V2 135x240 display, and `m5_pocket_app` (JS or AOT), dispatching
 * lifecycle hooks to all composed `PocketNativeModule`s. */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "m5_pocket/app.h"
#include "m5_sticks3/board.h"
#include "m5_sticks3/display.h"
#include "m5_sticks3/power.h"
#include "pocket_modules_gen.h"

static const char *TAG = "sticks3";

#define STRIP_ROWS 40
#define STRIP_BUFFERS 2
#define STRIP_BYTES (M5_STICKS3_LCD_WIDTH * STRIP_ROWS * 2)
#define BOOT_BRIGHTNESS 200

void app_main(void) {
  ESP_ERROR_CHECK(m5_sticks3_power_init());
  ESP_ERROR_CHECK(m5_sticks3_keys_init());
  ESP_ERROR_CHECK(m5_sticks3_backlight_init());

  m5_sticks3_display_t lcd;
  ESP_ERROR_CHECK(m5_sticks3_display_init(STRIP_BYTES, &lcd));
  ESP_ERROR_CHECK(m5_sticks3_display_clear(&lcd, 0x0000));
  ESP_ERROR_CHECK(m5_sticks3_backlight_set(BOOT_BRIGHTNESS));

  pocket_modules_init();

  m5_pocket_app_config config;
  m5_pocket_app_config_defaults(&config);
  config.display.kind = M5_POCKET_DISPLAY_ESP_LCD;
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
  config.heap_limit = 2 * 1024 * 1024;
  config.js_heap_limit = 4 * 1024 * 1024;
  config.js_stack_limit = 96 * 1024;
  config.js_prefer_psram = true;
  config.task_stack_bytes = 128 * 1024;
  config.task_stack_caps = MALLOC_CAP_SPIRAM;
  config.before_frame = pocket_modules_before_frame;
  config.on_request = pocket_modules_on_request;
  config.after_frame = pocket_modules_after_frame;
  if (pocket_modules_has_on_guest_ready())
    config.on_guest_ready = pocket_modules_on_guest_ready;
  if (pocket_modules_has_before_present())
    config.before_present = pocket_modules_before_present;

  m5_pocket_app *app = NULL;
  ESP_ERROR_CHECK(m5_pocket_app_start(&config, &app));
  pocket_modules_on_app_start(app);
  ESP_LOGI(TAG, "sticks3 running, free internal %u, PSRAM %u",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

/* SPDX-License-Identifier: MIT */
/* Composable M5Stack AtomS3R host entry: brings up the GC9107 128x128 display
 * and `pocket_app` with its heaps in PSRAM (JS or AOT), dispatching lifecycle
 * hooks to all composed `PocketNativeModule`s. The board support component is
 * the one of the AtomS3 (targets/m5stack-atoms3). */
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "m5_atoms3/board.h"
#include "m5_atoms3/display.h"
#include "pocket_app/app.h"
#include "pocket_modules_gen.h"

static const char *TAG = "atoms3r";

#define STRIP_ROWS 32
#define STRIP_BUFFERS 2
#define STRIP_BYTES (M5_ATOMS3_LCD_WIDTH * STRIP_ROWS * 2)
#define BOOT_BRIGHTNESS 200

/* The key under the screen, unless a module reads it. */
static uint32_t button(void *context) {
  (void)context;
  return gpio_get_level(M5_ATOMS3_BUTTON_PIN) ? 0U : POCKET_BTN_CIRCLE;
}

void app_main(void) {
  /* An AtomS3 has no PSRAM and stops before this. */
  static m5_atoms3_display_t lcd;
  ESP_ERROR_CHECK(m5_atoms3_display_init(
      &(m5_atoms3_display_config_t){.max_transfer_bytes = STRIP_BYTES}, &lcd));
  ESP_ERROR_CHECK(m5_atoms3_backlight_init(BOOT_BRIGHTNESS));
  const gpio_config_t key = {.pin_bit_mask = 1ULL << M5_ATOMS3_BUTTON_PIN,
                             .mode = GPIO_MODE_INPUT,
                             .pull_up_en = GPIO_PULLUP_ENABLE};
  ESP_ERROR_CHECK(gpio_config(&key));

  pocket_modules_init();

  pocket_app_config config;
  pocket_app_config_defaults(&config);
  config.display.kind = POCKET_APP_DISPLAY_ESP_LCD;
  config.display.lcd = (pocket_display_esp_lcd_config){
      .panel = lcd.panel,
      .io = lcd.io,
      .width = M5_ATOMS3_LCD_WIDTH,
      .height = M5_ATOMS3_LCD_HEIGHT,
      .strip_rows = STRIP_ROWS,
      .buffer_count = STRIP_BUFFERS,
      .frame_buffer_budget = STRIP_BYTES * STRIP_BUFFERS,
      .byte_swap = true,
  };
  config.input.buttons =
      pocket_modules_has_buttons() ? pocket_modules_buttons : button;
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

  pocket_app *app = NULL;
  ESP_ERROR_CHECK(pocket_app_start(&config, &app));
  pocket_modules_on_app_start(app);
  ESP_LOGI(TAG, "atoms3r running, free internal %u, PSRAM %u",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

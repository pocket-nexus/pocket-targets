/* SPDX-License-Identifier: MIT */
/* Composable M5Stack PaperMono host entry: brings up NVS, the board, a core-0
 * touch task and `pocket_app` (JS or AOT) on the e-paper panel, dispatching
 * lifecycle hooks to composed `PocketNativeModule`s. The panel's own task runs
 * on core 0, the application on core 1.
 */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "m5_target/papermono.h"
#include "nvs_flash.h"
#include "pocket_app/app.h"
#include "pocket_modules_gen.h"

static const char *TAG = "papermono";

#define TOUCH_PERIOD_MS 10

static portMUX_TYPE touch_lock = portMUX_INITIALIZER_UNLOCKED;
static struct {
  bool down;
  uint16_t x, y;
} touch_latest;

static void touch_task(void *arg) {
  (void)arg;
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    uint16_t x = 0, y = 0;
    const bool down = m5_papermono_touch_read(&x, &y);
    portENTER_CRITICAL(&touch_lock);
    touch_latest.down = down;
    if (down) {
      touch_latest.x = x;
      touch_latest.y = y;
    }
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

static uint32_t buttons(void *context) {
  uint32_t held = 0;
  if (m5_papermono_key(1))
    held |= POCKET_BTN_CROSS;
  if (m5_papermono_key(2))
    held |= POCKET_BTN_CIRCLE;
  if (pocket_modules_has_buttons())
    held |= pocket_modules_buttons(context);
  return held;
}

static void after_frame(void *context, int32_t status) {
  m5_papermono_epd_commit();
  pocket_modules_after_frame(context, status);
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
  ESP_ERROR_CHECK(m5_papermono_init());
  pocket_modules_init();

  pocket_app_config config;
  pocket_app_config_defaults(&config);
  config.display.kind = POCKET_APP_DISPLAY_CUSTOM;
  config.display.custom = m5_target_papermono_display();
  config.display.custom_buffer_bytes = M5_TARGET_PAPERMONO_STRIP_BYTES;
  config.input.buttons = buttons;
  config.input.touch = touch;
  config.before_frame = pocket_modules_before_frame;
  config.after_frame = after_frame;
  config.on_request = pocket_modules_on_request;
  if (pocket_modules_has_on_guest_ready())
    config.on_guest_ready = pocket_modules_on_guest_ready;
  if (pocket_modules_has_before_present())
    config.before_present = pocket_modules_before_present;
#if CONFIG_POCKET_APP_MODE_AOT
  config.heap_limit = 4 * 1024 * 1024;
  config.task_stack_bytes = 256 * 1024;
  config.task_stack_caps = MALLOC_CAP_SPIRAM;
#else
  config.heap_limit = 6 * 1024 * 1024;
  config.js_heap_limit = 4 * 1024 * 1024;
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
  pocket_app *app = NULL;
  ESP_ERROR_CHECK(pocket_app_start(&config, &app));
  pocket_modules_on_app_start(app);
  ESP_LOGI(TAG, "running, free internal=%u psram=%u",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

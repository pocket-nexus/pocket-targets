/* AOT mode: the application is a MicroTS-compiled Rust static library that
 * implements pocket_app/aot.h. It reads and writes the bridge itself, between
 * frames, through the generated device.ts accessors. */
#include "app_internal.h"
#include "esp_log.h"
#include "pocket_app/aot.h"
#include "pocket_spec.h"
#include <string.h>

static const char *TAG = "pocket_app";

esp_err_t pocket_app_backend_boot(pocket_app *app) {
  const pocket_app_aot_config config = {
      .struct_size = sizeof(config),
      .display = app->devices.display,
      .display_context = app->devices.display_context,
      .renderer = app->devices.renderer,
      .renderer_context = app->devices.renderer_context,
      .inputs = app->devices.inputs,
      .input_contexts = app->devices.input_contexts,
      .input_count = app->devices.input_count,
      .heap_limit = app->config.heap_limit,
      .frame_buffer_budget = app->devices.display_bytes,
  };
  pocket_app_aot *aot = pocket_app_aot_create(&config);
  if (!aot) {
    ESP_LOGE(TAG, "pocket_app_aot_create failed");
    return ESP_FAIL;
  }
  app->backend = aot;
  app->cadence_hz = pocket_app_aot_cadence_hz(aot);
  return ESP_OK;
}

int32_t pocket_app_backend_tick(pocket_app *app) {
  return pocket_app_aot_tick(app->backend);
}

int32_t pocket_app_backend_skip(pocket_app *app) {
  return pocket_app_aot_skip(app->backend);
}

pocket_runtime *pocket_app_backend_runtime(pocket_app *app) {
  (void)app;
  return NULL;
}

void pocket_app_backend_destroy(pocket_app *app) {
  if (app->backend)
    pocket_app_aot_destroy(app->backend);
  app->backend = NULL;
}

int32_t pocket_app_backend_upload_texture(pocket_app *app,
                                          const uint16_t *pixels,
                                          uint32_t width, uint32_t height) {
  return pocket_app_aot_upload_texture(
      app->backend, pixels, (size_t)width * height * sizeof(uint16_t), width,
      height, POCKET_TEX_FORMAT_BGR565);
}

void pocket_app_backend_free_texture(pocket_app *app, int32_t handle) {
  pocket_app_aot_free_texture(app->backend, handle);
}

esp_err_t pocket_app_backend_bind_texture(pocket_app *app, const char *name,
                                          int32_t handle) {
  return pocket_app_aot_register_image(app->backend, name, strlen(name),
                                       handle) == POCKET_STATUS_OK
             ? ESP_OK
             : ESP_ERR_INVALID_STATE;
}

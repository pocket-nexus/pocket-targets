#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "pocket_app/app.h"
#include <stdatomic.h>

#define POCKET_APP_INPUTS_MAX 8

/* The display, renderer and input objects shared by both modes. */
typedef struct {
  const pocket_display_output_v1 *display;
  void *display_context;
  size_t display_bytes;
  const pocket_renderer_v1 *renderer; /* NULL: software */
  void *renderer_context;
  const pocket_input_source_v1 *inputs[POCKET_APP_INPUTS_MAX];
  void *input_contexts[POCKET_APP_INPUTS_MAX];
  size_t input_count;
} pocket_app_devices;

struct pocket_app {
  pocket_app_config config;
  pocket_app_devices devices;
  void *display_object; /* pocket_display_esp_lcd / _dpi, when created */
  void *ppa_devices[2], *ppa_renderers[2], *ppa_lanes;
  void *backend; /* mode state */
  uint32_t cadence_hz;
  TaskHandle_t task;
  SemaphoreHandle_t started, stopped;
  esp_err_t start_result;
  atomic_bool stop;
  pocket_app_stats stats;
  /* Image names pocket_app_set_texture bound, with their handles. */
  struct {
    char *name;
    int32_t handle;
  } textures[POCKET_APP_TEXTURES_MAX];
};

const pocket_input_source_v1 *pocket_app_input_vtable(void);

/* internal_call.c: the helper task with an internal-RAM stack, started when
 * the app task's stack is in PSRAM. */
esp_err_t pocket_app_internal_start(const pocket_app_config *config);
void pocket_app_internal_stop(void);
uint32_t pocket_app_internal_stack_free_min(void);

/* Mode backends (app_js.c or app_aot.c), called on the app task. boot
 * creates the runtime, boots and presents; it sets app->cadence_hz. */
esp_err_t pocket_app_backend_boot(pocket_app *app);
int32_t pocket_app_backend_tick(pocket_app *app);
/* A frame that is not presented, for a cadence slot the host missed. */
int32_t pocket_app_backend_skip(pocket_app *app);
void pocket_app_backend_destroy(pocket_app *app);
/* Texture operations of pocket_app_set_texture, on the app task between
 * frames. upload returns a handle or -1; bind maps a name to a handle (-1:
 * unbind) for the application. */
int32_t pocket_app_backend_upload_texture(pocket_app *app,
                                          const uint16_t *pixels,
                                          uint32_t width, uint32_t height);
void pocket_app_backend_free_texture(pocket_app *app, int32_t handle);
esp_err_t pocket_app_backend_bind_texture(pocket_app *app, const char *name,
                                          int32_t handle);
pocket_runtime *pocket_app_backend_runtime(pocket_app *app);

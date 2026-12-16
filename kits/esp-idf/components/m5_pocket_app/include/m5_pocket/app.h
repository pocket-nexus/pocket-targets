/*
 * The application host: runs the one embedded application of a program in
 * the mode the Kconfig choice selects, with the board's display and inputs.
 *
 *   CONFIG_M5_POCKET_APP_MODE_JS   bundle in the QuickJS guest
 *   CONFIG_M5_POCKET_APP_MODE_AOT  MicroTS-compiled Rust static library
 *
 * The program owns board bring-up (power, buses, panel, touch, sensors) and
 * passes handles and callbacks here. m5_pocket_app_start creates the display
 * adapter, the renderer and the input sources, then runs the runtime on a
 * task of its own. The same C display, renderer and input objects serve both
 * modes: the AOT library adapts their vtables to its Rust traits.
 */
#pragma once
#include "esp_err.h"
#include "m5_pocket/bridge.h"
#include "pocket/display_esp_lcd.h"
#include "pocket_drivers.h"
#include "pocket_runtime.h"
#include "sdkconfig.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#if CONFIG_IDF_TARGET_ESP32P4
#include "pocket/display_esp_dpi.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  M5_POCKET_APP_MODE_JS = 1,
  M5_POCKET_APP_MODE_AOT = 2,
} m5_pocket_app_mode;

/* The application the m5_pocket_app() CMake helper embedded into the calling
 * component, with the host contract it was built for. */
typedef struct {
  size_t struct_size;
  const char *name;
  uint32_t mode;         /* m5_pocket_app_mode */
  const uint8_t *bundle; /* JS mode: the .pkb bytes; NULL in AOT mode */
  size_t bundle_size;
  const pocket_profile_facts *facts;
  const uint8_t *profile_hash; /* 32 bytes */
  uint32_t host_abi;
  uint32_t tick_hz; /* highest cadence of the host contract */
  uint32_t physical_width, physical_height;
  uint32_t logical_width, logical_height; /* the application's viewport */
} m5_pocket_app_image;

/* Defined by the source the m5_pocket_app() helper generates into the
 * calling component. */
const m5_pocket_app_image *m5_pocket_app_embedded(void);

typedef enum {
  /* SPI/QSPI/I80 panel with GRAM: pocket_display_esp_lcd (RGB565 strips). */
  M5_POCKET_DISPLAY_ESP_LCD = 1,
  /* ESP32-P4 MIPI-DSI DPI framebuffer: pocket_display_esp_dpi. */
  M5_POCKET_DISPLAY_ESP_DPI = 2,
  /* A pocket_display_output_v1 the program created and keeps alive. */
  M5_POCKET_DISPLAY_CUSTOM = 3,
} m5_pocket_display_kind;

typedef struct {
  uint32_t kind; /* m5_pocket_display_kind */
  /* M5_POCKET_DISPLAY_ESP_LCD. struct_size is set by the host. */
  pocket_display_esp_lcd_config lcd;
#if CONFIG_IDF_TARGET_ESP32P4
  /* M5_POCKET_DISPLAY_ESP_DPI. struct_size is set by the host. */
  pocket_display_esp_dpi_config dpi;
#endif
  /* M5_POCKET_DISPLAY_CUSTOM: vtable, context and the pixel bytes it holds
   * (passed as the runtime's frame_buffer_budget). */
  const pocket_display_output_v1 *custom;
  void *custom_context;
  size_t custom_buffer_bytes;
#if CONFIG_IDF_TARGET_ESP32P4
  /* Register the P4 PPA renderer for this display (software otherwise). */
  bool ppa;
  /* Glyph mask budget of each PPA renderer (0: half the display buffer
   * bytes). */
  size_t ppa_mask_budget;
  /* 1 (or 0): one PPA renderer. 2: two renderers on two PPA devices behind
   * pocketjs_esp32p4_ppa_lanes, which split every strip: the app task
   * renders the upper rows, a helper task pinned to ppa_helper_core the
   * lower rows, at the same time. */
  uint32_t ppa_lanes;
  int ppa_helper_core; /* 0 or 1; m5_pocket_app_config_defaults sets 1 */
  /* Raster-row quantum of the split (0: dpi.row_alignment for
   * M5_POCKET_DISPLAY_ESP_DPI, else 1). */
  uint32_t ppa_row_alignment;
#endif
} m5_pocket_display_config;

/* Input callbacks run on the app task once per frame, before the frame.
 * Every callback is optional. */
typedef struct {
  void *context;
  /* POCKET_BTN_* bits held now (pocket_spec.h). */
  uint32_t (*buttons)(void *context);
  /* One contact in logical pixels; true while touched. The host publishes
   * the bridge values pointerX, pointerY (numbers) and pointerDown (0/1)
   * from it in both modes. */
  bool (*touch)(void *context, float *x, float *y);
  /* Relative axis deltas in signed millidegrees, axes 0 (primary) and 1
   * (secondary). */
  void (*axes)(void *context, int32_t deltas[2]);
  /* A fused motion estimate (input.motion.* capabilities). Fill the record
   * and point its members at storage valid until the next call; return
   * false when there is no new estimate. struct_size is set by the host. */
  bool (*motion)(void *context, pocket_motion_state *state);
  /* Further input sources, for example pocket_input_gpio. Their storage
   * stays live until m5_pocket_app_stop returns. */
  const pocket_input_source_v1 *const *sources;
  void *const *source_contexts;
  size_t source_count;
} m5_pocket_input_config;

typedef struct {
  uint32_t frames;
  uint32_t frame_errors;
  /* Cadence slots without a presented frame; frames_caught_up of them ran
   * the application's frame without presenting it. */
  uint32_t frames_skipped;
  uint32_t max_frame_us;
  uint32_t last_frame_us;
  /* Bytes of the app task stack never used. m5_pocket_app_get_stats reads
   * them from the kernel, which scans the unused part of the stack. */
  uint32_t stack_free_min;
  /* The same for the internal-stack helper task; 0 before its first call
   * and without that task. */
  uint32_t internal_stack_free_min;
  uint32_t frames_caught_up;
} m5_pocket_app_stats;

typedef struct m5_pocket_app m5_pocket_app;
struct JSContext;

typedef struct {
  size_t struct_size;
  /* m5_pocket_app_embedded(). */
  const m5_pocket_app_image *image;
  m5_pocket_display_config display;
  m5_pocket_input_config input;
  /* Runtime heap limit in bytes (0: 1 MiB). */
  size_t heap_limit;
  /* JS mode guest limits (0: 2 MiB heap, 64 KiB stack). The QuickJS stack
   * limit must stay below task_stack_bytes. */
  size_t js_heap_limit;
  size_t js_stack_limit;
  bool js_prefer_psram;
  /* App task (0: Kconfig defaults). task_stack_caps 0 is internal RAM;
   * MALLOC_CAP_SPIRAM puts the stack in PSRAM. A task with a PSRAM stack
   * cannot make a flash operation (NVS, FAT, Wi-Fi start): the host then
   * runs on_request on a helper task with an internal stack
   * (CONFIG_M5_POCKET_APP_INTERNAL_STACK bytes), and the other hooks use
   * m5_pocket_app_run_internal for such work. */
  uint32_t task_stack_bytes;
  uint32_t task_stack_caps;
  int task_priority;
  int task_core; /* -1: no affinity */
  /* Called on the app task before every frame: poll sensors, publish
   * bridge values. */
  void (*before_frame)(void *context);
  /* Called for each request the application made, while the app task
   * waits: on the app task, or on the internal-stack helper task when the
   * app task's stack is in PSRAM. */
  m5_pocket_request_fn on_request;
  /* Called on the app task after every frame with its PocketJS status. */
  void (*after_frame)(void *context, int32_t status);
  /* JS mode only: called after QuickJS context creation and before guest
   * bundle evaluation so plugins can attach native JS globals. */
  void (*on_guest_ready)(void *context, struct JSContext *js_ctx);
  /* JS mode only: called after boot_deferred / advance and before present
   * (e.g. 3D scene renderers updating dynamic textures). Return
   * POCKET_STATUS_OK (0) on success. */
  int32_t (*before_present)(void *context, pocket_runtime *runtime);
  void *hook_context;
  /* For each cadence slot a frame overran, up to this many, the
   * application's frame runs once more without presentation (before_frame,
   * input, guest turn, requests, core ticks; no after_frame), so its frame
   * count keeps the cadence. 0 skips the slots. */
  uint32_t catch_up_frames;
  /* The display's refresh as the cadence (optional), for a display that
   * shows a frame at its next refresh. Called on the app task after every
   * frame: it blocks until the display's next refresh and returns the
   * refreshes since its last return, 1 when the frame took less than one.
   * Each refresh is a cadence slot: the frame after it starts at the
   * refresh, and the refreshes a frame overran count as skipped slots
   * (catch_up_frames). The application still counts tick_hz frames a
   * second, so a display that refreshes at another rate runs it at that
   * rate. A return of 0 (no refresh in time) leaves that frame to the
   * host's timer. */
  uint32_t (*wait_refresh)(void *context);
  /* JS mode: decoded bytes of the bundle's pictures kept past a frame (0:
   * every picture once drawn). An AOT application sets its own in mount. */
  size_t js_texture_budget;
  /* JS mode: bytes the QuickJS heap may grow before its cycle collector runs
   * (0: by half of what the last collection left, QuickJS's own rule). */
  size_t js_gc_growth;
} m5_pocket_app_config;

/* The mode this firmware was built in. */
m5_pocket_app_mode m5_pocket_app_build_mode(void);

/* Fill defaults: struct_size, the embedded image and the app task settings
 * from Kconfig. The display and inputs remain for the program to fill.
 * Inline, so that the call to m5_pocket_app_embedded stays in the component
 * the m5_pocket_app() helper generated it for. */
static inline void m5_pocket_app_config_defaults(m5_pocket_app_config *config) {
  *config = (m5_pocket_app_config){
      .struct_size = sizeof(*config),
      .image = m5_pocket_app_embedded(),
      .heap_limit = 1024 * 1024,
      .js_heap_limit = 2 * 1024 * 1024,
      .js_stack_limit = 64 * 1024,
      .task_stack_bytes = CONFIG_M5_POCKET_APP_TASK_STACK,
      .task_priority = CONFIG_M5_POCKET_APP_TASK_PRIORITY,
      .task_core = -1,
  };
#if CONFIG_IDF_TARGET_ESP32P4
  config->display.ppa_helper_core = 1;
#endif
}

/* Create the display, renderer and inputs, boot the application and start
 * the app task. Returns after the first frame is presented or boot failed.
 * ESP_ERR_INVALID_ARG: bad configuration; ESP_ERR_NO_MEM: allocation;
 * ESP_ERR_INVALID_STATE: an app is already running; ESP_FAIL: runtime
 * creation or boot failed (see the log). */
esp_err_t m5_pocket_app_start(const m5_pocket_app_config *config,
                              m5_pocket_app **out);

/* Stop the app task, then destroy the runtime, renderer, display adapter and
 * input sources, in that order. Panel and touch handles stay the program's. */
esp_err_t m5_pocket_app_stop(m5_pocket_app *app);

esp_err_t m5_pocket_app_get_stats(m5_pocket_app *app, m5_pocket_app_stats *out);

/* Run fn(context) on a stack in internal RAM and wait for it: directly when
 * the calling task's stack is internal, else on the host's helper task. For
 * flash operations from the hooks of an app task whose stack is in PSRAM.
 * ESP_ERR_INVALID_STATE: the caller's stack is in PSRAM and no app with a
 * PSRAM stack runs. */
esp_err_t m5_pocket_app_run_internal(void (*fn)(void *context), void *context);

/* POCKET_BTN_* bits the frame profiler's console holds (`k <mask>`), for a
 * program that also reads its keys outside the buttons callback; 0 without
 * CONFIG_M5_POCKET_APP_PROFILE. The host merges them into the buttons
 * callback's result itself. Call from the app task hooks. */
uint32_t m5_pocket_app_scripted_buttons(void);

/* JS mode: the running pocket_runtime, for runtime operations such as
 * pocket/textures.h. Call only from the app task (before_frame, on_request,
 * after_frame). NULL in AOT mode (the application library owns its Ui) and
 * before the backend booted. */
pocket_runtime *m5_pocket_app_runtime(m5_pocket_app *app);

/* Most image names m5_pocket_app_set_texture binds at once. */
#define M5_POCKET_APP_TEXTURES_MAX 8

/* Upload a picture the program produced (a decoded photo, a camera frame)
 * and bind it to an image name the views draw (`<Image src={name}>`), in
 * either mode. `rgb565` holds height rows of width PSM_5650 pixels (red in
 * the low five bits, as pocket_spec.h and the JS pak), stride_bytes apart
 * (>= width * 2); width and height are powers of two. The previous texture
 * this function bound to `name` is freed. NULL pixels free it and unbind the
 * name. Image nodes created or re-bound afterwards draw the new texture:
 * publish a device.ts value (for example the handle) so the view remounts.
 * `handle` (optional) receives the texture handle, -1 when unbound.
 *
 * Call only from the app task hooks (before_frame, on_request, after_frame).
 * JS mode uploads through pocket/textures.h and binds the name in the guest
 * at the start of the next frame (js/m5-bridge.ts, registerTexture); AOT
 * mode uploads into the compiled app's Ui and calls Ui::register_image.
 * ESP_ERR_INVALID_ARG: bad name, size or stride; ESP_ERR_NO_MEM: no free
 * name slot or upload failure; ESP_ERR_INVALID_STATE: not running. */
esp_err_t m5_pocket_app_set_texture(m5_pocket_app *app, const char *name,
                                    const uint16_t *rgb565, uint32_t width,
                                    uint32_t height, size_t stride_bytes,
                                    int32_t *handle);

#ifdef __cplusplus
}
#endif

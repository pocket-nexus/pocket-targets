/* SPDX-License-Identifier: MIT */
/* Kindle Linux E-Ink PocketJS runtime host library. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pocket_drivers.h"
#include "pocket_kindle/bridge.h"
#include "pocket_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

struct JSContext;

/* E-Ink panel waveform policy. */
typedef enum {
  POCKET_EINK_WAVEFORM_AUTO = 0,
  POCKET_EINK_WAVEFORM_A2 = 1,
  POCKET_EINK_WAVEFORM_DU = 2,
  POCKET_EINK_WAVEFORM_GLR16 = 3,
  POCKET_EINK_WAVEFORM_GC16 = 4,
  POCKET_EINK_WAVEFORM_GCK16 = 5,
  POCKET_EINK_WAVEFORM_GLKW16 = 6,
} pocket_eink_waveform;

/* RGBA8 -> Y8 E-Ink dithering algorithm. */
typedef enum {
  POCKET_EINK_DITHER_NONE = 0,
  POCKET_EINK_DITHER_BAYER4 = 1,
  POCKET_EINK_DITHER_ATKINSON = 2,
} pocket_eink_dither;

/* Optional hardware swipe transition (MTK hwtcon). */
typedef enum {
  POCKET_EINK_SWIPE_NONE = 0,
  POCKET_EINK_SWIPE_DOWN = 1,
  POCKET_EINK_SWIPE_UP = 2,
  POCKET_EINK_SWIPE_LEFT = 3,
  POCKET_EINK_SWIPE_RIGHT = 4,
} pocket_eink_swipe;

/* Low-level panel operations supplied by the board host (wrapping its BSP). */
typedef struct {
  void *context;
  uint32_t width;
  uint32_t height;
  int32_t (*blit_y8)(void *context, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     const uint8_t *src, size_t src_stride);
  int32_t (*refresh)(void *context, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     pocket_eink_waveform waveform, bool full_flash, pocket_eink_swipe swipe,
                     uint32_t *out_marker);
  int32_t (*wait_submission)(void *context, uint32_t marker);
  int32_t (*wait_complete)(void *context, uint32_t marker);
} pocket_kindle_panel_ops;

typedef struct {
  uint64_t refresh_count;
  uint32_t last_refresh_us;
  pocket_eink_waveform mode;
  pocket_eink_waveform last_waveform;
  pocket_eink_dither dither;
  bool inverted;
} pocket_kindle_eink_stats;

typedef struct pocket_kindle_display pocket_kindle_display;
typedef struct pocket_kindle_guest pocket_kindle_guest;

/* Opaque app handle passed to `pocket_modules_on_app_start(struct pocket_app *)`. */
typedef struct pocket_app {
  pocket_runtime *runtime;
  pocket_kindle_display *display;
  pocket_kindle_guest *guest;
  bool exit_requested;
} pocket_app;

/* Monotonic clock in microseconds. */
uint64_t pocket_kindle_now_us(void);
void pocket_kindle_sleep_us(uint64_t us);

/* E-Ink display adapter (implements pocket_display_output_v1). */
pocket_kindle_display *pocket_kindle_display_create(const pocket_kindle_panel_ops *ops);
void pocket_kindle_display_destroy(pocket_kindle_display *display);
const pocket_display_output_v1 *pocket_kindle_display_vtable(void);

void pocket_kindle_display_set_mode(pocket_kindle_display *display, pocket_eink_waveform mode);
void pocket_kindle_display_set_dither(pocket_kindle_display *display, pocket_eink_dither dither);
void pocket_kindle_display_set_inverted(pocket_kindle_display *display, bool inverted);
void pocket_kindle_display_request_refresh(pocket_kindle_display *display,
                                           pocket_eink_waveform waveform, bool full_flash);
void pocket_kindle_display_request_swipe(pocket_kindle_display *display, pocket_eink_swipe swipe);
/* Poll pending anti-ghosting Regal cleanup during idle frames. */
void pocket_kindle_display_poll_idle(pocket_kindle_display *display);
void pocket_kindle_display_get_stats(const pocket_kindle_display *display,
                                     pocket_kindle_eink_stats *out);
const char *pocket_eink_waveform_name(pocket_eink_waveform wf);
const char *pocket_eink_dither_name(pocket_eink_dither dither);
/* Write the current Y8 grayscale screen buffer to a PGM file (P5). */
int32_t pocket_kindle_display_save_pgm(const pocket_kindle_display *display, const char *path);

/* QuickJS-NG guest adapter. */
typedef struct {
  size_t heap_limit;
  size_t stack_limit;
  const uint8_t *engine_abi;
} pocket_kindle_guest_config;

pocket_kindle_guest *pocket_kindle_guest_create(const pocket_kindle_guest_config *config);
void pocket_kindle_guest_destroy(pocket_kindle_guest *guest);
const pocket_guest_v1 *pocket_kindle_guest_vtable(void);
struct JSContext *pocket_kindle_guest_context(pocket_kindle_guest *guest);
const char *pocket_kindle_guest_error(const pocket_kindle_guest *guest);

/* Package source (embedded byte array or loaded from file). */
typedef struct {
  const uint8_t *data;
  size_t size;
  bool owned;
} pocket_kindle_package;

int32_t pocket_kindle_package_load_file(pocket_kindle_package *pkg, const char *path);
void pocket_kindle_package_init_memory(pocket_kindle_package *pkg, const uint8_t *data,
                                       size_t size);
void pocket_kindle_package_free(pocket_kindle_package *pkg);
const pocket_package_source_v1 *pocket_kindle_package_vtable(void);

/* Dynamic RGBA8888 texture upload & in-place region update for native modules. */
int32_t pocket_kindle_upload_texture_rgba(pocket_runtime *runtime, const char *name,
                                          const uint8_t *rgba, uint32_t width, uint32_t height);
int32_t pocket_kindle_update_texture_rgba(pocket_runtime *runtime, int32_t handle, uint32_t x,
                                          uint32_t y, uint32_t width, uint32_t height,
                                          const uint8_t *rgba);

/* Built-in request handler for `eink.*` and `sys.exit` requests.
 * Returns true if the request was handled. */
bool pocket_kindle_handle_builtin_request(pocket_app *app, const pocket_app_request *request);

#ifdef __cplusplus
}
#endif

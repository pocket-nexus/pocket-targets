#pragma once
#include "app_internal.h"
#include "sdkconfig.h"

/* Frame profiler (CONFIG_POCKET_APP_PROFILE). One tick is cut into the
 * stages below; the time between two marks belongs to the stage entered at
 * the first one. Stages 2 to 8 are entered from the AOT library
 * (kits/esp-idf/rust/pocket_app_aot/src/sys.rs); the others from the host. In
 * JS mode the guest turn, the core ticks and the draw list are all PRE. */
enum {
  POCKET_APP_STAGE_PRE = 0,       /* runtime entry, input encoding */
  POCKET_APP_STAGE_INPUT = 1,     /* input source poll (touch read) */
  POCKET_APP_STAGE_BRIDGE = 2,    /* board values and events into device.ts */
  POCKET_APP_STAGE_TRANSLATE = 3, /* guest frame into microts::Input */
  POCKET_APP_STAGE_APP_INPUT = 4, /* AppApp::frame up to the model snapshot */
  POCKET_APP_STAGE_MODEL = 5,     /* model resume, dispatch, react, settle */
  POCKET_APP_STAGE_VIEW = 6,      /* view update, lifecycle hooks, commands */
  POCKET_APP_STAGE_REQUESTS = 7,  /* requests to the program */
  POCKET_APP_STAGE_DRAW = 8,      /* core ticks, layout, draw list */
  POCKET_APP_STAGE_DAMAGE = 9,    /* damage plan, up to the first strip */
  POCKET_APP_STAGE_RASTER = 10,   /* acquire to flush of every strip */
  POCKET_APP_STAGE_FLUSH = 11,    /* byte swap and transfer submission */
  POCKET_APP_STAGE_WAIT = 12,     /* blocked on a strip transfer */
  POCKET_APP_STAGE_POST = 13,     /* between strips, damage commit */
  POCKET_APP_STAGE_COUNT = 14,
};

/* Enter a stage. Always linked: the AOT library calls it. A no-op outside a
 * tick and without the profiler. Stage VIEW is taken only from MODEL. */
void pocket_app_profile_stage(uint32_t stage);

#if CONFIG_POCKET_APP_PROFILE
/* Put the timing display table in front of devices->display. */
void pocket_app_profile_wrap_display(pocket_app_devices *devices);
void pocket_app_profile_boot(uint32_t boot_us);
/* Around the program's before_frame hook, on the app task. */
void pocket_app_profile_hook_begin(void);
void pocket_app_profile_tick_begin(void);
void pocket_app_profile_tick_end(const pocket_app *app);
/* The stage of the running tick, POCKET_APP_STAGE_COUNT outside one. */
uint32_t pocket_app_profile_current(void);
/* profile_tools.c: the console task; the sampler timer, attached from the
 * app task; the scripted contact and buttons, merged into one input poll. */
void pocket_app_profile_tools_start(void);
void pocket_app_profile_sampler_attach(void);
void pocket_app_profile_input(uint32_t *buttons, bool *down, float *x,
                              float *y);
uint32_t pocket_app_profile_buttons(void);
/* One log line "N <text>" from the reporter task; callable from any task. */
void pocket_app_profile_note(const char *format, ...)
    __attribute__((format(printf, 1, 2)));
#else
static inline void
pocket_app_profile_wrap_display(pocket_app_devices *devices) {
  (void)devices;
}
static inline void pocket_app_profile_boot(uint32_t boot_us) { (void)boot_us; }
static inline void pocket_app_profile_hook_begin(void) {}
static inline void pocket_app_profile_tick_begin(void) {}
static inline void pocket_app_profile_tick_end(const pocket_app *app) {
  (void)app;
}
static inline void pocket_app_profile_input(uint32_t *buttons, bool *down,
                                            float *x, float *y) {
  (void)buttons;
  (void)down;
  (void)x;
  (void)y;
}
static inline uint32_t pocket_app_profile_buttons(void) { return 0; }
static inline void pocket_app_profile_note(const char *format, ...) {
  (void)format;
}
#endif

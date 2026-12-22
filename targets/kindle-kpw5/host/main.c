/* SPDX-License-Identifier: MIT */
/* Composable Amazon Kindle Paperwhite 5 (MT8110, 1236x1648 Carta 1200) PocketJS host.
 *
 * Brings up `/dev/fb0` (`hwtcon_v2`), `pt_mt` Type-B multi-touch, `bd71828-pwrkey`,
 * the E-Ink display pipeline, QuickJS-NG 0.16.2 guest, and dispatches every
 * `pocket_modules_*` lifecycle hook to composed `PocketNativeModule`s. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kindle_kpw5_bsp.h"
#include "kindle_kpw5_host.h"
#include "pocket_kindle/app.h"
#include "pocket_kindle/bridge.h"
#include "pocket_modules_gen.h"
#include "pocket_profile.h"
#include "pocket_quickjs_abi.h"
#include "pocket_spec.h"

#define GUEST_HEAP_BYTES (32u * 1024u * 1024u)
#define GUEST_STACK_BYTES (512u * 1024u)
#define RUNTIME_HEAP_BYTES (32u * 1024u * 1024u)

extern const uint8_t pocketjs_app_data[];
extern const uint32_t pocketjs_app_size;

static volatile sig_atomic_t g_stop_signal = 0;
static volatile sig_atomic_t g_shot_signal = 0;

static kindle_kpw5_bsp *g_bsp = NULL;
static pocket_app g_app;
static kindle_kpw5_input_state g_last_input;
static pocket_kindle_package g_package;
static uint32_t g_raster_density = 2u;

pocket_app *kindle_kpw5_host_app(void) { return &g_app; }
kindle_kpw5_bsp *kindle_kpw5_host_bsp(void) { return g_bsp; }
pocket_runtime *kindle_kpw5_host_runtime(void) { return g_app.runtime; }
pocket_kindle_display *kindle_kpw5_host_display(void) { return g_app.display; }
const kindle_kpw5_input_state *kindle_kpw5_host_input(void) { return &g_last_input; }

static void on_stop_signal(int sig) {
  (void)sig;
  g_stop_signal = 1;
}

static void on_shot_signal(int sig) {
  (void)sig;
  g_shot_signal = 1;
}

/* ---- BSP -> pocket_kindle_panel_ops adapters ---- */

static kindle_kpw5_waveform map_waveform(pocket_eink_waveform wf) {
  switch (wf) {
  case POCKET_EINK_WAVEFORM_A2:
    return KPW5_WF_A2;
  case POCKET_EINK_WAVEFORM_DU:
    return KPW5_WF_DU;
  case POCKET_EINK_WAVEFORM_GL16:
    return KPW5_WF_GL16;
  case POCKET_EINK_WAVEFORM_GLR16:
    return KPW5_WF_GLR16;
  case POCKET_EINK_WAVEFORM_GC16:
    return KPW5_WF_GC16;
  case POCKET_EINK_WAVEFORM_GCK16:
    return KPW5_WF_GCK16;
  case POCKET_EINK_WAVEFORM_GLKW16:
    return KPW5_WF_GLKW16;
  case POCKET_EINK_WAVEFORM_AUTO:
  default:
    return KPW5_WF_AUTO;
  }
}

static kindle_kpw5_swipe map_swipe(pocket_eink_swipe swipe) {
  switch (swipe) {
  case POCKET_EINK_SWIPE_DOWN:
    return KPW5_SWIPE_DOWN;
  case POCKET_EINK_SWIPE_UP:
    return KPW5_SWIPE_UP;
  case POCKET_EINK_SWIPE_LEFT:
    return KPW5_SWIPE_LEFT;
  case POCKET_EINK_SWIPE_RIGHT:
    return KPW5_SWIPE_RIGHT;
  case POCKET_EINK_SWIPE_NONE:
  default:
    return KPW5_SWIPE_NONE;
  }
}

static int32_t panel_blit_y8(void *ctx, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                             const uint8_t *src, size_t src_stride) {
  return kindle_kpw5_fb_blit_y8((kindle_kpw5_bsp *)ctx, x, y, w, h, src, src_stride);
}

static int32_t panel_refresh(void *ctx, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                             pocket_eink_waveform waveform, bool full,
                             pocket_eink_swipe swipe, uint32_t *out_marker) {
  return kindle_kpw5_fb_refresh((kindle_kpw5_bsp *)ctx, x, y, w, h, map_waveform(waveform),
                                full, map_swipe(swipe), out_marker);
}

static int32_t panel_wait_submission(void *ctx, uint32_t marker) {
  return kindle_kpw5_fb_wait_submission((kindle_kpw5_bsp *)ctx, marker);
}

static int32_t panel_wait_completed(void *ctx, uint32_t *out_markers, uint32_t capacity) {
  return kindle_kpw5_fb_wait_any((kindle_kpw5_bsp *)ctx, out_markers, capacity);
}

/* ---- pocket_input_source_v1 adapter ---- */

static uint32_t input_classes(void *ctx) {
  (void)ctx;
  return POCKET_INPUT_CLASS_BUTTONS | POCKET_INPUT_CLASS_CONTACT;
}

static int32_t input_poll(void *ctx, pocket_input_frame_builder *builder) {
  (void)ctx;
  if (builder == NULL || builder->append == NULL) {
    return POCKET_STATUS_INVALID;
  }

  pocket_contact contacts[5];
  size_t contact_count = 0u;
  const float inv_scale = 1.0f / (float)(g_raster_density ? g_raster_density : 1u);

  for (uint32_t i = 0u; i < g_last_input.count && contact_count < 5u; ++i) {
    const kindle_kpw5_touch_point *pt = &g_last_input.points[i];
    contacts[contact_count].struct_size = sizeof(pocket_contact);
    contacts[contact_count].surface = 0u;
    contacts[contact_count].id = pt->id;
    contacts[contact_count].x = (float)pt->x * inv_scale;
    contacts[contact_count].y = (float)pt->y * inv_scale;
    contacts[contact_count].cancelled = 0u;
    ++contact_count;
  }

  uint32_t buttons = g_last_input.power_key_down ? POCKET_BTN_START : 0u;
  if (pocket_modules_has_buttons()) {
    buttons |= pocket_modules_buttons(NULL);
  }

  pocket_input_frame frame;
  memset(&frame, 0, sizeof(frame));
  frame.struct_size = sizeof(frame);
  frame.buttons = buttons;
  frame.contacts = contact_count > 0u ? contacts : NULL;
  frame.contact_count = contact_count;
  return builder->append(builder->context, &frame);
}

static const pocket_input_source_v1 INPUT_VTABLE = {
    .struct_size = sizeof(pocket_input_source_v1),
    .classes = input_classes,
    .poll = input_poll,
};

static void on_request(void *ctx, const pocket_app_request *req) {
  (void)ctx;
  (void)pocket_kindle_handle_builtin_request(&g_app, req);
  pocket_modules_on_request(NULL, req);
}

static void publish_pointer_bridge(void) {
  if (g_last_input.count > 0u) {
    const kindle_kpw5_touch_point *pt = &g_last_input.points[0];
    const double inv = 1.0 / (double)(g_raster_density ? g_raster_density : 1u);
    (void)pocket_bridge_set_number("pointerX", (double)pt->x * inv);
    (void)pocket_bridge_set_number("pointerY", (double)pt->y * inv);
    (void)pocket_bridge_set_bool("pointerDown", true);
  } else {
    (void)pocket_bridge_set_bool("pointerDown", false);
  }
}

int main(int argc, char **argv) {
  const char *pkg_override = NULL;
  const char *shot_path = NULL;
  uint64_t max_frames = 0u;
  pocket_eink_dither init_dither = POCKET_EINK_DITHER_BAYER4;
  pocket_eink_waveform init_mode = POCKET_EINK_WAVEFORM_AUTO;
  bool eink_log = false;
  bool has_tap = false;
  int32_t tap_x = 0;
  int32_t tap_y = 0;

  for (int i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "--package") == 0 && i + 1 < argc) {
      pkg_override = argv[++i];
    } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
      max_frames = strtoull(argv[++i], NULL, 10);
    } else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
      shot_path = argv[++i];
    } else if (strcmp(argv[i], "--tap") == 0 && i + 1 < argc) {
      if (sscanf(argv[++i], "%d,%d", &tap_x, &tap_y) == 2) {
        has_tap = true;
      }
    } else if (strcmp(argv[i], "--eink-log") == 0) {
      eink_log = true;
    } else if (strcmp(argv[i], "--dither") == 0 && i + 1 < argc) {
      const char *d = argv[++i];
      if (strcmp(d, "none") == 0) {
        init_dither = POCKET_EINK_DITHER_NONE;
      } else if (strcmp(d, "atkinson") == 0) {
        init_dither = POCKET_EINK_DITHER_ATKINSON;
      } else {
        init_dither = POCKET_EINK_DITHER_BAYER4;
      }
    } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
      const char *m = argv[++i];
      if (strcmp(m, "a2") == 0) {
        init_mode = POCKET_EINK_WAVEFORM_A2;
      } else if (strcmp(m, "du") == 0) {
        init_mode = POCKET_EINK_WAVEFORM_DU;
      } else if (strcmp(m, "glr16") == 0) {
        init_mode = POCKET_EINK_WAVEFORM_GLR16;
      } else if (strcmp(m, "gc16") == 0) {
        init_mode = POCKET_EINK_WAVEFORM_GC16;
      } else {
        init_mode = POCKET_EINK_WAVEFORM_AUTO;
      }
    } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      printf("PocketJS Kindle Paperwhite 5 host (%s)\n"
             "Usage: %s [--package app.pkb] [--frames N] [--screenshot out.pgm]\n"
             "          [--mode auto|a2|du|glr16|gc16] [--dither none|bayer|atkinson]\n"
             "          [--eink-log]\n",
             pocket_profile.id, argv[0]);
      return 0;
    }
  }

  signal(SIGINT, on_stop_signal);
  signal(SIGTERM, on_stop_signal);
  signal(SIGHUP, on_stop_signal);
  signal(SIGUSR1, on_shot_signal);

  fprintf(stderr, "[PocketJS] Kindle KPW5: profile=%s (%ux%u @%ux, %uHz)\n", pocket_profile.id,
          (unsigned)pocket_profile.facts->display->physical[0],
          (unsigned)pocket_profile.facts->display->physical[1],
          (unsigned)pocket_profile.facts->display->raster_density,
          (unsigned)pocket_profile.tick_hz);

  g_raster_density = pocket_profile.facts->display->raster_density;

  g_bsp = kindle_kpw5_bsp_open();
  if (g_bsp == NULL) {
    fprintf(stderr, "[PocketJS] failed to initialize Kindle KPW5 BSP\n");
    return 1;
  }

  kindle_kpw5_panel_info pi;
  if (kindle_kpw5_panel_info_get(g_bsp, &pi) == 0) {
    fprintf(stderr, "[PocketJS] EPDC panel=%s vcom=%dmV temp=%dC\n", pi.waveform_file,
            (int)pi.vcom_mv, (int)pi.temp_c);
  }

  pocket_modules_init();

  const pocket_kindle_panel_ops panel_ops = {
      .context = g_bsp,
      .width = kindle_kpw5_fb_width(g_bsp),
      .height = kindle_kpw5_fb_height(g_bsp),
      .blit_y8 = panel_blit_y8,
      .refresh = panel_refresh,
      .wait_submission = panel_wait_submission,
      .wait_completed = panel_wait_completed,
  };
  g_app.display = pocket_kindle_display_create(&panel_ops);
  if (g_app.display == NULL) {
    fprintf(stderr, "[PocketJS] failed to create E-Ink display\n");
    kindle_kpw5_bsp_close(g_bsp);
    return 1;
  }
  pocket_kindle_display_set_log(g_app.display, eink_log);
  pocket_kindle_display_set_mode(g_app.display, init_mode);
  pocket_kindle_display_set_dither(g_app.display, init_dither);

  if (pkg_override != NULL) {
    if (pocket_kindle_package_load_file(&g_package, pkg_override) != POCKET_STATUS_OK) {
      fprintf(stderr, "[PocketJS] failed to load package %s\n", pkg_override);
      pocket_kindle_display_destroy(g_app.display);
      kindle_kpw5_bsp_close(g_bsp);
      return 1;
    }
  } else {
    pocket_kindle_package_init_memory(&g_package, pocketjs_app_data, (size_t)pocketjs_app_size);
  }

  const pocket_kindle_guest_config guest_cfg = {
      .heap_limit = GUEST_HEAP_BYTES,
      .stack_limit = GUEST_STACK_BYTES,
      .engine_abi = POCKET_QUICKJS_ENGINE_ABI_EMBEDDED_QUICKJS_NG_0_16_2,
  };
  g_app.guest = pocket_kindle_guest_create(&guest_cfg);
  if (g_app.guest == NULL) {
    fprintf(stderr, "[PocketJS] failed to create QuickJS guest\n");
    pocket_kindle_package_free(&g_package);
    pocket_kindle_display_destroy(g_app.display);
    kindle_kpw5_bsp_close(g_bsp);
    return 1;
  }

  pocket_bridge_set_request_handler(on_request, NULL);
  if (pocket_kindle_bridge_install_js(pocket_kindle_guest_context(g_app.guest)) !=
      POCKET_STATUS_OK) {
    fprintf(stderr, "[PocketJS] failed to install pocketDevice bridge\n");
    goto cleanup;
  }
  if (pocket_modules_has_on_guest_ready()) {
    pocket_modules_on_guest_ready(NULL, pocket_kindle_guest_context(g_app.guest));
  }

  pocket_runtime_config rt_cfg;
  memset(&rt_cfg, 0, sizeof(rt_cfg));
  rt_cfg.struct_size = sizeof(rt_cfg);
  memcpy(rt_cfg.profile_hash, pocket_profile.profile_hash, sizeof(rt_cfg.profile_hash));
  rt_cfg.host_abi = pocket_profile.host_abi;
  rt_cfg.tick_hz = pocket_profile.tick_hz;
  rt_cfg.heap_limit = RUNTIME_HEAP_BYTES;
  rt_cfg.frame_buffer_budget =
      (size_t)kindle_kpw5_fb_width(g_bsp) * (size_t)kindle_kpw5_fb_height(g_bsp) * 4u;
  rt_cfg.profile = pocket_profile.facts;

  g_app.runtime = pocket_runtime_create(&rt_cfg);
  if (g_app.runtime == NULL) {
    fprintf(stderr, "[PocketJS] pocket_runtime_create failed\n");
    goto cleanup;
  }

  if (pocket_runtime_set_package_source(g_app.runtime, pocket_kindle_package_vtable(),
                                        &g_package) != POCKET_STATUS_OK ||
      pocket_runtime_set_guest(g_app.runtime, pocket_kindle_guest_vtable(), g_app.guest) !=
          POCKET_STATUS_OK ||
      pocket_runtime_add_display(g_app.runtime, pocket_kindle_display_vtable(), g_app.display,
                                 POCKET_RENDERER_SOFTWARE) != POCKET_STATUS_OK ||
      pocket_runtime_add_input_source(g_app.runtime, &INPUT_VTABLE, NULL) != POCKET_STATUS_OK) {
    fprintf(stderr, "[PocketJS] driver registration failed\n");
    goto cleanup;
  }

  uint64_t t0 = pocket_kindle_now_us();
  int32_t st = pocket_runtime_boot_deferred(g_app.runtime);
  uint64_t boot_us = pocket_kindle_now_us() - t0;
  if (st != POCKET_STATUS_OK) {
    fprintf(stderr, "[PocketJS] boot_deferred failed (%d): %s\n", (int)st,
            pocket_kindle_guest_error(g_app.guest));
    goto cleanup;
  }

  pocket_modules_on_app_start(&g_app);
  pocket_modules_before_frame(NULL);

  if (pocket_modules_has_before_present()) {
    st = pocket_modules_before_present(NULL, g_app.runtime);
    if (st != POCKET_STATUS_OK) {
      fprintf(stderr, "[PocketJS] before_present failed (%d)\n", (int)st);
      goto cleanup;
    }
  }

  uint64_t t1 = pocket_kindle_now_us();
  st = pocket_runtime_present(g_app.runtime);
  if (st == POCKET_STATUS_OK) {
    st = pocket_runtime_complete_presentation(g_app.runtime);
  }
  uint64_t first_pres_us = pocket_kindle_now_us() - t1;
  if (st != POCKET_STATUS_OK) {
    fprintf(stderr, "[PocketJS] first present failed (%d)\n", (int)st);
    goto cleanup;
  }

  pocket_runtime_timing timing = {.struct_size = sizeof(timing)};
  uint32_t cadence_hz = 20u;
  if (pocket_runtime_get_timing(g_app.runtime, &timing) == POCKET_STATUS_OK &&
      timing.cadence_hz > 0u) {
    cadence_hz = timing.cadence_hz;
  }
  fprintf(stderr, "[PocketJS] boot OK: js=%lluus first_present=%lluus cadence=%uHz\n",
          (unsigned long long)boot_us, (unsigned long long)first_pres_us, (unsigned)cadence_hz);

  pocket_tick_schedule *sched =
      pocket_tick_schedule_create(cadence_hz, pocket_kindle_now_us(), 200000ull);
  uint64_t frames = 0u;
  uint32_t frame_errors = 0u;

  while (!g_stop_signal && !g_app.exit_requested) {
    if (max_frames > 0u && frames >= max_frames) {
      break;
    }
    if (sched != NULL) {
      uint64_t deadline = 0u;
      if (pocket_tick_schedule_deadline(sched, &deadline) == POCKET_STATUS_OK) {
        uint64_t now = pocket_kindle_now_us();
        if (deadline > now) {
          pocket_kindle_sleep_us(deadline - now);
        }
      }
      pocket_tick_timing slot = {.struct_size = sizeof(slot)};
      uint32_t ready = 0u;
      (void)pocket_tick_schedule_poll(sched, pocket_kindle_now_us(), &slot, &ready);
      if (!ready) {
        continue;
      }
    } else {
      pocket_kindle_sleep_us(1000000ull / cadence_hz);
    }

    kindle_kpw5_input_poll(g_bsp, &g_last_input);
    if (has_tap && frames >= 4u && frames <= 6u) {
      g_last_input.count = 1u;
      g_last_input.points[0].id = 0u;
      g_last_input.points[0].x = tap_x * (int32_t)g_raster_density;
      g_last_input.points[0].y = tap_y * (int32_t)g_raster_density;
      g_last_input.points[0].pressure = 128;
      g_last_input.points[0].major = 24;
    }
    publish_pointer_bridge();
    pocket_modules_before_frame(NULL);

    if (pocket_modules_has_before_present()) {
      st = pocket_runtime_advance(g_app.runtime);
      if (st == POCKET_STATUS_OK) {
        st = pocket_modules_before_present(NULL, g_app.runtime);
      }
      if (st == POCKET_STATUS_OK) {
        st = pocket_runtime_present(g_app.runtime);
      }
    } else {
      st = pocket_runtime_tick(g_app.runtime);
    }
    if (st != POCKET_STATUS_OK) {
      if (frame_errors == 0u) {
        fprintf(stderr, "[PocketJS] frame error (%d): %s\n", (int)st,
                pocket_kindle_guest_error(g_app.guest));
      }
      ++frame_errors;
    }

    pocket_modules_after_frame(NULL, st);

    if (g_shot_signal) {
      g_shot_signal = 0;
      const char *out_p = shot_path != NULL ? shot_path : "/tmp/pocket_kindle.pgm";
      (void)pocket_kindle_display_save_pgm(g_app.display, out_p);
      fprintf(stderr, "[PocketJS] saved screenshot -> %s\n", out_p);
    }

    ++frames;
  }

  if (shot_path != NULL) {
    (void)pocket_kindle_display_save_pgm(g_app.display, shot_path);
    fprintf(stderr, "[PocketJS] saved screenshot -> %s\n", shot_path);
  }

  if (sched != NULL) {
    pocket_tick_schedule_destroy(sched);
  }
  pocket_kindle_eink_stats est;
  memset(&est, 0, sizeof(est));
  pocket_kindle_display_get_stats(g_app.display, &est);
  fprintf(stderr, "[PocketJS] clean shutdown after %llu frames (%u errors, %llu eink refreshes)\n",
          (unsigned long long)frames, (unsigned)frame_errors,
          (unsigned long long)est.refresh_count);

cleanup:
  if (g_app.runtime != NULL) {
    pocket_runtime_destroy(g_app.runtime);
    g_app.runtime = NULL;
  }
  if (g_app.guest != NULL) {
    pocket_kindle_guest_destroy(g_app.guest);
    g_app.guest = NULL;
  }
  pocket_kindle_package_free(&g_package);
  if (g_app.display != NULL) {
    pocket_kindle_display_destroy(g_app.display);
    g_app.display = NULL;
  }
  if (g_bsp != NULL) {
    kindle_kpw5_bsp_close(g_bsp);
    g_bsp = NULL;
  }
  return 0;
}

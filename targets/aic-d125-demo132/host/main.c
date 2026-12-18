/* SPDX-License-Identifier: MIT */
/* Composable ArtInChip D125CxR-DEMO-V1.0 (demo132-nor) PocketJS host entry:
 * brings up the 1024x600 double-buffered RGB565 MIPI-DSI panel with GE2D CMDQ
 * hardware rendering, GT911 5-point touch, and QuickJS-NG 0.16.2 guest,
 * dispatching lifecycle hooks to composed `PocketNativeModule`s. */
#include <aic_core.h>
#include <rtthread.h>
#include <string.h>

#include "aic_d125_bsp.h"
#include "aic_d125_demo132_host.h"
#include "pocket/aic.h"
#include "pocket_modules_gen.h"
#include "pocket_profile.h"
#include "pocket_quickjs_abi.h"

#define MAX_EXTRA_INPUTS 4u
#define BOOT_STACK_BYTES (384u * 1024u)
#define RUNNER_STACK_BYTES (384u * 1024u)
#define GUEST_HEAP_BYTES (8u * 1024u * 1024u)
#define GUEST_STACK_BYTES (256u * 1024u)
#define RUNTIME_HEAP_BYTES (12u * 1024u * 1024u)

extern const uint8_t pocketjs_app_data[];
extern const uint32_t pocketjs_app_size;

static pocket_aic_display *g_display;
static pocket_aic_ge2d *g_ge2d;
static pocket_render_aic_ge2d *g_renderer;
static pocket_aic_touch *g_touch;
static pocket_aic_guest *g_guest;
static pocket_runtime *g_runtime;
static pocket_aic_runner *g_runner;
static pocket_aic_package g_package;

static struct {
  const pocket_input_source_v1 *vtable;
  void *context;
} g_extra_inputs[MAX_EXTRA_INPUTS];
static size_t g_extra_input_count;

pocket_runtime *aic_d125_demo132_runtime(void) { return g_runtime; }
pocket_aic_display *aic_d125_demo132_display(void) { return g_display; }
pocket_aic_ge2d *aic_d125_demo132_ge2d(void) { return g_ge2d; }
pocket_aic_guest *aic_d125_demo132_guest(void) { return g_guest; }

bool aic_d125_demo132_register_input(const pocket_input_source_v1 *vtable, void *context) {
  if (vtable == NULL || g_extra_input_count >= MAX_EXTRA_INPUTS)
    return false;
  g_extra_inputs[g_extra_input_count].vtable = vtable;
  g_extra_inputs[g_extra_input_count].context = context;
  ++g_extra_input_count;
  return true;
}

static void on_before_tick(void *user) { pocket_modules_before_frame(user); }

static int32_t on_before_present(void *user, pocket_runtime *runtime) {
  return pocket_modules_before_present(user, runtime);
}

static void on_after_tick(int32_t status, void *user) {
  pocket_modules_after_frame(user, status);
}

static void print_stats(void) {
  pocket_aic_heap_stats heap = {0};
  pocket_aic_heap_stats_get(&heap);
  if (g_runner != NULL) {
    pocket_aic_runner_stats st = {.struct_size = sizeof(st)};
    if (pocket_aic_runner_stats_get(g_runner, &st) == POCKET_STATUS_OK) {
      rt_kprintf("[PocketJS] frames=%lu skip=%u err=%u last=%uus (adv=%u pres=%u) max=%uus\n",
                 (unsigned long)st.frames, st.frames_skipped, st.frame_errors,
                 st.last_frame_us, st.last_advance_us, st.last_present_us, st.max_frame_us);
    }
  }
  rt_kprintf("[PocketJS] heap=%u/%u/%u KB\n",
             (unsigned)(heap.used / 1024u), (unsigned)(heap.max_used / 1024u),
             (unsigned)(heap.total / 1024u));
  if (g_renderer != NULL) {
    pocket_render_aic_ge2d_stats rs = {.struct_size = sizeof(rs)};
    if (pocket_render_aic_ge2d_stats_get(g_renderer, &rs) == POCKET_STATUS_OK) {
      rt_kprintf("[PocketJS] plan: fills=%u grad=%u a8=%u blit=%u sw=%u fence=%u tile=%u px=%u\n",
                 rs.gpu_fills, rs.gpu_gradients, rs.gpu_blends, rs.gpu_copies, rs.software_ops,
                 rs.fences, rs.cpu_tiles, rs.damage_pixels);
    }
  }
  if (g_ge2d != NULL) {
    pocket_aic_ge2d_profile prof = {.struct_size = sizeof(prof)};
    pocket_aic_ge2d_profile_get(g_ge2d, &prof);
    const unsigned long avg_r =
        prof.frames > 0u ? (unsigned long)(prof.render_us / prof.frames) : 0ul;
    rt_kprintf("[PocketJS] ge2d(%s,%s): rf=%lu avg_render=%luus (tot=%luus)\n",
               prof.cmdq_mode ? "CMDQ" : "NORM",
               pocket_aic_ge2d_get_policy(g_ge2d) == POCKET_AIC_GE2D_POLICY_HW ? "HW" : "SW",
               (unsigned long)prof.frames, avg_r, (unsigned long)prof.render_us);
    rt_kprintf("[PocketJS] ge2d_ops: fill=%lu a=%lu grad=%lu a8=%lu blit=%lu tile=%lu\n",
               (unsigned long)prof.fills, (unsigned long)prof.fill_alphas,
               (unsigned long)prof.gradients, (unsigned long)prof.a8_blends,
               (unsigned long)prof.blits, (unsigned long)prof.tiles);
    rt_kprintf("[PocketJS] ge2d_t: emit=%lu sync=%lu sub=%luus sync=%luus a8exp=%luus tex=%u/%uKB\n",
               (unsigned long)prof.emits, (unsigned long)prof.fences,
               (unsigned long)prof.submit_us, (unsigned long)prof.sync_us,
               (unsigned long)prof.a8_expand_us,
               (unsigned)(prof.tex_pool_used / 1024u), (unsigned)(prof.tex_pool_total / 1024u));
  }
}

static void pjs_stats(int argc, char **argv) {
  (void)argc;
  (void)argv;
  print_stats();
}
MSH_CMD_EXPORT(pjs_stats, Print PocketJS frame timing and GE2D statistics);

static void pjs_mode(int argc, char **argv) {
  if (g_ge2d == NULL || g_display == NULL) {
    rt_kprintf("[PocketJS] ge2d not initialized\n");
    return;
  }
  if (argc >= 2 && strcmp(argv[1], "sw") == 0) {
    pocket_aic_ge2d_set_policy(g_ge2d, POCKET_AIC_GE2D_POLICY_SW_ONLY);
  } else {
    pocket_aic_ge2d_set_policy(g_ge2d, POCKET_AIC_GE2D_POLICY_HW);
  }
  pocket_aic_ge2d_profile_reset(g_ge2d);
  pocket_aic_display_invalidate(g_display);
  rt_kprintf("[PocketJS] mode=%s (display invalidated)\n",
             pocket_aic_ge2d_get_policy(g_ge2d) == POCKET_AIC_GE2D_POLICY_HW ? "HW" : "SW");
}
MSH_CMD_EXPORT(pjs_mode, Switch GE2D mode: pjs_mode hw|sw);

static void pjs_repaint(int argc, char **argv) {
  (void)argc;
  (void)argv;
  if (g_ge2d != NULL)
    pocket_aic_ge2d_profile_reset(g_ge2d);
  if (g_display != NULL)
    pocket_aic_display_invalidate(g_display);
  rt_thread_mdelay(150);
  print_stats();
}
MSH_CMD_EXPORT(pjs_repaint, Force full-screen repaint and print GE2D timing);

static void pocketjs_boot_thread(void *arg) {
  (void)arg;
  rt_kprintf("[PocketJS] D125: profile=%s (%ux%u @%uHz) bundle=%uB\n",
             pocket_profile.id, (unsigned)POCKET_PROFILE_WIDTH, (unsigned)POCKET_PROFILE_HEIGHT,
             (unsigned)pocket_profile.tick_hz, (unsigned)pocketjs_app_size);

  if (pocket_aic_heap_init() != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] heap init failed\n");
    return;
  }

  pocket_modules_init();
  (void)pocket_aic_ge2d_selftest(NULL);

  const pocket_aic_display_config disp_cfg = {
      .struct_size = sizeof(disp_cfg),
      .width = POCKET_PROFILE_WIDTH,
      .height = POCKET_PROFILE_HEIGHT,
      .device_owned = true,
  };
  g_display = pocket_aic_display_create(&disp_cfg);
  if (g_display == NULL) {
    rt_kprintf("[PocketJS] display create failed\n");
    return;
  }

  uint16_t *fbs[2] = {NULL, NULL};
  size_t fb_stride = 0u;
  const uint32_t fb_count = pocket_aic_display_framebuffers(g_display, fbs, 2u, &fb_stride);
  uint32_t disp_w = 0u, disp_h = 0u;
  pocket_aic_display_size(g_display, &disp_w, &disp_h);

  const pocket_aic_ge2d_config ge_cfg = {
      .struct_size = sizeof(ge_cfg),
      .framebuffers = fbs,
      .framebuffer_count = fb_count,
      .width = disp_w,
      .height = disp_h,
      .stride_bytes = fb_stride,
      .policy = POCKET_AIC_GE2D_POLICY_HW,
  };
  g_ge2d = pocket_aic_ge2d_create(&ge_cfg);
  if (g_ge2d == NULL) {
    rt_kprintf("[PocketJS] ge2d create failed\n");
    return;
  }

  const uint32_t scale = pocket_profile.facts->display->raster_density;
  const pocket_render_aic_ge2d_config rend_cfg = {
      .struct_size = sizeof(rend_cfg),
      .scale = scale,
      .max_textures = 48u,
  };
  g_renderer = pocket_render_aic_ge2d_create(&rend_cfg, pocket_aic_ge2d_get_ops(g_ge2d));
  if (g_renderer == NULL) {
    rt_kprintf("[PocketJS] ge2d renderer create failed\n");
    return;
  }

  const uint32_t logical_w = pocket_profile.facts->display->logical[0];
  const uint32_t logical_h = pocket_profile.facts->display->logical[1];
  const pocket_aic_touch_config touch_cfg = {
      .struct_size = sizeof(touch_cfg),
      .device = AIC_D125_DEMO132_TOUCH_DEVICE,
      .scale = scale,
      .logical_width = logical_w,
      .logical_height = logical_h,
  };
  g_touch = pocket_aic_touch_create(&touch_cfg);
  if (g_touch == NULL)
    rt_kprintf("[PocketJS] touch init failed (continuing without touch)\n");

  const pocket_aic_guest_config guest_cfg = {
      .struct_size = sizeof(guest_cfg),
      .heap_limit = GUEST_HEAP_BYTES,
      .stack_limit = GUEST_STACK_BYTES,
      .engine_abi = POCKET_QUICKJS_ENGINE_ABI_EMBEDDED_QUICKJS_NG_0_16_2,
  };
  g_guest = pocket_aic_guest_create(&guest_cfg);
  if (g_guest == NULL) {
    rt_kprintf("[PocketJS] guest create failed\n");
    return;
  }
  if (pocket_modules_has_on_guest_ready()) {
    pocket_modules_on_guest_ready(NULL, pocket_aic_guest_context(g_guest));
  }

  pocket_runtime_config rt_cfg = {
      .struct_size = sizeof(rt_cfg),
      .host_abi = pocket_profile.host_abi,
      .tick_hz = pocket_profile.tick_hz,
      .heap_limit = RUNTIME_HEAP_BYTES,
      .frame_buffer_budget = (size_t)POCKET_PROFILE_WIDTH * POCKET_PROFILE_HEIGHT * 2u * 2u,
      .profile = pocket_profile.facts,
  };
  memcpy(rt_cfg.profile_hash, pocket_profile.profile_hash, sizeof(rt_cfg.profile_hash));

  g_runtime = pocket_runtime_create(&rt_cfg);
  if (g_runtime == NULL) {
    rt_kprintf("[PocketJS] runtime create failed\n");
    return;
  }

  g_package = (pocket_aic_package){
      .data = pocketjs_app_data,
      .size = (size_t)pocketjs_app_size,
  };
  int32_t st = pocket_runtime_set_package_source(g_runtime, pocket_aic_package_vtable(), &g_package);
  if (st != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] set_package_source failed: %d\n", (int)st);
    return;
  }
  st = pocket_runtime_set_guest(g_runtime, pocket_aic_guest_vtable(), g_guest);
  if (st != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] set_guest failed: %d\n", (int)st);
    return;
  }
  const pocket_renderer_id rid =
      pocket_runtime_add_renderer(g_runtime, pocket_render_aic_ge2d_vtable(), g_renderer);
  if (rid == POCKET_RENDERER_INVALID) {
    rt_kprintf("[PocketJS] add_renderer(ge2d) failed\n");
    return;
  }
  st = pocket_runtime_add_display(g_runtime, pocket_aic_display_vtable(), g_display, rid);
  if (st != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] add_display failed: %d\n", (int)st);
    return;
  }
  if (g_touch != NULL) {
    st = pocket_runtime_add_input_source(g_runtime, pocket_aic_touch_vtable(), g_touch);
    if (st != POCKET_STATUS_OK) {
      rt_kprintf("[PocketJS] add_input_source(touch) failed: %d\n", (int)st);
      return;
    }
  }
  for (size_t i = 0u; i < g_extra_input_count; ++i) {
    st = pocket_runtime_add_input_source(g_runtime, g_extra_inputs[i].vtable,
                                         g_extra_inputs[i].context);
    if (st != POCKET_STATUS_OK) {
      rt_kprintf("[PocketJS] add_input_source(extra %u) failed: %d\n", (unsigned)i, (int)st);
      return;
    }
  }

  const uint64_t t0 = pocket_aic_now_us();
  st = pocket_runtime_boot_deferred(g_runtime);
  const uint64_t boot_us = pocket_aic_now_us() - t0;
  if (st != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] boot_deferred failed: %d (guest: %s)\n", (int)st,
               pocket_aic_guest_error(g_guest));
    return;
  }
  if (pocket_modules_has_before_present()) {
    st = pocket_modules_before_present(NULL, g_runtime);
    if (st != POCKET_STATUS_OK) {
      rt_kprintf("[PocketJS] before_present failed: %d\n", (int)st);
      return;
    }
  }

  const uint64_t t1 = pocket_aic_now_us();
  st = pocket_runtime_present(g_runtime);
  const uint64_t pres_submit_us = pocket_aic_now_us() - t1;
  if (st == POCKET_STATUS_OK)
    st = pocket_runtime_complete_presentation(g_runtime);
  const uint64_t pres_total_us = pocket_aic_now_us() - t1;
  if (st != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] first present failed: %d\n", (int)st);
    return;
  }
  rt_kprintf("[PocketJS] boot OK: js=%luus first_present=%luus (submit=%luus)\n",
             (unsigned long)boot_us, (unsigned long)pres_total_us, (unsigned long)pres_submit_us);
  print_stats();

  pocket_aic_runner_config run_cfg;
  pocket_aic_runner_config_defaults(&run_cfg);
  run_cfg.stack_bytes = RUNNER_STACK_BYTES;
  run_cfg.priority = 21u;
  run_cfg.before_tick = on_before_tick;
  run_cfg.before_present = pocket_modules_has_before_present() ? on_before_present : NULL;
  run_cfg.after_tick = on_after_tick;
  st = pocket_aic_runner_start(g_runtime, &run_cfg, &g_runner);
  if (st != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] runner_start failed: %d\n", (int)st);
    return;
  }
}

int main(void) {
  aic_d125_demo132_bsp_init();
  rt_thread_t tid = rt_thread_create("pjs_boot", pocketjs_boot_thread, RT_NULL,
                                     BOOT_STACK_BYTES, 22, 10);
  if (tid != RT_NULL)
    rt_thread_startup(tid);
  return 0;
}

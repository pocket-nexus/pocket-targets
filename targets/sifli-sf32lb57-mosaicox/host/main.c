/* SPDX-License-Identifier: MIT */
/* Composable SiFli SF32LB57 MosaicoX PocketJS host entry: brings up the
 * TCA9555 power rails, PSRAM2 double-buffered 480x480 CO5300 AMOLED with EPIC
 * hardware rendering, CST9220 touch, KEY1, and QuickJS-NG guest, dispatching
 * lifecycle hooks to composed `PocketNativeModule`s. */
#include <rtdevice.h>
#include <rtthread.h>
#include <string.h>

#include "bf0_hal.h"
#include "board.h"
#include "mem_section.h"
#include "mosaico.h"
#include "pocket/sifli.h"
#include "pocket_modules_gen.h"
#include "pocket_profile.h"
#include "pocket_spec.h"
#include "sifli_mosaicox_host.h"

#define SIDE 480u
#define GUEST_HEAP (2600u * 1024u)
#define MAX_EXTRA_INPUTS 4u

extern const uint8_t pocketjs_app_data[];
extern const uint32_t pocketjs_app_size;
/* The application's images in EPIC's formats, baked by the SiFli kit. */
extern const uint8_t pocketjs_epic_data[];
extern const uint32_t pocketjs_epic_size;

L2_NON_RET_BSS_SECT_BEGIN(frambuf)
L2_NON_RET_BSS_SECT(frambuf, ALIGN(64) static uint16_t pixels[2][SIDE * SIDE]);
L2_NON_RET_BSS_SECT_END
static uint16_t *const fb[] = {pixels[0], pixels[1]};

static pocket_runtime *g_runtime;
static pocket_sifli_display *g_display;
static pocket_sifli_epic *g_epic;
static pocket_sifli_guest *g_guest;
static uint32_t g_cpu_mhz;

static struct {
  const pocket_input_source_v1 *vtable;
  void *context;
} g_extra_inputs[MAX_EXTRA_INPUTS];
static size_t g_extra_input_count;

pocket_runtime *sifli_mosaicox_runtime(void) { return g_runtime; }
pocket_sifli_display *sifli_mosaicox_display(void) { return g_display; }
pocket_sifli_epic *sifli_mosaicox_epic(void) { return g_epic; }
pocket_sifli_guest *sifli_mosaicox_guest(void) { return g_guest; }
uint32_t sifli_mosaicox_cpu_mhz(void) { return g_cpu_mhz; }

bool sifli_mosaicox_register_input(const pocket_input_source_v1 *vtable,
                                   void *context) {
  if (!vtable || g_extra_input_count >= MAX_EXTRA_INPUTS)
    return false;
  g_extra_inputs[g_extra_input_count].vtable = vtable;
  g_extra_inputs[g_extra_input_count].context = context;
  g_extra_input_count++;
  return true;
}

#define CHECK(call)                                                                                \
  do {                                                                                             \
    int status = (call);                                                                           \
    if (status != POCKET_STATUS_OK) {                                                              \
      rt_kprintf("[mosaicox] L%d status=%d guest=%s\n", __LINE__, status,                          \
                 g_guest ? pocket_sifli_guest_error(g_guest) : "-");                               \
      return -1;                                                                                   \
    }                                                                                              \
  } while (0)

#define REQUIRE(expr)                                                                              \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      rt_kprintf("[mosaicox] L%d failed\n", __LINE__);                                             \
      return -1;                                                                                   \
    }                                                                                              \
  } while (0)

int main(void) {
  HAL_DBG_DWT_Init();
  g_cpu_mhz = HAL_RCC_GetHCLKFreq(CORE_ID_HCPU) / 1000000u;
  rt_uint8_t priority = RT_THREAD_PRIORITY_MAX - 4;
  rt_thread_control(rt_thread_self(), RT_THREAD_CTRL_CHANGE_PRIORITY, &priority);
  rt_kprintf("[mosaicox] start %u MHz, package=%u\n", (unsigned)g_cpu_mhz,
             (unsigned)pocketjs_app_size);

  REQUIRE(mosaico_power_on());
  CHECK(pocket_sifli_heap_init());
  pocket_modules_init();

  pocket_sifli_epic_config ec = {
      .struct_size = sizeof(ec),
      .framebuffers = fb,
      .framebuffer_count = 2,
      .width = SIDE,
      .height = SIDE,
  };
  CHECK(pocket_sifli_epic_create(&ec, &g_epic));

  pocket_epic_config rc = {
      .struct_size = sizeof(rc),
      .scale = 1,
      .native_textures = pocketjs_epic_data,
      .native_texture_bytes = pocketjs_epic_size,
      .max_textures = POCKETJS_EPIC_MAX_TEXTURES,
  };
  pocket_render_sifli_epic *renderer =
      pocket_render_sifli_epic_create(&rc, pocket_sifli_epic_ops(g_epic));
  REQUIRE(renderer);

  pocket_sifli_display_config dc = {
      .struct_size = sizeof(dc),
      .device = "lcd",
      .framebuffers = fb,
      .framebuffer_count = 2,
      .width = SIDE,
      .height = SIDE,
      .brightness = 80,
      .wait_timeout_ms = 1000,
      .panel_memory = true,
      .epic = g_epic,
  };
  g_display = pocket_sifli_display_create(&dc);
  REQUIRE(g_display);

  pocket_sifli_touch_config tc = {
      .struct_size = sizeof(tc),
      .device = "touch",
      .scale = 1,
      .logical_width = SIDE,
      .logical_height = SIDE,
  };
  pocket_sifli_touch *touch = pocket_sifli_touch_create(&tc);
  mosaico_rotate_panel();

  const pocket_sifli_key key = {
      .pin = BSP_KEY1_PIN,
      .buttons = POCKET_BTN_CROSS,
      .active_high = true,
  };
  rt_pin_mode(key.pin, PIN_MODE_INPUT);
  pocket_sifli_keys_config kc = {
      .struct_size = sizeof(kc),
      .keys = &key,
      .key_count = 1,
      .debounce_ms = 20,
  };
  pocket_sifli_keys *keys = pocket_sifli_keys_create(&kc);

  pocket_sifli_guest_config gc = {
      .struct_size = sizeof(gc),
      .heap_limit = GUEST_HEAP,
      .stack_limit = 110 * 1024,
  };
  g_guest = pocket_sifli_guest_create(&gc);
  REQUIRE(g_guest);

  if (pocket_modules_has_on_guest_ready()) {
    pocket_modules_on_guest_ready(NULL, pocket_sifli_guest_context(g_guest));
  }

  pocket_runtime_config conf = {
      .struct_size = sizeof(conf),
      .host_abi = pocket_profile.host_abi,
      .tick_hz = pocket_profile.tick_hz,
      .heap_limit = GUEST_HEAP,
      .frame_buffer_budget = sizeof(pixels),
      .profile = pocket_profile.facts,
  };
  memcpy(conf.profile_hash, pocket_profile.profile_hash, sizeof(conf.profile_hash));
  g_runtime = pocket_runtime_create(&conf);
  REQUIRE(g_runtime);

  pocket_sifli_package pkg = {pocketjs_app_data, pocketjs_app_size};
  pocket_renderer_id rid =
      pocket_runtime_add_renderer(g_runtime, pocket_render_sifli_epic_vtable(), renderer);
  REQUIRE(rid != POCKET_RENDERER_INVALID);
  CHECK(pocket_runtime_add_display(g_runtime, pocket_sifli_display_vtable(), g_display, rid));
  CHECK(pocket_runtime_set_package_source(g_runtime, pocket_sifli_package_vtable(), &pkg));
  CHECK(pocket_runtime_set_guest(g_runtime, pocket_sifli_guest_vtable(), g_guest));
  if (touch)
    CHECK(pocket_runtime_add_input_source(g_runtime, pocket_sifli_touch_vtable(), touch));
  if (keys)
    CHECK(pocket_runtime_add_input_source(g_runtime, pocket_sifli_keys_vtable(), keys));
  for (size_t i = 0; i < g_extra_input_count; i++) {
    CHECK(pocket_runtime_add_input_source(g_runtime, g_extra_inputs[i].vtable,
                                          g_extra_inputs[i].context));
  }

  CHECK(pocket_runtime_boot_deferred(g_runtime));
  if (pocket_modules_has_before_present()) {
    CHECK(pocket_modules_before_present(NULL, g_runtime));
  }
  CHECK(pocket_runtime_present(g_runtime));

  uint64_t count = 0;
  CHECK(pocket_runtime_complete_presentation(g_runtime));
  (void)pocket_sifli_display_readback(g_display, &count);
  rt_kprintf("[mosaicox] ready lcd=%u touch=%d keys=%d\n", (unsigned)count, !!touch, !!keys);

  const rt_tick_t period =
      pocket_profile.tick_hz ? (RT_TICK_PER_SECOND / pocket_profile.tick_hz) : 16;
  const bool has_before_present = pocket_modules_has_before_present();
  for (;;) {
    rt_tick_t frame_start = rt_tick_get();
    pocket_modules_before_frame(NULL);
    int32_t status;
    if (has_before_present) {
      status = pocket_runtime_advance(g_runtime);
      if (status == POCKET_STATUS_OK)
        status = pocket_modules_before_present(NULL, g_runtime);
      if (status == POCKET_STATUS_OK)
        status = pocket_runtime_present(g_runtime);
    } else {
      status = pocket_runtime_tick(g_runtime);
    }
    pocket_modules_after_frame(NULL, status);
    if (status != POCKET_STATUS_OK) {
      rt_kprintf("[mosaicox] frame error status=%d guest=%s\n", (int)status,
                 pocket_sifli_guest_error(g_guest));
    }
    rt_tick_t elapsed = rt_tick_get() - frame_start;
    if (elapsed < period) {
      rt_thread_delay(period - elapsed);
    } else {
      rt_thread_mdelay(1);
    }
  }
}

/* SPDX-License-Identifier: MIT */
/* PocketJS host of the SF32LB57 E0470A03 e-paper board: the software
 * rasterizer in Gray8Class, FT5446 touch, KEY1 and the QuickJS-NG guest. */
#include <rtdevice.h>
#include <rtthread.h>
#include <string.h>

#include "bf0_hal.h"
#include "board.h"
#include "mem_section.h"
#include "pocket/sifli.h"
#include "pocket_modules_gen.h"
#include "pocket_profile.h"
#include "pocket_spec.h"
#include "sifli_epd_host.h"
#ifdef EPD_PROFILE
#include "epd_blit.h"
#include "epd_panel.h"
#endif

#define GUEST_HEAP (4u * 1024u * 1024u)
#define GUEST_STACK (110u * 1024u)
#define MAX_EXTRA_INPUTS 4u
/* Physical pixels per logical pixel. */
#define SCALE 2u
/* Frames in a row that run without being drawn when drawing falls behind. */
#define MAX_SKIPPED 4u
#define MAX_LAG_US 500000u

extern const uint8_t pocketjs_app_data[];
extern const uint32_t pocketjs_app_size;

static pocket_runtime *runtime;
static pocket_sifli_guest *guest;

static struct {
  const pocket_input_source_v1 *vtable;
  void *context;
} extra_inputs[MAX_EXTRA_INPUTS];
static size_t extra_input_count;

pocket_runtime *sifli_epd_runtime(void) { return runtime; }
pocket_sifli_guest *sifli_epd_guest(void) { return guest; }

bool sifli_epd_register_input(const pocket_input_source_v1 *vtable, void *context) {
  if (vtable == NULL || extra_input_count >= MAX_EXTRA_INPUTS)
    return false;
  extra_inputs[extra_input_count].vtable = vtable;
  extra_inputs[extra_input_count].context = context;
  ++extra_input_count;
  return true;
}

#define CHECK(call)                                                                                \
  do {                                                                                             \
    const int status = (call);                                                                     \
    if (status != POCKET_STATUS_OK) {                                                              \
      rt_kprintf("[epd] L%d status=%d guest=%s\n", __LINE__, status,                               \
                 guest != NULL ? pocket_sifli_guest_error(guest) : "-");                           \
      return -1;                                                                                   \
    }                                                                                              \
  } while (0)

#define REQUIRE(expr)                                                                              \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      rt_kprintf("[epd] L%d failed\n", __LINE__);                                                  \
      return -1;                                                                                   \
    }                                                                                              \
  } while (0)

/* Glyphs and images are drawn from the package. PSRAM reads three times as fast
 * as flash; a larger package stays in flash. */
L2_NON_RET_BSS_SECT(package, ALIGN(32) static uint8_t package_copy[4u << 20]);

/* Microseconds from the RT-Thread tick, widened across its wraps. */
static uint64_t now_us(void) {
  static rt_tick_t last;
  static uint64_t ticks;
  const rt_tick_t tick = rt_tick_get();
  ticks += (rt_tick_t)(tick - last);
  last = tick;
  return ticks * 1000000u / RT_TICK_PER_SECOND;
}

#ifdef EPD_PROFILE
/* One line per second while frames are drawn: where the time of the thread
 * went, in microseconds. `draw` is the present without the conversion and the
 * streaming core; the thread that retires runs above this one, inside any of
 * them. */
static struct {
  uint32_t since, frames, drawn;
  uint32_t advance, present, after;
  epd_display_stats display;
  epd_panel_stats panel;
  epd_blit_stats blit;
} profile;

static void profile_frame(uint32_t advance, uint32_t present, uint32_t after, bool drawn) {
  const uint32_t per_us = HAL_RCC_GetHCLKFreq(CORE_ID_HCPU) / 1000000u;
  const uint32_t now = HAL_DBG_DWT_GetCycles();
  ++profile.frames;
  profile.drawn += drawn;
  profile.advance += advance;
  profile.present += present;
  profile.after += after;
  if (now - profile.since < per_us * 1000000u)
    return;
  epd_display_stats display;
  epd_panel_stats panel;
  epd_blit_stats blit;
  epd_display_stats_get(&display);
  epd_panel_stats_get(&panel);
  epd_blit_stats_get(&blit);
  const uint32_t tone = display.tone_cycles - profile.display.tone_cycles;
  const uint32_t write = display.write_cycles - profile.display.write_cycles;
  const uint32_t move = display.move_cycles - profile.display.move_cycles;
  const uint32_t blocks = display.blocks - profile.display.blocks;
  /* The page goes to the streaming core after all strips have been drawn. */
  const uint32_t converted = tone + move;
  const uint32_t draw = profile.present > converted ? profile.present - converted : 0u;
  const uint32_t remaining = profile.after > write ? profile.after - write : 0u;
  if (blocks != 0u || display.moved != profile.display.moved) {
    /* The console holds 127 characters of a line. */
    rt_kprintf("[epd] frames=%u drawn=%u advance=%u present=%u draw=%u tone=%u write=%u move=%u "
               "after=%u\n",
               (unsigned)profile.frames, (unsigned)profile.drawn,
               (unsigned)(profile.advance / per_us), (unsigned)(profile.present / per_us),
               (unsigned)(draw / per_us),
               (unsigned)(tone / per_us), (unsigned)(write / per_us), (unsigned)(move / per_us),
               (unsigned)(remaining / per_us));
    rt_kprintf("[epd] blocks=%u moved=%u strips=%u retire=%u retire_max=%u isr_max=%u "
               "overflows=%u\n",
               (unsigned)blocks, (unsigned)(display.moved - profile.display.moved),
               (unsigned)(display.flushes - profile.display.flushes),
               (unsigned)((panel.retire_cycles - profile.panel.retire_cycles) / per_us),
               (unsigned)(panel.retire_cycles_max / per_us),
               (unsigned)(panel.interrupt_cycles_max / per_us),
               (unsigned)(panel.overflows - profile.panel.overflows));
    /* `blit` is the part of `draw` that waited for the 2D engine. */
    rt_kprintf("[epd] blit=%u drawn=%u declined=%u jobs=%u pixels=%u tables=%u cleans=%u "
               "faults=%u\n",
               (unsigned)((blit.cycles - profile.blit.cycles) / per_us),
               (unsigned)(blit.drawn - profile.blit.drawn),
               (unsigned)(blit.declined - profile.blit.declined),
               (unsigned)(blit.jobs - profile.blit.jobs),
               (unsigned)(blit.pixels - profile.blit.pixels),
               (unsigned)(blit.tables - profile.blit.tables),
               (unsigned)(blit.cleans - profile.blit.cleans), (unsigned)blit.faults);
  }
  profile.since = now;
  profile.frames = profile.drawn = 0;
  profile.advance = profile.present = profile.after = 0;
  profile.display = display;
  profile.panel = panel;
  profile.blit = blit;
}
#endif

/* Present the frame, or drop it: a module may ask for that, and the panel
 * takes no pixels while it clears itself. The next present draws it. */
static int32_t present(bool wanted, uint32_t *after) {
  *after = 0;
  if (!wanted || !epd_display_ready() ||
      (pocket_modules_has_before_present() && pocket_modules_before_present(NULL, runtime) != 0))
    return pocket_runtime_skip_presentation(runtime);
  const int32_t status = pocket_runtime_present(runtime);
  const uint32_t presented = HAL_DBG_DWT_GetCycles();
  epd_display_presented();
  *after = HAL_DBG_DWT_GetCycles() - presented;
  return status;
}

static int run(void) {
  pocket_runtime_timing timing = {.struct_size = sizeof(timing)};
  CHECK(pocket_runtime_get_timing(runtime, &timing));
  pocket_tick_schedule *const schedule =
      pocket_tick_schedule_create(timing.cadence_hz, now_us(), MAX_LAG_US);
  REQUIRE(schedule != NULL);
  unsigned skipped = 0;
  for (;;) {
    uint64_t deadline = 0;
    CHECK(pocket_tick_schedule_deadline(schedule, &deadline));
    const uint64_t now = now_us();
    if (now < deadline) {
      rt_thread_mdelay((rt_int32_t)((deadline - now + 999u) / 1000u));
      continue;
    }
    pocket_tick_timing slot = {.struct_size = sizeof(slot)};
    uint32_t due = 0;
    CHECK(pocket_tick_schedule_poll(schedule, now, &slot, &due));
    if (due == 0u)
      continue;
    pocket_modules_before_frame(NULL);
    const uint32_t started = HAL_DBG_DWT_GetCycles();
    int32_t status = pocket_runtime_advance(runtime);
    const uint32_t advanced = HAL_DBG_DWT_GetCycles();
    uint32_t after = 0;
    bool behind = true;
    if (status == POCKET_STATUS_OK) {
      CHECK(pocket_tick_schedule_deadline(schedule, &deadline));
      behind = now_us() >= deadline && skipped < MAX_SKIPPED;
      skipped = behind ? skipped + 1u : 0u;
      status = present(!behind, &after);
    }
#ifdef EPD_PROFILE
    profile_frame(advanced - started, HAL_DBG_DWT_GetCycles() - advanced - after, after, !behind);
#else
    (void)started;
    (void)advanced;
#endif
    pocket_modules_after_frame(NULL, status);
    if (status != POCKET_STATUS_OK)
      rt_kprintf("[epd] frame status=%d guest=%s\n", (int)status, pocket_sifli_guest_error(guest));
  }
}

/* The engines run from PSRAM: see psram_code.lds. */
static void copy_code(void) {
  extern const uint8_t __psram_code_start__[], __psram_code_end__[], __psram_code_load__[];
  extern uint32_t __psram_code_space__[];
  const size_t size = (size_t)(__psram_code_end__ - __psram_code_start__);
  memcpy(__psram_code_space__, __psram_code_load__, size);
  SCB_CleanDCache_by_Addr(__psram_code_space__, (int32_t)size);
  SCB_InvalidateICache();
}

int main(void) {
  copy_code();
  HAL_DBG_DWT_Init();
  rt_uint8_t priority = RT_THREAD_PRIORITY_MAX - 4;
  rt_thread_control(rt_thread_self(), RT_THREAD_CTRL_CHANGE_PRIORITY, &priority);

  /* The panel clears itself while the application starts. */
  REQUIRE(epd_display_init());
  CHECK(pocket_sifli_heap_init());
  pocket_modules_init();

  const pocket_sifli_touch_config touch_config = {
      .struct_size = sizeof(touch_config),
      .device = "touch",
      .scale = SCALE,
      .logical_width = EPD_DISPLAY_WIDTH / SCALE,
      .logical_height = EPD_DISPLAY_HEIGHT / SCALE,
  };
  pocket_sifli_touch *const touch = pocket_sifli_touch_create(&touch_config);

  const pocket_sifli_key key = {
      .pin = BSP_KEY1_PIN, .buttons = POCKET_BTN_CROSS, .active_high = true};
  rt_pin_mode(key.pin, PIN_MODE_INPUT);
  const pocket_sifli_keys_config keys_config = {
      .struct_size = sizeof(keys_config), .keys = &key, .key_count = 1, .debounce_ms = 20};
  pocket_sifli_keys *const keys = pocket_sifli_keys_create(&keys_config);

  const pocket_sifli_guest_config guest_config = {
      .struct_size = sizeof(guest_config), .heap_limit = GUEST_HEAP, .stack_limit = GUEST_STACK};
  guest = pocket_sifli_guest_create(&guest_config);
  REQUIRE(guest != NULL);
  if (pocket_modules_has_on_guest_ready())
    pocket_modules_on_guest_ready(NULL, pocket_sifli_guest_context(guest));

  pocket_runtime_config config = {
      .struct_size = sizeof(config),
      .host_abi = pocket_profile.host_abi,
      .tick_hz = pocket_profile.tick_hz,
      .heap_limit = GUEST_HEAP,
      .frame_buffer_budget = EPD_DISPLAY_STRIP_BYTES,
      .profile = pocket_profile.facts,
  };
  memcpy(config.profile_hash, pocket_profile.profile_hash, sizeof(config.profile_hash));
  runtime = pocket_runtime_create(&config);
  REQUIRE(runtime != NULL);

  static pocket_sifli_package package;
  package = (pocket_sifli_package){pocketjs_app_data, pocketjs_app_size};
  if (package.size <= sizeof(package_copy)) {
    memcpy(package_copy, package.data, package.size);
    package.data = package_copy;
  }
  CHECK(pocket_runtime_add_display(runtime, epd_display_vtable(), NULL,
                                   POCKET_RENDERER_SOFTWARE));
  CHECK(pocket_runtime_set_package_source(runtime, pocket_sifli_package_vtable(), &package));
  CHECK(pocket_runtime_set_guest(runtime, pocket_sifli_guest_vtable(), guest));
  if (touch != NULL)
    CHECK(pocket_runtime_add_input_source(runtime, pocket_sifli_touch_vtable(), touch));
  if (keys != NULL)
    CHECK(pocket_runtime_add_input_source(runtime, pocket_sifli_keys_vtable(), keys));
  for (size_t i = 0; i < extra_input_count; ++i)
    CHECK(pocket_runtime_add_input_source(runtime, extra_inputs[i].vtable,
                                          extra_inputs[i].context));

  CHECK(pocket_runtime_boot_deferred(runtime));
  while (!epd_display_ready())
    rt_thread_mdelay(5);
  if (!pocket_modules_has_before_present() ||
      pocket_modules_before_present(NULL, runtime) == 0) {
    CHECK(pocket_runtime_present(runtime));
    epd_display_presented();
  }
  rt_kprintf("[epd] ready touch=%d keys=%d\n", touch != NULL, keys != NULL);
  return run();
}

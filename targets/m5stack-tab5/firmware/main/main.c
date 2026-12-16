/* Generic PocketJS Board Runtime for M5Stack Tab5 (ESP32-P4).
 *
 * Drives the 720x1280 MIPI-DSI panel turned 90 degrees CCW into landscape
 * (1280x720 physical / 640x360 @ 2x logical) using two ESP32-P4 PPA renderers
 * (one per core) and the GT911 5-point touch controller.
 *
 * Reads the compiled `.pkb` application in place from the `pocket_app` XIP
 * flash partition (`PKBS` 64-byte slot header + `.pkb`), so business apps
 * repack and flash via `pocket pack +m5stack-tab5 --deploy` with zero ESP-IDF
 * or Rust recompilation. */

#include <assert.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "bsp/display.h"
#include "bsp/m5stack_tab5.h"
#include "bsp/touch.h"
#include "esp_async_memcpy.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pocket/display_esp_dpi.h"
#include "pocket/guest_idf.h"
#include "pocket/package_source.h"
#include "pocket/runner.h"
#include "pocket_app_slot.h"
#include "pocket_profile.h"
#include "pocketjs/esp32p4_ppa_lanes.h"
#include "pocketjs/esp32p4_ppa_status.h"

static const char *TAG = "pocket_tab5";

#define TAB5_APP_PARTITION_NAME "pocket_app"
#define TAB5_APP_PARTITION_SUBTYPE ((esp_partition_subtype_t)0x40)
#define TAB5_STRIP_BYTES (128U * 1024U)
#define TAB5_INTERNAL_RESERVE (48U * 1024U)
#define TAB5_MOVE_BACKLOG 8U
#define TAB5_MAX_CONTACTS 5U
#define TAB5_GUEST_HEAP (24U * 1024U * 1024U)
#define TAB5_TEXTURE_BUDGET (2U * 1024U * 1024U)
#define TAB5_GUEST_STACK (192U * 1024U)
#define TAB5_GUEST_STACK_LIMIT (144U * 1024U)

typedef struct {
  esp_lcd_touch_handle_t touch;
  uint16_t *framebuffer;
  pocket_display_esp_dpi *display;
  pocketjs_esp32p4_ppa_t *devices[2];
  pocket_render_esp_ppa *renderers[2];
  pocketjs_esp32p4_ppa_lanes_t *lanes;
  pocket_runtime *runtime;
  pocket_guest_idf *guest;
  pocket_runner_t *runner;
  pocket_memory_package package;
  esp_partition_mmap_handle_t mmap_handle;
  bool app_mounted;
  bool turned;
  uint32_t picture_width;
  uint32_t picture_height;
  uint32_t origin_x;
  uint32_t origin_y;
  float unit;
  uint32_t quantum;
  uint32_t contacts[TAB5_MAX_CONTACTS];
  uint32_t contact_count;
  uint16_t tracked_x[TAB5_MAX_CONTACTS];
  uint16_t tracked_y[TAB5_MAX_CONTACTS];
  uint8_t tracked_id[TAB5_MAX_CONTACTS];
  uint8_t tracked_count;
} tab5_board_t;

static uint32_t screen_width(const tab5_board_t *board) {
  return board->turned ? BSP_LCD_V_RES : BSP_LCD_H_RES;
}

static uint32_t screen_height(const tab5_board_t *board) {
  return board->turned ? BSP_LCD_H_RES : BSP_LCD_V_RES;
}

/* Nearest-neighbor contact ID tracker when the touch driver reports no track IDs. */
static void track_points(tab5_board_t *board, esp_lcd_touch_point_data_t *points,
                         uint8_t count) {
  bool point_done[TAB5_MAX_CONTACTS] = {false};
  bool track_used[TAB5_MAX_CONTACTS] = {false};
  uint8_t ids[TAB5_MAX_CONTACTS] = {0};

  for (;;) {
    int64_t best = INT64_MAX;
    int point = -1;
    int track = -1;
    for (uint8_t i = 0; i < count; ++i) {
      if (point_done[i])
        continue;
      for (uint8_t t = 0; t < board->tracked_count; ++t) {
        if (track_used[t])
          continue;
        const int64_t dx = (int64_t)points[i].x - board->tracked_x[t];
        const int64_t dy = (int64_t)points[i].y - board->tracked_y[t];
        const int64_t dist = dx * dx + dy * dy;
        if (dist < best) {
          best = dist;
          point = i;
          track = t;
        }
      }
    }
    if (point < 0)
      break;
    point_done[point] = true;
    track_used[track] = true;
    ids[point] = board->tracked_id[track];
  }

  for (uint8_t i = 0; i < count; ++i) {
    if (point_done[i])
      continue;
    for (uint8_t id = 0; id < TAB5_MAX_CONTACTS; ++id) {
      bool taken = false;
      for (uint8_t other = 0; other < count; ++other)
        taken = taken || (point_done[other] && ids[other] == id);
      if (!taken) {
        ids[i] = id;
        point_done[i] = true;
        break;
      }
    }
  }

  for (uint8_t i = 0; i < count; ++i) {
    points[i].track_id = ids[i];
    board->tracked_x[i] = points[i].x;
    board->tracked_y[i] = points[i].y;
    board->tracked_id[i] = ids[i];
  }
  board->tracked_count = count;
}

static uint32_t input_classes(void *context) {
  (void)context;
  return POCKET_INPUT_CLASS_CONTACT;
}

static int32_t input_poll(void *context, pocket_input_frame_builder *builder) {
  tab5_board_t *board = context;
  if (!board || !builder || builder->struct_size < sizeof(*builder) ||
      !builder->append)
    return POCKET_STATUS_INVALID;

  esp_lcd_touch_point_data_t points[TAB5_MAX_CONTACTS];
  uint8_t count = 0;
  const bool ok = esp_lcd_touch_read_data(board->touch) == ESP_OK &&
                  esp_lcd_touch_get_data(board->touch, points, &count,
                                         TAB5_MAX_CONTACTS) == ESP_OK;

  pocket_contact contacts[TAB5_MAX_CONTACTS];
  pocket_cancelled_contact cancelled[TAB5_MAX_CONTACTS];
  size_t contact_count = 0;
  size_t cancelled_count = 0;

  if (!ok) {
    for (uint32_t i = 0; i < board->contact_count; ++i) {
      cancelled[cancelled_count++] = (pocket_cancelled_contact){
          .struct_size = sizeof(pocket_cancelled_contact),
          .surface = POCKET_DISPLAY_ROLE_PRIMARY,
          .id = board->contacts[i],
      };
    }
    count = 0;
  }

  if (board->touch->get_track_id == NULL)
    track_points(board, points, count);

  for (uint8_t i = 0; i < count; ++i) {
    const int32_t sx =
        board->turned ? (int32_t)BSP_LCD_V_RES - 1 - points[i].y : points[i].x;
    const int32_t sy = board->turned ? points[i].x : points[i].y;
    const int32_t x = sx - (int32_t)board->origin_x;
    const int32_t y = sy - (int32_t)board->origin_y;
    if (x < 0 || y < 0 || x >= (int32_t)board->picture_width ||
        y >= (int32_t)board->picture_height)
      continue;
    contacts[contact_count++] = (pocket_contact){
        .struct_size = sizeof(pocket_contact),
        .surface = POCKET_DISPLAY_ROLE_PRIMARY,
        .id = points[i].track_id,
        .x = (float)x / board->unit,
        .y = (float)y / board->unit,
    };
  }

  const pocket_input_frame frame = {
      .struct_size = sizeof(frame),
      .buttons = 0U,
      .contacts = contact_count ? contacts : NULL,
      .contact_count = contact_count,
      .cancelled = cancelled_count ? cancelled : NULL,
      .cancelled_count = cancelled_count,
  };
  const int32_t status = builder->append(builder->context, &frame);
  if (status == POCKET_STATUS_OK) {
    board->contact_count = contact_count;
    for (size_t i = 0; i < contact_count; ++i)
      board->contacts[i] = contacts[i].id;
  }
  return status;
}

static const pocket_input_source_v1 INPUT = {
    .struct_size = sizeof(INPUT),
    .classes = input_classes,
    .poll = input_poll,
};

static void interrupt_guest(void *context) {
  tab5_board_t *board = context;
  if (board && board->guest)
    pocket_guest_idf_interrupt(board->guest);
}

/* Fill framebuffer with a calm diagnostic color when no valid app is present. */
static void paint_status_screen(uint16_t *fb, uint16_t rgb565) {
  const size_t pixels = (size_t)BSP_LCD_H_RES * BSP_LCD_V_RES;
  for (size_t i = 0; i < pixels; ++i)
    fb[i] = rgb565;
  esp_cache_msync(fb, pixels * sizeof(uint16_t), ESP_CACHE_MSYNC_FLAG_DIR_C2M);
}

static void start_panel(tab5_board_t *board) {
  const bsp_display_config_t display_config = {
      .dsi_bus =
          {
              .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
              .lane_bit_rate_mbps = BSP_LCD_MIPI_DSI_LANE_BITRATE_MBPS,
          },
  };
  bsp_lcd_handles_t lcd;
  ESP_ERROR_CHECK(bsp_display_new_with_handles(&display_config, &lcd));
  void *framebuffer = NULL;
  ESP_ERROR_CHECK(
      esp_lcd_dpi_panel_get_frame_buffer(lcd.panel, 1, &framebuffer));
  board->framebuffer = framebuffer;
  paint_status_screen(board->framebuffer, 0x0000U);
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(lcd.panel, true));
  ESP_ERROR_CHECK(bsp_display_backlight_on());
  ESP_ERROR_CHECK(bsp_touch_new(NULL, &board->touch));
}

static bool mount_app_partition(tab5_board_t *board) {
  const esp_partition_t *part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, TAB5_APP_PARTITION_SUBTYPE,
      TAB5_APP_PARTITION_NAME);
  if (!part) {
    ESP_LOGE(TAG, "partition '%s' (type=data, subtype=0x%02x) not found",
             TAB5_APP_PARTITION_NAME, (unsigned)TAB5_APP_PARTITION_SUBTYPE);
    return false;
  }

  const void *mapped = NULL;
  const esp_err_t err = esp_partition_mmap(
      part, 0, part->size, ESP_PARTITION_MMAP_DATA, &mapped, &board->mmap_handle);
  if (err != ESP_OK || !mapped) {
    ESP_LOGE(TAG, "esp_partition_mmap(%s, %" PRIu32 " B) failed: %s",
             TAB5_APP_PARTITION_NAME, part->size, esp_err_to_name(err));
    return false;
  }

  pocket_app_slot_t slot;
  const pocket_app_slot_status_t status =
      pocket_app_slot_parse((const uint8_t *)mapped, part->size, &slot);
  if (status != POCKET_APP_SLOT_OK) {
    ESP_LOGW(TAG, "pocket_app @ 0x%" PRIx32 " (%" PRIu32 " B): %s",
             part->address, part->size, pocket_app_slot_status_name(status));
    ESP_LOGW(TAG, "flash an application with: pocket pack +m5stack-tab5 "
                  "--deploy -- --app-only");
    return false;
  }

  ESP_LOGI(TAG, "mapped %s @ 0x%" PRIx32 ": %u B bundle (fnv64=0x%016" PRIx64 ")",
           TAB5_APP_PARTITION_NAME, part->address, (unsigned)slot.bundle_size,
           slot.bundle_fnv64);
  board->package = (pocket_memory_package){
      .data = slot.bundle,
      .size = slot.bundle_size,
      .flags = 0U,
  };
  return true;
}

static void run_board(void *arg) {
  tab5_board_t *board = arg;

  const pocket_profile_facts *facts = pocket_profile.facts;
  const pocket_profile_display *picture = facts->display;
  const uint32_t width = picture->physical[0];
  const uint32_t height = picture->physical[1];
  board->turned = width > height;

  const uint32_t sw = screen_width(board);
  const uint32_t sh = screen_height(board);
  const uint32_t scale = sw / width < sh / height ? sw / width : sh / height;
  assert(scale >= 1U);
  board->picture_width = width * scale;
  board->picture_height = height * scale;
  board->origin_x = (sw - board->picture_width) / 2U;
  board->origin_y = (sh - board->picture_height) / 2U;
  board->unit = (float)(scale * picture->raster_density);

  start_panel(board);

  if (!board->app_mounted) {
    /* Slate-blue standby screen: firmware booted cleanly, awaiting app flash. */
    paint_status_screen(board->framebuffer, 0x10A4U);
    for (;;)
      vTaskDelay(pdMS_TO_TICKS(1000));
  }

  /* AXI GDMA channel for high-speed PSRAM/framebuffer transfers. */
  async_memcpy_handle_t copy = NULL;
  async_memcpy_config_t copy_config = ASYNC_MEMCPY_DEFAULT_CONFIG();
  copy_config.backlog = 4U + TAB5_MOVE_BACKLOG;
  copy_config.dma_burst_size = 64;
  ESP_ERROR_CHECK(esp_async_memcpy_install_gdma_axi(&copy_config, &copy));

  /* ESP32-P4 PPA cache-line alignment (128 B) and 8-row turned minimum. */
  uint32_t line_rows = 1U;
  while ((line_rows * width * 2U) % 128U != 0U)
    ++line_rows;
  board->quantum = line_rows;
  if (board->turned)
    while (board->quantum % 8U != 0U || board->quantum % line_rows != 0U)
      ++board->quantum;
  assert(height % board->quantum == 0U);

  const size_t block =
      heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  const size_t shared = block > TAB5_INTERNAL_RESERVE + 256U
                            ? (block - TAB5_INTERNAL_RESERVE) / 2U - 128U
                            : 0U;
  const size_t strip_budget =
      shared < TAB5_STRIP_BYTES ? shared : TAB5_STRIP_BYTES;
  const uint32_t strip_rows =
      strip_budget / (width * 2U) / board->quantum * board->quantum;
  assert(strip_rows >= board->quantum);
  const size_t strips = (size_t)width * 2U * strip_rows * 2U;

  const pocket_display_esp_dpi_config dpi_config = {
      .struct_size = sizeof(dpi_config),
      .framebuffer = board->framebuffer,
      .panel_width = BSP_LCD_H_RES,
      .panel_height = BSP_LCD_V_RES,
      .role = POCKET_DISPLAY_ROLE_PRIMARY,
      .width = width,
      .height = height,
      .turned = board->turned,
      .scale = scale,
      .origin_x = board->origin_x,
      .origin_y = board->origin_y,
      .strip_rows = strip_rows,
      .row_alignment = board->quantum,
      .frame_buffer_budget = strips,
      .copy = copy,
      .move_copy = copy,
  };
  board->display = pocket_display_esp_dpi_create(&dpi_config);
  assert(board->display != NULL);

  const pocket_ppa_config ppa_config = {
      .struct_size = sizeof(ppa_config),
      .scale = picture->raster_density,
      .min_fill_pixels = 1024,
      .min_blend_pixels = 256,
      .min_srm_pixels = 256,
      .mask_budget = strip_budget / 2U,
  };
  for (size_t i = 0; i < 2U; ++i) {
    ESP_ERROR_CHECK(pocketjs_esp32p4_ppa_create(&board->devices[i]));
    board->renderers[i] = pocket_render_esp_ppa_create(
        &ppa_config, pocketjs_esp32p4_ppa_status_ops(board->devices[i]));
    assert(board->renderers[i] != NULL);
  }
  ESP_ERROR_CHECK(pocketjs_esp32p4_ppa_lanes_create(
      board->renderers[0], board->renderers[1], 1, board->quantum, &board->lanes));

  pocket_runtime_config rt_config = {
      .struct_size = sizeof(rt_config),
      .host_abi = pocket_profile.host_abi,
      .tick_hz = pocket_profile.tick_hz,
      .heap_limit = TAB5_GUEST_HEAP,
      .frame_buffer_budget = strips,
      .profile = facts,
  };
  memcpy(rt_config.profile_hash, pocket_profile.profile_hash, 32);
  board->runtime = pocket_runtime_create(&rt_config);
  assert(board->runtime != NULL);
  assert(pocket_runtime_set_texture_budget(board->runtime, TAB5_TEXTURE_BUDGET) ==
         POCKET_STATUS_OK);

  const pocket_guest_idf_config guest_config = {
      .heap_limit = TAB5_GUEST_HEAP,
      .stack_limit = TAB5_GUEST_STACK_LIMIT,
      .prefer_psram = true,
  };
  board->guest = pocket_guest_idf_create(&guest_config);
  assert(board->guest != NULL);
  assert(pocket_runtime_set_guest(board->runtime, pocket_guest_idf_vtable(),
                                  board->guest) == POCKET_STATUS_OK);
  assert(pocket_runtime_set_package_source(
             board->runtime, pocket_memory_package_vtable(), &board->package) ==
         POCKET_STATUS_OK);
  assert(pocket_runtime_add_input_source(board->runtime, &INPUT, board) ==
         POCKET_STATUS_OK);

  const pocket_renderer_id renderer = pocket_runtime_add_renderer(
      board->runtime, pocketjs_esp32p4_ppa_lanes_vtable(), board->lanes);
  assert(renderer != POCKET_RENDERER_INVALID);
  assert(pocket_runtime_add_display(board->runtime,
                                    pocket_display_esp_dpi_vtable(),
                                    board->display, renderer) == POCKET_STATUS_OK);

  const int64_t boot_started = esp_timer_get_time();
  const int32_t boot_status = pocket_runtime_boot(board->runtime);
  if (boot_status != POCKET_STATUS_OK) {
    ESP_LOGE(TAG, "application boot failed (status=%" PRId32 "): %s",
             boot_status, pocket_guest_idf_error(board->guest));
    /* Dark red diagnostic screen when bundle admission or guest eval fails. */
    paint_status_screen(board->framebuffer, 0x6000U);
    for (;;)
      vTaskDelay(pdMS_TO_TICKS(1000));
  }
  ESP_LOGI(TAG, "%s booted in %.1f ms (%" PRIu32 "x%" PRIu32 ", strips=%" PRIu32
                " rows)",
           pocket_profile.id, (esp_timer_get_time() - boot_started) / 1000.0,
           width, height, strip_rows);

  pocket_runner_config_t runner_config;
  pocket_runner_config_defaults(&runner_config);
  runner_config.task_stack_bytes = TAB5_GUEST_STACK;
  runner_config.task_stack_caps = MALLOC_CAP_SPIRAM;
  runner_config.task_core = 0;
  runner_config.interrupt = interrupt_guest;
  runner_config.user_data = board;
  ESP_ERROR_CHECK(
      pocket_runner_start(board->runtime, &runner_config, &board->runner));

  pocket_runner_stats_t prev = {.struct_size = sizeof(prev)};
  int64_t logged = esp_timer_get_time();
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(5000));
    pocket_runner_stats_t now_stats = {.struct_size = sizeof(now_stats)};
    ESP_ERROR_CHECK(pocket_runner_stats(board->runner, &now_stats));
    const int64_t now = esp_timer_get_time();
    const uint32_t frames = now_stats.frames - prev.frames;
    ESP_LOGI(TAG, "fps=%.1f skipped=%" PRIu32 " errors=%" PRIu32
                  " max_frame_ms=%.2f",
             frames * 1e6 / (double)(now - logged),
             now_stats.frames_skipped - prev.frames_skipped,
             now_stats.frame_errors - prev.frame_errors,
             now_stats.max_frame_us / 1000.0);
    prev = now_stats;
    logged = now;
  }
}

void app_main(void) {
  static tab5_board_t board;
  memset(&board, 0, sizeof(board));
  /* esp_partition_mmap disables flash/PSRAM cache briefly and therefore must
   * run on main_task's internal-RAM stack before spawning the PSRAM task. */
  board.app_mounted = mount_app_partition(&board);
  const BaseType_t created = xTaskCreatePinnedToCoreWithCaps(
      run_board, "pocket_tab5", TAB5_GUEST_STACK, &board, 1, NULL, 0,
      MALLOC_CAP_SPIRAM);
  assert(created == pdPASS);
}

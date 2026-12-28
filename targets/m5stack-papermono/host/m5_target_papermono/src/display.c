/* SPDX-License-Identifier: MIT */
#include "m5_target/papermono.h"

#include "sdkconfig.h"
#include "tone.h"

#ifndef POCKET_PIXEL_FORMAT_GRAY8_CLASS
#error "This PocketJS has no Gray8Class render target; see targets/m5stack-papermono/README.md"
#endif

_Static_assert(TONE_AREA == POCKET_PIXEL_CLASS_TONE && TONE_EDGE == POCKET_PIXEL_CLASS_EDGE &&
                   TONE_DARK_INK == POCKET_PIXEL_CLASS_DARK_INK &&
                   TONE_LIGHT_INK == POCKET_PIXEL_CLASS_LIGHT_INK,
               "pixel classes");
_Static_assert(M5_PAPERMONO_WIDTH == M5_PAPERMONO_EPD_COLUMNS * M5_PAPERMONO_EPD_SIDE &&
                   M5_PAPERMONO_HEIGHT == M5_PAPERMONO_EPD_ROWS * M5_PAPERMONO_EPD_SIDE,
               "whole blocks");

#define SIDE M5_PAPERMONO_EPD_SIDE
#define STRIDE (M5_PAPERMONO_WIDTH * 2u)

static uint8_t strip[M5_TARGET_PAPERMONO_STRIP_BYTES] __attribute__((aligned(4)));
static pocket_rect strip_region;
static pocket_surface strip_surface;
static uint64_t next_token;

static int32_t descriptor(void *context, pocket_display_descriptor *out) {
  (void)context;
  if (out == NULL || out->struct_size < sizeof(*out))
    return POCKET_STATUS_INVALID;
  *out = (pocket_display_descriptor){
      .struct_size = sizeof(*out),
      .role = POCKET_DISPLAY_ROLE_PRIMARY,
      .width = M5_PAPERMONO_WIDTH,
      .height = M5_PAPERMONO_HEIGHT,
      .pixel_format = POCKET_PIXEL_FORMAT_GRAY8_CLASS,
      .stride_bytes = STRIDE,
      .target_kind = POCKET_TARGET_CPU_VISIBLE,
      .flags = POCKET_DISPLAY_FRAME_STORAGE | POCKET_DISPLAY_PARTIAL_REFRESH,
      /* Damage covers whole blocks. */
      .refresh_width = SIDE,
      .refresh_height = SIDE,
      .window_x_alignment = SIDE,
      .window_y_alignment = SIDE,
      .vsync_source = POCKET_VSYNC_NONE};
  return POCKET_STATUS_OK;
}

static int32_t identity(void *context, pocket_buffer_identity *out) {
  (void)context;
  if (out == NULL || out->struct_size < sizeof(*out))
    return POCKET_STATUS_INVALID;
  *out = (pocket_buffer_identity){.struct_size = sizeof(*out), .buffer = 1, .generation = 1};
  return POCKET_STATUS_OK;
}

static int32_t acquire(void *context, const pocket_rect *region, pocket_target *out) {
  (void)context;
  if (region == NULL || region->struct_size < sizeof(*region) || out == NULL ||
      out->struct_size < sizeof(*out) || region->x != 0u || region->width != M5_PAPERMONO_WIDTH ||
      region->height != SIDE || region->y % SIDE != 0u || region->y >= M5_PAPERMONO_HEIGHT)
    return POCKET_STATUS_INVALID;
  strip_region = (pocket_rect){.struct_size = sizeof(strip_region),
                               .x = 0,
                               .y = region->y,
                               .width = region->width,
                               .height = region->height};
  strip_surface = (pocket_surface){.struct_size = sizeof(strip_surface),
                                   .pixels = strip,
                                   .byte_length = sizeof(strip),
                                   .region = &strip_region,
                                   .stride_bytes = STRIDE,
                                   .pixel_format = POCKET_PIXEL_FORMAT_GRAY8_CLASS};
  *out = (pocket_target){.struct_size = sizeof(*out),
                         .kind = POCKET_TARGET_CPU_VISIBLE,
                         .region = &strip_region,
                         .pixel_format = POCKET_PIXEL_FORMAT_GRAY8_CLASS,
                         .surface = &strip_surface};
  return POCKET_STATUS_OK;
}

static int32_t flush(void *context, const pocket_rect *regions, size_t count, uint64_t *token) {
  (void)context;
  if (regions == NULL || token == NULL)
    return POCKET_STATUS_INVALID;
  uint32_t blocks = 0;
  const pocket_rect *r = regions;
  for (size_t i = 0; i < count; ++i) {
    if (r->struct_size < sizeof(*r) || r->width == 0u || r->width > M5_PAPERMONO_WIDTH ||
        r->x > M5_PAPERMONO_WIDTH - r->width || r->x % SIDE != 0u || r->y != strip_region.y ||
        r->height != strip_region.height)
      return POCKET_STATUS_INVALID;
    for (uint32_t x = r->x; x < r->x + r->width; x += SIDE)
      blocks |= 1u << (x / SIDE);
    r = (const pocket_rect *)(const void *)((const uint8_t *)r + r->struct_size);
  }
  m5_papermono_epd_block block;
  for (; blocks != 0u; blocks &= blocks - 1u) {
    const unsigned column = (unsigned)__builtin_ctz(blocks);
#if CONFIG_M5_PAPERMONO_EPD_1BPP
    tone_binary(strip + column * SIDE * 2u, STRIDE, &block);
#else
    tone_block(strip + column * SIDE * 2u, STRIDE, &block);
#endif
    m5_papermono_epd_write(strip_region.y / SIDE, column, &block);
  }
  *token = ++next_token;
  return POCKET_STATUS_OK;
}

/* The panel's task has a copy of every pixel when flush returns. */
static int32_t wait(void *context, uint64_t token) {
  (void)context;
  return token == next_token ? POCKET_STATUS_OK : POCKET_STATUS_INVALID;
}

const pocket_display_output_v1 *m5_target_papermono_display(void) {
  static const pocket_display_output_v1 display = {.struct_size = sizeof(display),
                                                   .descriptor = descriptor,
                                                   .acquire = acquire,
                                                   .flush = flush,
                                                   .wait = wait,
                                                   .frame_identity = identity};
#if CONFIG_M5_TARGET_PAPERMONO_FOUR_TONES
  tone_init(true);
#else
  tone_init(false);
#endif
  return &display;
}

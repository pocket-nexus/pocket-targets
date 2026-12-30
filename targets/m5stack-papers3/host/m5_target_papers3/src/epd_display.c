/* SPDX-License-Identifier: MIT */
/* Custom pocket_display_output_v1 adapter for M5Stack PaperS3 pure-C streaming
 * EPD driver.
 *
 * Maintains a retained RGB565 surface in PSRAM (540x960x2 = 1 MB). On flush(),
 * converts damaged rectangles to 4-bit Bayer grayscale row-by-row and submits
 * them non-blockingly to `m5_papers3_epd_write_rect_gray4()`.
 */
#include "m5_target/epd_display.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "papers3_epd_disp";

static const uint8_t BAYER4[4][4] = {
    {0u, 8u, 2u, 10u},
    {12u, 4u, 14u, 6u},
    {3u, 11u, 1u, 9u},
    {15u, 7u, 13u, 5u},
};

struct m5_papers3_epd_display {
  m5_papers3_epd_display_config_t cfg;
  uint16_t *rgb565;
  size_t rgb565_bytes;

  pocket_rect acquired_region;
  pocket_surface surface;
  bool acquired;
  uint64_t next_token;
  uint64_t generation;
};

static int32_t epd_descriptor(void *context, pocket_display_descriptor *out) {
  m5_papers3_epd_display_t *d = (m5_papers3_epd_display_t *)context;
  if (!d || !out || out->struct_size < sizeof(*out)) {
    return POCKET_STATUS_INVALID;
  }
  *out = (pocket_display_descriptor){
      .struct_size = sizeof(*out),
      .role = POCKET_DISPLAY_ROLE_PRIMARY,
      .width = d->cfg.width,
      .height = d->cfg.height,
      .pixel_format = POCKET_PIXEL_FORMAT_RGB565,
      .stride_bytes = (size_t)d->cfg.width * 2u,
      .target_kind = POCKET_TARGET_CPU_VISIBLE,
      .flags = POCKET_DISPLAY_FRAME_STORAGE | POCKET_DISPLAY_PARTIAL_REFRESH,
      .refresh_width = d->cfg.width,
      .refresh_height = 1,
      .window_x_alignment = d->cfg.width,
      .window_y_alignment = 1,
  };
  return POCKET_STATUS_OK;
}

static int32_t epd_acquire(void *context, const pocket_rect *region,
                           pocket_target *out) {
  m5_papers3_epd_display_t *d = (m5_papers3_epd_display_t *)context;
  if (!d || !region || region->struct_size < sizeof(*region) || !out ||
      out->struct_size < sizeof(*out) || region->x != 0 ||
      region->width != d->cfg.width || !region->height ||
      region->y > d->cfg.height - region->height) {
    return POCKET_STATUS_INVALID;
  }
  d->acquired = true;
  d->acquired_region = *region;
  uint8_t *base =
      (uint8_t *)d->rgb565 + (size_t)region->y * (size_t)d->cfg.width * 2u;
  d->surface = (pocket_surface){
      .struct_size = sizeof(d->surface),
      .pixels = base,
      .byte_length = (size_t)d->cfg.width * (size_t)region->height * 2u,
      .region = &d->acquired_region,
      .stride_bytes = (size_t)d->cfg.width * 2u,
      .pixel_format = POCKET_PIXEL_FORMAT_RGB565,
  };
  *out = (pocket_target){
      .struct_size = sizeof(*out),
      .kind = POCKET_TARGET_CPU_VISIBLE,
      .region = &d->acquired_region,
      .pixel_format = POCKET_PIXEL_FORMAT_RGB565,
      .surface = &d->surface,
  };
  return POCKET_STATUS_OK;
}

static int32_t epd_flush(void *context, const pocket_rect *regions,
                         size_t region_count, uint64_t *token) {
  m5_papers3_epd_display_t *d = (m5_papers3_epd_display_t *)context;
  if (!d || !regions || !region_count || !token || !d->acquired) {
    return POCKET_STATUS_INVALID;
  }

  uint8_t row_gray[M5_PAPERS3_PHYS_WIDTH];
  const uint32_t w = d->cfg.width;
  const pocket_rect *r = regions;
  for (size_t i = 0; i < region_count; ++i) {
    if (r->struct_size < sizeof(*r) || !r->width || !r->height ||
        r->x > w - r->width || r->y > d->cfg.height - r->height ||
        r->width > sizeof(row_gray)) {
      return POCKET_STATUS_INVALID;
    }
    for (uint32_t y = r->y; y < r->y + r->height; ++y) {
      const uint16_t *src = d->rgb565 + (size_t)y * w + r->x;
      const uint8_t *bayer = BAYER4[y & 3u];
      for (uint32_t col = 0; col < r->width; ++col) {
        const uint16_t px = src[col];
        const uint32_t r8 = (px >> 8) & 0xF8u;
        const uint32_t g8 = (px >> 3) & 0xFCu;
        const uint32_t b8 = (px << 3) & 0xF8u;
        const uint32_t lum = (r8 * 77u + g8 * 150u + b8 * 29u) >> 8;
        uint32_t level = (lum + bayer[(r->x + col) & 3u]) >> 4;
        if (level > 15u)
          level = 15u;
        row_gray[col] = (uint8_t)level;
      }
      m5_papers3_epd_write_rect_gray4((int)r->x, (int)y, (int)r->width, 1,
                                      row_gray, (int)r->width);
    }
    r = (const pocket_rect *)(const void *)((const uint8_t *)r + r->struct_size);
  }

  d->acquired = false;
  *token = ++d->next_token;
  return POCKET_STATUS_OK;
}

static int32_t epd_wait(void *context, uint64_t token) {
  (void)context;
  (void)token;
  return POCKET_STATUS_OK;
}

static int32_t epd_identity(void *context, pocket_buffer_identity *out) {
  m5_papers3_epd_display_t *d = (m5_papers3_epd_display_t *)context;
  if (!d || !out || out->struct_size < sizeof(*out)) {
    return POCKET_STATUS_INVALID;
  }
  *out = (pocket_buffer_identity){
      .struct_size = sizeof(*out),
      .buffer = 1,
      .generation = d->generation,
  };
  return POCKET_STATUS_OK;
}

static const pocket_display_output_v1 DISPLAY_VTABLE = {
    .struct_size = sizeof(DISPLAY_VTABLE),
    .descriptor = epd_descriptor,
    .acquire = epd_acquire,
    .flush = epd_flush,
    .wait = epd_wait,
    .frame_identity = epd_identity,
};

const pocket_display_output_v1 *m5_papers3_epd_display_vtable(void) {
  return &DISPLAY_VTABLE;
}

size_t m5_papers3_epd_display_buffer_bytes(const m5_papers3_epd_display_t *d) {
  return d ? d->rgb565_bytes : 0;
}

m5_papers3_epd_display_t *
m5_papers3_epd_display_create(const m5_papers3_epd_display_config_t *config) {
  if (!config || !config->width || !config->height) {
    return NULL;
  }
  m5_papers3_epd_display_t *d =
      (m5_papers3_epd_display_t *)calloc(1, sizeof(*d));
  if (!d) {
    return NULL;
  }
  d->cfg = *config;
  d->generation = 1;
  d->rgb565_bytes = (size_t)config->width * (size_t)config->height * 2u;
  d->rgb565 = (uint16_t *)heap_caps_aligned_alloc(
      128, d->rgb565_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!d->rgb565) {
    ESP_LOGE(TAG, "Failed to allocate RGB565 surface in PSRAM");
    free(d);
    return NULL;
  }
  memset(d->rgb565, 0xFF, d->rgb565_bytes);
  return d;
}

void m5_papers3_epd_display_destroy(m5_papers3_epd_display_t *d) {
  if (!d)
    return;
  heap_caps_free(d->rgb565);
  free(d);
}

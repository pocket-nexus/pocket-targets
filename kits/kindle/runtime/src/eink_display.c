/* SPDX-License-Identifier: MIT */
/* E-Ink display output driver for PocketJS on Kindle Linux.
 *
 * - Owns a retained RGBA8888 render target painted incrementally by PocketJS's
 *   software rasterizer.
 * - Converts damaged regions into Y8 grayscale using selectable E-Ink modes:
 *   direct BT.601 luminance (crispest UI typography), 4x4 Bayer ordered
 *   16-level halftone, or Bill Atkinson error diffusion.
 * - Refines damage via 16x16 tile pixel comparison so unchanged frames trigger
 *   zero panel updates.
 * - Implements an adaptive E-Ink refresh scheduler: rapid bursts (sketching,
 *   dragging, animations) drop into A2/DU for ~80-120 ms responsiveness and
 *   automatically settle with a crisp GLR16 Regal pass after 350 ms idle. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pocket_kindle/app.h"

#define TILE_SIZE 16u
#define BURST_THRESHOLD_US 280000ull
#define QUIET_CLEANUP_US 360000ull
#define AUTO_CLEAN_INTERVAL 64u

static const uint8_t BAYER4[4][4] = {
    {0u, 8u, 2u, 10u},
    {12u, 4u, 14u, 6u},
    {3u, 11u, 1u, 9u},
    {15u, 7u, 13u, 5u},
};

struct pocket_kindle_display {
  pocket_kindle_panel_ops ops;
  uint32_t width;
  uint32_t height;
  uint8_t *rgba;
  uint8_t *gray;
  uint8_t *prev_gray;
  int16_t *err_row0;
  int16_t *err_row1;
  int16_t *err_row2;

  pocket_rect acquired_rect;
  bool has_acquired;
  uint64_t sequence;
  uint64_t pending_token;
  bool has_pending;
  uint64_t generation;

  pocket_eink_waveform mode;
  pocket_eink_waveform last_waveform;
  pocket_eink_dither dither;
  bool inverted;

  bool force_full;
  bool force_reconvert;
  bool explicit_refresh;
  pocket_eink_waveform explicit_waveform;
  bool explicit_flash;
  pocket_eink_swipe pending_swipe;

  uint32_t last_marker;
  uint64_t last_refresh_ts_us;
  uint64_t refresh_count;
  uint32_t last_refresh_us;
  uint32_t partials_since_full;

  bool cleanup_pending;
  uint64_t cleanup_deadline_us;
  uint32_t cleanup_x0, cleanup_y0, cleanup_x1, cleanup_y1;
};

static inline uint8_t rgb_to_y8(uint8_t r, uint8_t g, uint8_t b, bool inverted) {
  uint32_t y = ((uint32_t)r * 77u + (uint32_t)g * 150u + (uint32_t)b * 29u + 128u) >> 8;
  uint8_t out = (uint8_t)(y > 255u ? 255u : y);
  return inverted ? (uint8_t)(255u - out) : out;
}

static inline uint8_t clamp_u8(int32_t v) {
  if (v < 0) {
    return 0u;
  }
  if (v > 255) {
    return 255u;
  }
  return (uint8_t)v;
}

static void convert_region(pocket_kindle_display *d, uint32_t rx, uint32_t ry, uint32_t rw,
                           uint32_t rh) {
  const uint32_t w = d->width;
  const bool inv = d->inverted;

  if (d->dither == POCKET_EINK_DITHER_NONE) {
    for (uint32_t y = ry; y < ry + rh; ++y) {
      const uint8_t *src = d->rgba + ((size_t)y * w + rx) * 4u;
      uint8_t *dst = d->gray + (size_t)y * w + rx;
      for (uint32_t x = 0u; x < rw; ++x) {
        dst[x] = rgb_to_y8(src[0], src[1], src[2], inv);
        src += 4u;
      }
    }
    return;
  }

  if (d->dither == POCKET_EINK_DITHER_BAYER4) {
    for (uint32_t y = ry; y < ry + rh; ++y) {
      const uint8_t *src = d->rgba + ((size_t)y * w + rx) * 4u;
      uint8_t *dst = d->gray + (size_t)y * w + rx;
      const uint8_t *brow = BAYER4[y & 3u];
      for (uint32_t x = 0u; x < rw; ++x) {
        int32_t lum = (int32_t)rgb_to_y8(src[0], src[1], src[2], inv);
        /* 16-level E-Ink ordered dither: threshold step = 17, centered offset in [-8, +7]. */
        int32_t bias = (int32_t)brow[(rx + x) & 3u] - 8;
        int32_t q = clamp_u8(lum + bias);
        uint8_t lvl = (uint8_t)((q + 8) / 17);
        if (lvl > 15u) {
          lvl = 15u;
        }
        dst[x] = (uint8_t)(lvl * 17u);
        src += 4u;
      }
    }
    return;
  }

  /* Atkinson error diffusion to 4 crisp ink levels (0, 85, 170, 255) for an
   * etched print / woodcut look with sparkling highlights on 300 PPI E-Ink. */
  const size_t row_len = (size_t)rw + 4u;
  memset(d->err_row0, 0, row_len * sizeof(int16_t));
  memset(d->err_row1, 0, row_len * sizeof(int16_t));
  memset(d->err_row2, 0, row_len * sizeof(int16_t));

  int16_t *e0 = d->err_row0;
  int16_t *e1 = d->err_row1;
  int16_t *e2 = d->err_row2;

  for (uint32_t y = ry; y < ry + rh; ++y) {
    const uint8_t *src = d->rgba + ((size_t)y * w + rx) * 4u;
    uint8_t *dst = d->gray + (size_t)y * w + rx;
    for (uint32_t x = 0u; x < rw; ++x) {
      int32_t lum = (int32_t)rgb_to_y8(src[0], src[1], src[2], inv) + (int32_t)e0[x + 1u];
      int32_t q;
      if (lum < 42) {
        q = 0;
      } else if (lum < 128) {
        q = 85;
      } else if (lum < 212) {
        q = 170;
      } else {
        q = 255;
      }
      dst[x] = (uint8_t)q;
      int32_t err = (lum - q) / 8;
      e0[x + 2u] = (int16_t)(e0[x + 2u] + err);
      e0[x + 3u] = (int16_t)(e0[x + 3u] + err);
      e1[x + 0u] = (int16_t)(e1[x + 0u] + err);
      e1[x + 1u] = (int16_t)(e1[x + 1u] + err);
      e1[x + 2u] = (int16_t)(e1[x + 2u] + err);
      e2[x + 1u] = (int16_t)(e2[x + 1u] + err);
      src += 4u;
    }
    int16_t *tmp = e0;
    e0 = e1;
    e1 = e2;
    e2 = tmp;
    memset(e2, 0, row_len * sizeof(int16_t));
  }
}

static bool diff_and_commit_region(pocket_kindle_display *d, uint32_t rx, uint32_t ry, uint32_t rw,
                                   uint32_t rh, uint32_t *out_x0, uint32_t *out_y0,
                                   uint32_t *out_x1, uint32_t *out_y1, bool *out_monochrome) {
  const uint32_t w = d->width;
  const uint32_t x_end = rx + rw;
  const uint32_t y_end = ry + rh;
  uint32_t min_x = w, min_y = d->height, max_x = 0u, max_y = 0u;
  bool any_dirty = false;
  bool mono = true;

  for (uint32_t ty = (ry / TILE_SIZE) * TILE_SIZE; ty < y_end; ty += TILE_SIZE) {
    uint32_t y0 = ty < ry ? ry : ty;
    uint32_t y1 = ty + TILE_SIZE;
    if (y1 > y_end) {
      y1 = y_end;
    }
    for (uint32_t tx = (rx / TILE_SIZE) * TILE_SIZE; tx < x_end; tx += TILE_SIZE) {
      uint32_t x0 = tx < rx ? rx : tx;
      uint32_t x1 = tx + TILE_SIZE;
      if (x1 > x_end) {
        x1 = x_end;
      }
      bool tile_dirty = false;
      for (uint32_t y = y0; y < y1; ++y) {
        const uint8_t *cur = d->gray + (size_t)y * w + x0;
        const uint8_t *prv = d->prev_gray + (size_t)y * w + x0;
        if (memcmp(cur, prv, (size_t)(x1 - x0)) != 0) {
          tile_dirty = true;
          break;
        }
      }
      if (!tile_dirty) {
        continue;
      }
      any_dirty = true;
      if (x0 < min_x) {
        min_x = x0;
      }
      if (y0 < min_y) {
        min_y = y0;
      }
      if (x1 > max_x) {
        max_x = x1;
      }
      if (y1 > max_y) {
        max_y = y1;
      }
      for (uint32_t y = y0; y < y1; ++y) {
        const uint8_t *cur = d->gray + (size_t)y * w + x0;
        uint8_t *prv = d->prev_gray + (size_t)y * w + x0;
        if (mono) {
          for (uint32_t x = 0u; x < (x1 - x0); ++x) {
            uint8_t v = cur[x];
            if (v > 24u && v < 231u) {
              mono = false;
              break;
            }
          }
        }
        memcpy(prv, cur, (size_t)(x1 - x0));
      }
    }
  }

  if (any_dirty) {
    *out_x0 = min_x;
    *out_y0 = min_y;
    *out_x1 = max_x;
    *out_y1 = max_y;
    *out_monochrome = mono;
  }
  return any_dirty;
}

static void submit_panel_update(pocket_kindle_display *d, uint32_t x, uint32_t y, uint32_t w,
                                uint32_t h, pocket_eink_waveform wf, bool full_flash) {
  if (w <= 1u || h <= 1u) {
    return;
  }
  /* Align partial bounds outward to 4px boundaries for clean hwtcon DMA. */
  uint32_t x0 = x & ~3u;
  uint32_t y0 = y & ~3u;
  uint32_t x1 = (x + w + 3u) & ~3u;
  uint32_t y1 = (y + h + 3u) & ~3u;
  if (x1 > d->width) {
    x1 = d->width;
  }
  if (y1 > d->height) {
    y1 = d->height;
  }
  uint32_t aw = x1 - x0;
  uint32_t ah = y1 - y0;
  if (aw <= 1u || ah <= 1u) {
    return;
  }

  uint64_t t0 = pocket_kindle_now_us();

  /* Wait for previous submission before touching the mmap framebuffer if needed. */
  if (d->last_marker != 0u && d->ops.wait_submission != NULL) {
    (void)d->ops.wait_submission(d->ops.context, d->last_marker);
  }
  if ((full_flash || wf == POCKET_EINK_WAVEFORM_GC16 || wf == POCKET_EINK_WAVEFORM_GLR16 ||
       wf == POCKET_EINK_WAVEFORM_GCK16) &&
      d->last_marker != 0u && d->ops.wait_complete != NULL) {
    (void)d->ops.wait_complete(d->ops.context, d->last_marker);
  }

  if (d->ops.blit_y8 != NULL) {
    const uint8_t *src = d->gray + (size_t)y0 * d->width + x0;
    (void)d->ops.blit_y8(d->ops.context, x0, y0, aw, ah, src, d->width);
  }

  pocket_eink_swipe swipe = d->pending_swipe;
  d->pending_swipe = POCKET_EINK_SWIPE_NONE;

  /* Map dark-mode full/partial refreshes to Eclipse waveforms on MTK Carta. */
  pocket_eink_waveform effective_wf = wf;
  if (d->inverted && !full_flash && wf == POCKET_EINK_WAVEFORM_GLR16) {
    effective_wf = POCKET_EINK_WAVEFORM_GLKW16;
  } else if (d->inverted && full_flash && wf == POCKET_EINK_WAVEFORM_GC16) {
    effective_wf = POCKET_EINK_WAVEFORM_GCK16;
  }

  uint32_t marker = 0u;
  if (d->ops.refresh != NULL) {
    (void)d->ops.refresh(d->ops.context, x0, y0, aw, ah, effective_wf, full_flash, swipe, &marker);
  }
  if (marker != 0u) {
    d->last_marker = marker;
    if (d->ops.wait_submission != NULL) {
      (void)d->ops.wait_submission(d->ops.context, marker);
    }
  }

  uint64_t t1 = pocket_kindle_now_us();
  d->last_refresh_ts_us = t1;
  d->last_refresh_us = (uint32_t)(t1 - t0);
  d->last_waveform = effective_wf;
  ++d->refresh_count;
  if (full_flash) {
    d->partials_since_full = 0u;
    d->cleanup_pending = false;
  } else {
    ++d->partials_since_full;
  }
}

static void expand_cleanup_box(pocket_kindle_display *d, uint32_t x0, uint32_t y0, uint32_t x1,
                               uint32_t y1, uint64_t now_us) {
  if (!d->cleanup_pending) {
    d->cleanup_x0 = x0;
    d->cleanup_y0 = y0;
    d->cleanup_x1 = x1;
    d->cleanup_y1 = y1;
    d->cleanup_pending = true;
  } else {
    if (x0 < d->cleanup_x0) {
      d->cleanup_x0 = x0;
    }
    if (y0 < d->cleanup_y0) {
      d->cleanup_y0 = y0;
    }
    if (x1 > d->cleanup_x1) {
      d->cleanup_x1 = x1;
    }
    if (y1 > d->cleanup_y1) {
      d->cleanup_y1 = y1;
    }
  }
  d->cleanup_deadline_us = now_us + QUIET_CLEANUP_US;
}

/* ---- pocket_display_output_v1 vtable implementation ---- */

static int32_t disp_descriptor(void *context, pocket_display_descriptor *out) {
  pocket_kindle_display *d = (pocket_kindle_display *)context;
  if (d == NULL || out == NULL || out->struct_size < sizeof(*out)) {
    return POCKET_STATUS_INVALID;
  }
  memset(out, 0, sizeof(*out));
  out->struct_size = sizeof(*out);
  out->role = POCKET_DISPLAY_ROLE_PRIMARY;
  out->width = d->width;
  out->height = d->height;
  out->pixel_format = POCKET_PIXEL_FORMAT_RGBA8888;
  out->stride_bytes = (size_t)d->width * 4u;
  out->target_kind = POCKET_TARGET_CPU_VISIBLE;
  out->flags = POCKET_DISPLAY_PARTIAL_REFRESH;
  out->refresh_width = d->width;
  out->refresh_height = d->height;
  out->window_x_alignment = 1u;
  out->window_y_alignment = 1u;
  out->vsync_source = POCKET_VSYNC_CLOCK;
  out->buffer_count = 1u;
  return POCKET_STATUS_OK;
}

static int32_t disp_frame_identity(void *context, pocket_buffer_identity *out) {
  pocket_kindle_display *d = (pocket_kindle_display *)context;
  if (d == NULL || out == NULL || out->struct_size < sizeof(*out)) {
    return POCKET_STATUS_INVALID;
  }
  if (d->force_full) {
    ++d->generation;
  }
  out->struct_size = sizeof(*out);
  out->buffer = 1ull;
  out->generation = d->generation;
  return POCKET_STATUS_OK;
}

static pocket_surface g_surface;

static int32_t disp_acquire(void *context, const pocket_rect *region, pocket_target *out) {
  pocket_kindle_display *d = (pocket_kindle_display *)context;
  if (d == NULL || region == NULL || out == NULL || d->has_pending) {
    return POCKET_STATUS_INVALID;
  }
  if (region->width == 0u || region->height == 0u || region->x + region->width > d->width ||
      region->y + region->height > d->height) {
    return POCKET_STATUS_INVALID;
  }
  d->acquired_rect = *region;
  d->has_acquired = true;

  size_t total_bytes = (size_t)d->width * (size_t)d->height * 4u;
  size_t offset = ((size_t)region->y * (size_t)d->width + (size_t)region->x) * 4u;

  g_surface.struct_size = sizeof(g_surface);
  g_surface.pixels = d->rgba + offset;
  g_surface.byte_length = total_bytes - offset;
  g_surface.region = &d->acquired_rect;
  g_surface.stride_bytes = (size_t)d->width * 4u;
  g_surface.pixel_format = POCKET_PIXEL_FORMAT_RGBA8888;

  out->struct_size = sizeof(*out);
  out->kind = POCKET_TARGET_CPU_VISIBLE;
  out->region = &d->acquired_rect;
  out->pixel_format = POCKET_PIXEL_FORMAT_RGBA8888;
  out->surface = &g_surface;
  out->device_handle = 0ull;
  return POCKET_STATUS_OK;
}

static int32_t disp_flush(void *context, const pocket_rect *regions, size_t region_count,
                          uint64_t *token) {
  pocket_kindle_display *d = (pocket_kindle_display *)context;
  if (d == NULL || regions == NULL || region_count == 0u || token == NULL || !d->has_acquired ||
      d->has_pending) {
    return POCKET_STATUS_INVALID;
  }
  /* Validate regions lie within acquired_rect. */
  const pocket_rect a = d->acquired_rect;
  for (size_t i = 0u; i < region_count; ++i) {
    const pocket_rect *r = &regions[i];
    if (r->width == 0u || r->height == 0u || r->x < a.x || r->y < a.y ||
        r->x + r->width > a.x + a.width || r->y + r->height > a.y + a.height) {
      return POCKET_STATUS_INVALID;
    }
  }

  uint64_t now_us = pocket_kindle_now_us();

  if (d->force_full || d->force_reconvert) {
    convert_region(d, 0u, 0u, d->width, d->height);
    memcpy(d->prev_gray, d->gray, (size_t)d->width * (size_t)d->height);
    pocket_eink_waveform wf =
        d->explicit_refresh ? d->explicit_waveform : POCKET_EINK_WAVEFORM_GC16;
    bool flash = d->explicit_refresh ? d->explicit_flash : true;
    d->force_full = false;
    d->force_reconvert = false;
    d->explicit_refresh = false;
    submit_panel_update(d, 0u, 0u, d->width, d->height, wf, flash);
  } else {
    uint32_t ux0 = d->width, uy0 = d->height, ux1 = 0u, uy1 = 0u;
    bool any_dirty = false;
    bool all_mono = true;
    for (size_t i = 0u; i < region_count; ++i) {
      const pocket_rect *r = &regions[i];
      convert_region(d, r->x, r->y, r->width, r->height);
      uint32_t x0 = 0u, y0 = 0u, x1 = 0u, y1 = 0u;
      bool mono = true;
      if (diff_and_commit_region(d, r->x, r->y, r->width, r->height, &x0, &y0, &x1, &y1, &mono)) {
        any_dirty = true;
        if (!mono) {
          all_mono = false;
        }
        if (x0 < ux0) {
          ux0 = x0;
        }
        if (y0 < uy0) {
          uy0 = y0;
        }
        if (x1 > ux1) {
          ux1 = x1;
        }
        if (y1 > uy1) {
          uy1 = y1;
        }
      }
    }

    if (any_dirty) {
      uint32_t dw = ux1 - ux0;
      uint32_t dh = uy1 - uy0;
      bool is_full_area = (dw >= (d->width * 3u) / 4u && dh >= (d->height * 3u) / 4u);
      bool rapid_burst =
          (d->last_refresh_ts_us != 0u && (now_us - d->last_refresh_ts_us) < BURST_THRESHOLD_US);

      pocket_eink_waveform wf = d->mode;
      bool flash = false;
      bool schedule_cleanup = false;

      if (d->explicit_refresh) {
        wf = d->explicit_waveform;
        flash = d->explicit_flash;
        d->explicit_refresh = false;
      } else if (d->mode == POCKET_EINK_WAVEFORM_AUTO) {
        if (d->partials_since_full >= AUTO_CLEAN_INTERVAL && is_full_area) {
          wf = POCKET_EINK_WAVEFORM_GC16;
          flash = true;
        } else if (rapid_burst) {
          wf = all_mono ? POCKET_EINK_WAVEFORM_A2 : POCKET_EINK_WAVEFORM_DU;
          schedule_cleanup = !all_mono;
        } else if (all_mono) {
          wf = POCKET_EINK_WAVEFORM_DU;
        } else {
          wf = POCKET_EINK_WAVEFORM_GLR16;
        }
      } else if (d->mode == POCKET_EINK_WAVEFORM_GC16) {
        flash = is_full_area;
      }

      if (schedule_cleanup) {
        expand_cleanup_box(d, ux0, uy0, ux1, uy1, now_us);
      }
      submit_panel_update(d, ux0, uy0, dw, dh, wf, flash);
    } else if (d->explicit_refresh) {
      pocket_eink_waveform wf = d->explicit_waveform;
      bool flash = d->explicit_flash;
      d->explicit_refresh = false;
      submit_panel_update(d, 0u, 0u, d->width, d->height, wf, flash);
    }
  }

  d->has_acquired = false;
  ++d->sequence;
  d->pending_token = d->sequence;
  d->has_pending = true;
  *token = d->sequence;
  return POCKET_STATUS_OK;
}

static int32_t disp_wait(void *context, uint64_t token) {
  pocket_kindle_display *d = (pocket_kindle_display *)context;
  if (d == NULL || !d->has_pending || d->pending_token != token) {
    return POCKET_STATUS_INVALID;
  }
  d->has_pending = false;
  return POCKET_STATUS_OK;
}

static uint32_t disp_vsync(void *context) {
  (void)context;
  return POCKET_VSYNC_CLOCK;
}

static const pocket_display_output_v1 DISPLAY_VTABLE = {
    .struct_size = sizeof(pocket_display_output_v1),
    .descriptor = disp_descriptor,
    .acquire = disp_acquire,
    .flush = disp_flush,
    .wait = disp_wait,
    .vsync = disp_vsync,
    .frame_identity = disp_frame_identity,
    .move_pixels = NULL,
    .host_damage = NULL,
};

const pocket_display_output_v1 *pocket_kindle_display_vtable(void) { return &DISPLAY_VTABLE; }

pocket_kindle_display *pocket_kindle_display_create(const pocket_kindle_panel_ops *ops) {
  if (ops == NULL || ops->width == 0u || ops->height == 0u) {
    return NULL;
  }
  pocket_kindle_display *d = (pocket_kindle_display *)calloc(1u, sizeof(*d));
  if (d == NULL) {
    return NULL;
  }
  d->ops = *ops;
  d->width = ops->width;
  d->height = ops->height;
  size_t pixels = (size_t)d->width * (size_t)d->height;
  d->rgba = (uint8_t *)calloc(pixels, 4u);
  d->gray = (uint8_t *)malloc(pixels);
  d->prev_gray = (uint8_t *)malloc(pixels);
  d->err_row0 = (int16_t *)calloc((size_t)d->width + 4u, sizeof(int16_t));
  d->err_row1 = (int16_t *)calloc((size_t)d->width + 4u, sizeof(int16_t));
  d->err_row2 = (int16_t *)calloc((size_t)d->width + 4u, sizeof(int16_t));
  if (d->rgba == NULL || d->gray == NULL || d->prev_gray == NULL || d->err_row0 == NULL ||
      d->err_row1 == NULL || d->err_row2 == NULL) {
    pocket_kindle_display_destroy(d);
    return NULL;
  }
  memset(d->gray, 0xFF, pixels);
  memset(d->prev_gray, 0xFF, pixels);
  d->mode = POCKET_EINK_WAVEFORM_AUTO;
  d->last_waveform = POCKET_EINK_WAVEFORM_GC16;
  d->dither = POCKET_EINK_DITHER_BAYER4;
  d->force_full = true;
  return d;
}

void pocket_kindle_display_destroy(pocket_kindle_display *d) {
  if (d == NULL) {
    return;
  }
  free(d->rgba);
  free(d->gray);
  free(d->prev_gray);
  free(d->err_row0);
  free(d->err_row1);
  free(d->err_row2);
  free(d);
}

void pocket_kindle_display_set_mode(pocket_kindle_display *d, pocket_eink_waveform mode) {
  if (d != NULL) {
    d->mode = mode;
  }
}

void pocket_kindle_display_set_dither(pocket_kindle_display *d, pocket_eink_dither dither) {
  if (d == NULL || d->dither == dither) {
    return;
  }
  d->dither = dither;
  d->force_reconvert = true;
  d->explicit_refresh = true;
  d->explicit_waveform = POCKET_EINK_WAVEFORM_GLR16;
  d->explicit_flash = false;
  /* Re-convert and display immediately even if the UI tree is still. */
  convert_region(d, 0u, 0u, d->width, d->height);
  memcpy(d->prev_gray, d->gray, (size_t)d->width * (size_t)d->height);
  d->force_reconvert = false;
  d->explicit_refresh = false;
  submit_panel_update(d, 0u, 0u, d->width, d->height, POCKET_EINK_WAVEFORM_GLR16, false);
}

void pocket_kindle_display_set_inverted(pocket_kindle_display *d, bool inverted) {
  if (d == NULL || d->inverted == inverted) {
    return;
  }
  d->inverted = inverted;
  convert_region(d, 0u, 0u, d->width, d->height);
  memcpy(d->prev_gray, d->gray, (size_t)d->width * (size_t)d->height);
  submit_panel_update(d, 0u, 0u, d->width, d->height, POCKET_EINK_WAVEFORM_GC16, true);
}

void pocket_kindle_display_request_refresh(pocket_kindle_display *d, pocket_eink_waveform waveform,
                                           bool full_flash) {
  if (d == NULL) {
    return;
  }
  convert_region(d, 0u, 0u, d->width, d->height);
  memcpy(d->prev_gray, d->gray, (size_t)d->width * (size_t)d->height);
  submit_panel_update(d, 0u, 0u, d->width, d->height, waveform, full_flash);
}

void pocket_kindle_display_request_swipe(pocket_kindle_display *d, pocket_eink_swipe swipe) {
  if (d != NULL) {
    d->pending_swipe = swipe;
  }
}

void pocket_kindle_display_poll_idle(pocket_kindle_display *d) {
  if (d == NULL || !d->cleanup_pending) {
    return;
  }
  uint64_t now_us = pocket_kindle_now_us();
  if (now_us < d->cleanup_deadline_us) {
    return;
  }
  uint32_t x0 = d->cleanup_x0;
  uint32_t y0 = d->cleanup_y0;
  uint32_t x1 = d->cleanup_x1;
  uint32_t y1 = d->cleanup_y1;
  d->cleanup_pending = false;
  if (x1 > x0 && y1 > y0) {
    submit_panel_update(d, x0, y0, x1 - x0, y1 - y0, POCKET_EINK_WAVEFORM_GLR16, false);
  }
}

void pocket_kindle_display_get_stats(const pocket_kindle_display *d,
                                     pocket_kindle_eink_stats *out) {
  if (d == NULL || out == NULL) {
    return;
  }
  out->refresh_count = d->refresh_count;
  out->last_refresh_us = d->last_refresh_us;
  out->mode = d->mode;
  out->last_waveform = d->last_waveform;
  out->dither = d->dither;
  out->inverted = d->inverted;
}

const char *pocket_eink_waveform_name(pocket_eink_waveform wf) {
  switch (wf) {
  case POCKET_EINK_WAVEFORM_AUTO:
    return "AUTO";
  case POCKET_EINK_WAVEFORM_A2:
    return "A2";
  case POCKET_EINK_WAVEFORM_DU:
    return "DU";
  case POCKET_EINK_WAVEFORM_GLR16:
    return "GLR16";
  case POCKET_EINK_WAVEFORM_GC16:
    return "GC16";
  case POCKET_EINK_WAVEFORM_GCK16:
    return "GCK16";
  case POCKET_EINK_WAVEFORM_GLKW16:
    return "GLKW16";
  default:
    return "UNKNOWN";
  }
}

const char *pocket_eink_dither_name(pocket_eink_dither dither) {
  switch (dither) {
  case POCKET_EINK_DITHER_NONE:
    return "NONE";
  case POCKET_EINK_DITHER_BAYER4:
    return "BAYER";
  case POCKET_EINK_DITHER_ATKINSON:
    return "ATKINSON";
  default:
    return "NONE";
  }
}

int32_t pocket_kindle_display_save_pgm(const pocket_kindle_display *d, const char *path) {
  if (d == NULL || path == NULL) {
    return POCKET_STATUS_INVALID;
  }
  FILE *fp = fopen(path, "wb");
  if (fp == NULL) {
    return POCKET_STATUS_FAILED;
  }
  fprintf(fp, "P5\n%u %u\n255\n", d->width, d->height);
  size_t total = (size_t)d->width * (size_t)d->height;
  size_t written = fwrite(d->gray, 1u, total, fp);
  fclose(fp);
  return written == total ? POCKET_STATUS_OK : POCKET_STATUS_FAILED;
}

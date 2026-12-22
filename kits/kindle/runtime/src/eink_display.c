/* SPDX-License-Identifier: MIT */
/* E-Ink display output driver for PocketJS on Kindle Linux.
 *
 * - Owns a retained RGBA8888 render target painted incrementally by PocketJS's
 *   software rasterizer.
 * - Converts damaged regions into Y8 grayscale: direct BT.601 luminance, 4x4
 *   Bayer ordered 16-level halftone, or Bill Atkinson error diffusion.
 * - Hands the gray levels to the refresh planner (eink_planner.h), which
 *   decides what the panel refreshes, when, and with which waveform.
 *
 * Two threads keep the main loop off the panel. The refresh thread copies
 * planned rectangles to the framebuffer and sends them; the completion thread
 * waits for the panel to finish updates. `lock` guards the planner and the
 * statistics; the conversion buffers belong to the main thread. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "eink_planner.h"
#include "pocket_kindle/app.h"

#define SEND_RETRY_US 100000ull
#define COMPLETION_RETRY_US 20000ull
#define COMPLETION_BATCH 64u

static const uint8_t BAYER4[4][4] = {
    {0u, 8u, 2u, 10u},
    {12u, 4u, 14u, 6u},
    {3u, 11u, 1u, 9u},
    {15u, 7u, 13u, 5u},
};

#define BAYER_SPAN 64u /* multiple of 4 */

struct pocket_kindle_display {
  pocket_kindle_panel_ops ops;
  uint32_t width;
  uint32_t height;
  uint8_t *rgba;
  uint8_t *luma; /* undithered gray levels */
  uint8_t *gray; /* dithered gray levels */
  uint8_t *row;  /* one row of new luma */
  uint8_t *tile_changed;
  int16_t *err_row0;
  int16_t *err_row1;
  int16_t *err_row2;

  pocket_rect acquired_rect;
  bool has_acquired;
  uint64_t pending_token;
  bool has_pending;
  bool painted;
  uint64_t frame_us; /* time stamp shared by the regions of one frame */
  pocket_eink_dither dither;
  bool inverted;

  pthread_mutex_t lock;
  pthread_cond_t plan_wake;
  pthread_cond_t flight_wake;
  pthread_t refresh_thread;
  pthread_t completion_thread;
  bool threads_running;
  bool stop;
  bool log;
  eink_planner *planner;
  pocket_eink_waveform mode;
  pocket_eink_waveform last_waveform;
  uint64_t refresh_count;
  uint32_t last_refresh_us;
};

/* ---- RGBA8888 -> Y8 ---- */

static uint32_t tile_columns(const pocket_kindle_display *d) {
  return (d->width + EINK_TILE - 1u) / EINK_TILE;
}

static void luma_row(const uint8_t *restrict rgba, uint8_t *restrict out, uint32_t n,
                     bool inverted) {
  const uint8_t flip = inverted ? 0xFFu : 0u;
  for (uint32_t x = 0u; x < n; ++x) {
    const uint16_t y = (uint16_t)(rgba[x * 4u] * 77u + rgba[x * 4u + 1u] * 150u +
                                  rgba[x * 4u + 2u] * 29u + 128u);
    out[x] = (uint8_t)((uint8_t)(y >> 8) ^ flip);
  }
}

/* Update luma from the render target. Marks the tiles that changed and returns
 * whether any did. */
static bool update_luma(pocket_kindle_display *d, const pocket_rect *r) {
  const uint32_t cols = tile_columns(d);
  const uint32_t x1 = r->x + r->width;
  bool any = false;
  for (uint32_t row = r->y / EINK_TILE; row * EINK_TILE < r->y + r->height; ++row) {
    memset(d->tile_changed + (size_t)row * cols, 0, cols);
  }
  for (uint32_t y = r->y; y < r->y + r->height; ++y) {
    uint8_t *luma = d->luma + (size_t)y * d->width;
    uint8_t *changed = d->tile_changed + (size_t)(y / EINK_TILE) * cols;
    luma_row(d->rgba + ((size_t)y * d->width + r->x) * 4u, d->row + r->x, r->width, d->inverted);
    for (uint32_t x = r->x; x < x1;) {
      const uint32_t tile = x / EINK_TILE;
      const uint32_t end = (tile + 1u) * EINK_TILE < x1 ? (tile + 1u) * EINK_TILE : x1;
      if (memcmp(luma + x, d->row + x, end - x) != 0) {
        memcpy(luma + x, d->row + x, end - x);
        changed[tile] = 1u;
        any = true;
      }
      x = end;
    }
  }
  return any;
}

static bool pixel_changed(const pocket_kindle_display *d, uint32_t x, uint32_t y) {
  return d->tile_changed[(size_t)(y / EINK_TILE) * tile_columns(d) + x / EINK_TILE] != 0u;
}

/* 16-level ordered dither: threshold step = 17, centered offset in [-8, +7]. */
static void bayer_row(const uint8_t *restrict luma, uint8_t *restrict out, uint32_t x0,
                      uint32_t y, uint32_t n) {
  uint8_t offsets[BAYER_SPAN];
  for (uint32_t x = 0u; x < BAYER_SPAN; ++x) {
    offsets[x] = BAYER4[y & 3u][(x0 + x) & 3u];
  }
  for (uint32_t x = 0u; x < n; x += BAYER_SPAN) {
    const uint32_t span = n - x < BAYER_SPAN ? n - x : BAYER_SPAN;
    for (uint32_t k = 0u; k < span; ++k) {
      const uint16_t biased = (uint16_t)(luma[x + k] + offsets[k]);
      const uint16_t low = biased < 8u ? 8u : biased;
      const uint16_t q = low > 263u ? 263u : low;
      /* (v * 241) >> 12 is v / 17 for v <= 263. */
      out[x + k] = (uint8_t)(((uint16_t)(q * 241u) >> 12) * 17u);
    }
  }
}

/* Atkinson error diffusion to 4 ink levels (0, 85, 170, 255). Error diffusion
 * depends on where it starts, so only changed tiles take the new pixels;
 * otherwise unchanged content would flicker with every differing damage
 * rectangle around it. */
static void diffuse(pocket_kindle_display *d, const pocket_rect *r) {
  const size_t row_len = (size_t)r->width + 4u;
  int16_t *e0 = d->err_row0;
  int16_t *e1 = d->err_row1;
  int16_t *e2 = d->err_row2;
  memset(e0, 0, row_len * sizeof(int16_t));
  memset(e1, 0, row_len * sizeof(int16_t));
  memset(e2, 0, row_len * sizeof(int16_t));

  for (uint32_t y = r->y; y < r->y + r->height; ++y) {
    const uint8_t *src = d->luma + (size_t)y * d->width + r->x;
    uint8_t *dst = d->gray + (size_t)y * d->width + r->x;
    for (uint32_t x = 0u; x < r->width; ++x) {
      const int32_t lum = (int32_t)src[x] + (int32_t)e0[x + 1u];
      const int32_t q = lum < 42 ? 0 : lum < 128 ? 85 : lum < 212 ? 170 : 255;
      if (pixel_changed(d, r->x + x, y)) {
        dst[x] = (uint8_t)q;
      }
      const int32_t err = (lum - q) / 8;
      e0[x + 2u] = (int16_t)(e0[x + 2u] + err);
      e0[x + 3u] = (int16_t)(e0[x + 3u] + err);
      e1[x + 0u] = (int16_t)(e1[x + 0u] + err);
      e1[x + 1u] = (int16_t)(e1[x + 1u] + err);
      e1[x + 2u] = (int16_t)(e1[x + 2u] + err);
      e2[x + 1u] = (int16_t)(e2[x + 1u] + err);
    }
    int16_t *tmp = e0;
    e0 = e1;
    e1 = e2;
    e2 = tmp;
    memset(e2, 0, row_len * sizeof(int16_t));
  }
}

static void dither_region(pocket_kindle_display *d, const pocket_rect *r) {
  if (d->dither == POCKET_EINK_DITHER_ATKINSON) {
    diffuse(d, r);
    return;
  }
  for (uint32_t y = r->y; y < r->y + r->height; ++y) {
    const uint8_t *src = d->luma + (size_t)y * d->width + r->x;
    uint8_t *dst = d->gray + (size_t)y * d->width + r->x;
    if (d->dither == POCKET_EINK_DITHER_NONE) {
      memcpy(dst, src, r->width);
    } else {
      bayer_row(src, dst, r->x, y, r->width);
    }
  }
}

/* ---- Refresh and completion threads ---- */

static void deadline_to_timespec(uint64_t us, struct timespec *out) {
  out->tv_sec = (time_t)(us / 1000000ull);
  out->tv_nsec = (long)(us % 1000000ull) * 1000l;
}

/* Send one planned update. Called with the lock held, so that its marker is
 * registered before the completion thread can report it. */
static uint32_t send_update(pocket_kindle_display *d, const eink_update *u) {
  const uint8_t *src = eink_planner_shown(d->planner) + (size_t)u->y * d->width + u->x;
  uint32_t marker = 0u;
  int32_t rc = d->ops.blit_y8(d->ops.context, u->x, u->y, u->w, u->h, src, d->width);
  if (rc == 0) {
    rc = d->ops.refresh(d->ops.context, u->x, u->y, u->w, u->h, u->waveform, u->full, u->swipe,
                        &marker);
  }
  if (rc != 0) {
    marker = 0u;
  }
  const uint64_t now = pocket_kindle_now_us();
  eink_planner_sent(d->planner, marker, now);
  if (d->log) {
    fprintf(stderr, "[eink] %llu %s %s %s %ux%u+%u+%u changed=%u%s\n",
            (unsigned long long)(now / 1000ull), eink_reason_name(u->reason),
            pocket_eink_waveform_name(u->waveform), u->full ? "full" : "partial", (unsigned)u->w,
            (unsigned)u->h, (unsigned)u->x, (unsigned)u->y, (unsigned)u->changed_pixels,
            rc != 0 ? " FAILED" : "");
  }
  if (rc == 0) {
    ++d->refresh_count;
    d->last_waveform = u->waveform;
  }
  return marker;
}

static void *refresh_main(void *context) {
  pocket_kindle_display *d = (pocket_kindle_display *)context;
  pthread_mutex_lock(&d->lock);
  while (!d->stop) {
    eink_update update;
    uint64_t wake = UINT64_MAX;
    if (eink_planner_next(d->planner, pocket_kindle_now_us(), &update, &wake)) {
      const uint32_t marker = send_update(d, &update);
      pthread_cond_signal(&d->flight_wake);
      pthread_mutex_unlock(&d->lock);
      if (marker != 0u) {
        /* The kernel copies the framebuffer asynchronously; the next update may
         * overwrite this rectangle only after that. */
        (void)d->ops.wait_submission(d->ops.context, marker);
      } else {
        pocket_kindle_sleep_us(SEND_RETRY_US);
      }
      pthread_mutex_lock(&d->lock);
      continue;
    }
    if (wake == UINT64_MAX) {
      pthread_cond_wait(&d->plan_wake, &d->lock);
    } else {
      struct timespec until;
      deadline_to_timespec(wake, &until);
      (void)pthread_cond_timedwait(&d->plan_wake, &d->lock, &until);
    }
  }
  pthread_mutex_unlock(&d->lock);
  return NULL;
}

static void *completion_main(void *context) {
  pocket_kindle_display *d = (pocket_kindle_display *)context;
  uint32_t markers[COMPLETION_BATCH];
  pthread_mutex_lock(&d->lock);
  while (!d->stop) {
    if (!eink_planner_in_flight(d->planner)) {
      pthread_cond_wait(&d->flight_wake, &d->lock);
      continue;
    }
    pthread_mutex_unlock(&d->lock);
    const int32_t n = d->ops.wait_completed(d->ops.context, markers, COMPLETION_BATCH);
    if (n < 0) {
      pocket_kindle_sleep_us(COMPLETION_RETRY_US);
    }
    const uint64_t now = pocket_kindle_now_us();
    pthread_mutex_lock(&d->lock);
    for (int32_t i = 0; i < n; ++i) {
      const uint64_t elapsed = eink_planner_completed(d->planner, markers[i], now);
      if (elapsed > 0u) {
        d->last_refresh_us = (uint32_t)elapsed;
      }
    }
    pthread_cond_signal(&d->plan_wake);
  }
  pthread_mutex_unlock(&d->lock);
  return NULL;
}

/* Convert a rectangle of the render target and hand it to the planner. */
static void present_region(pocket_kindle_display *d, const pocket_rect *r, bool everything) {
  if (everything) {
    (void)update_luma(d, r);
    memset(d->tile_changed, 1,
           (size_t)tile_columns(d) * ((d->height + EINK_TILE - 1u) / EINK_TILE));
  } else if (!update_luma(d, r)) {
    return;
  }
  dither_region(d, r);
  const uint8_t *src = d->gray + (size_t)r->y * d->width + r->x;
  pthread_mutex_lock(&d->lock);
  eink_planner_write(d->planner, r->x, r->y, r->width, r->height, src, d->width, d->frame_us);
  pthread_mutex_unlock(&d->lock);
}

static void present_screen(pocket_kindle_display *d) {
  const pocket_rect screen = {.x = 0u, .y = 0u, .width = d->width, .height = d->height};
  d->frame_us = pocket_kindle_now_us();
  present_region(d, &screen, true);
}

static void wake_refresh(pocket_kindle_display *d) {
  pthread_mutex_lock(&d->lock);
  pthread_cond_signal(&d->plan_wake);
  pthread_mutex_unlock(&d->lock);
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
  out->struct_size = sizeof(*out);
  out->buffer = 1ull;
  out->generation = 1ull;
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

  if (!d->painted) {
    /* The panel still shows whatever ran before. */
    d->painted = true;
    present_screen(d);
    pocket_kindle_display_request_refresh(d, POCKET_EINK_WAVEFORM_GC16);
  } else {
    d->frame_us = pocket_kindle_now_us();
    for (size_t i = 0u; i < region_count; ++i) {
      present_region(d, &regions[i], false);
    }
    wake_refresh(d);
  }

  d->has_acquired = false;
  d->has_pending = true;
  *token = ++d->pending_token;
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

static bool start_threads(pocket_kindle_display *d) {
  pthread_condattr_t attr;
  if (pthread_condattr_init(&attr) != 0) {
    return false;
  }
  /* pocket_kindle_now_us() is CLOCK_MONOTONIC. */
  bool ok = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0 &&
            pthread_mutex_init(&d->lock, NULL) == 0;
  ok = ok && pthread_cond_init(&d->plan_wake, &attr) == 0;
  ok = ok && pthread_cond_init(&d->flight_wake, &attr) == 0;
  (void)pthread_condattr_destroy(&attr);
  if (!ok || pthread_create(&d->refresh_thread, NULL, refresh_main, d) != 0) {
    return false;
  }
  if (pthread_create(&d->completion_thread, NULL, completion_main, d) != 0) {
    pthread_mutex_lock(&d->lock);
    d->stop = true;
    pthread_cond_broadcast(&d->plan_wake);
    pthread_mutex_unlock(&d->lock);
    (void)pthread_join(d->refresh_thread, NULL);
    return false;
  }
  d->threads_running = true;
  return true;
}

pocket_kindle_display *pocket_kindle_display_create(const pocket_kindle_panel_ops *ops) {
  if (ops == NULL || ops->width == 0u || ops->height == 0u || ops->blit_y8 == NULL ||
      ops->refresh == NULL || ops->wait_submission == NULL || ops->wait_completed == NULL) {
    return NULL;
  }
  pocket_kindle_display *d = (pocket_kindle_display *)calloc(1u, sizeof(*d));
  if (d == NULL) {
    return NULL;
  }
  d->ops = *ops;
  d->width = ops->width;
  d->height = ops->height;
  const size_t pixels = (size_t)d->width * (size_t)d->height;
  const size_t tiles = (size_t)tile_columns(d) * ((d->height + EINK_TILE - 1u) / EINK_TILE);
  d->rgba = (uint8_t *)calloc(pixels, 4u);
  d->luma = (uint8_t *)malloc(pixels);
  d->gray = (uint8_t *)malloc(pixels);
  d->row = (uint8_t *)malloc(d->width);
  d->tile_changed = (uint8_t *)calloc(tiles, 1u);
  d->err_row0 = (int16_t *)calloc((size_t)d->width + 4u, sizeof(int16_t));
  d->err_row1 = (int16_t *)calloc((size_t)d->width + 4u, sizeof(int16_t));
  d->err_row2 = (int16_t *)calloc((size_t)d->width + 4u, sizeof(int16_t));
  d->planner = eink_planner_create(d->width, d->height);
  if (d->rgba == NULL || d->luma == NULL || d->gray == NULL || d->row == NULL ||
      d->tile_changed == NULL || d->err_row0 == NULL || d->err_row1 == NULL || d->err_row2 == NULL || d->planner == NULL) {
    pocket_kindle_display_destroy(d);
    return NULL;
  }
  memset(d->luma, 0xFF, pixels);
  memset(d->gray, 0xFF, pixels);
  d->mode = POCKET_EINK_WAVEFORM_AUTO;
  d->last_waveform = POCKET_EINK_WAVEFORM_GC16;
  d->dither = POCKET_EINK_DITHER_BAYER4;
  if (!start_threads(d)) {
    pocket_kindle_display_destroy(d);
    return NULL;
  }
  return d;
}

void pocket_kindle_display_destroy(pocket_kindle_display *d) {
  if (d == NULL) {
    return;
  }
  if (d->threads_running) {
    pthread_mutex_lock(&d->lock);
    d->stop = true;
    pthread_cond_broadcast(&d->plan_wake);
    pthread_cond_broadcast(&d->flight_wake);
    pthread_mutex_unlock(&d->lock);
    (void)pthread_join(d->refresh_thread, NULL);
    (void)pthread_join(d->completion_thread, NULL);
    (void)pthread_cond_destroy(&d->flight_wake);
    (void)pthread_cond_destroy(&d->plan_wake);
    (void)pthread_mutex_destroy(&d->lock);
  }
  eink_planner_destroy(d->planner);
  free(d->rgba);
  free(d->luma);
  free(d->gray);
  free(d->row);
  free(d->tile_changed);
  free(d->err_row0);
  free(d->err_row1);
  free(d->err_row2);
  free(d);
}

void pocket_kindle_display_set_log(pocket_kindle_display *d, bool enabled) {
  if (d == NULL) {
    return;
  }
  pthread_mutex_lock(&d->lock);
  d->log = enabled;
  pthread_mutex_unlock(&d->lock);
}

void pocket_kindle_display_set_mode(pocket_kindle_display *d, pocket_eink_waveform mode) {
  if (d == NULL) {
    return;
  }
  pthread_mutex_lock(&d->lock);
  d->mode = mode;
  eink_planner_set_mode(d->planner, mode);
  pthread_cond_signal(&d->plan_wake);
  pthread_mutex_unlock(&d->lock);
}

void pocket_kindle_display_set_dither(pocket_kindle_display *d, pocket_eink_dither dither) {
  if (d == NULL || d->dither == dither) {
    return;
  }
  d->dither = dither;
  if (d->painted) {
    present_screen(d);
    wake_refresh(d);
  }
}

void pocket_kindle_display_set_inverted(pocket_kindle_display *d, bool inverted) {
  if (d == NULL || d->inverted == inverted) {
    return;
  }
  d->inverted = inverted;
  pthread_mutex_lock(&d->lock);
  eink_planner_set_inverted(d->planner, inverted);
  pthread_mutex_unlock(&d->lock);
  if (d->painted) {
    present_screen(d);
    pocket_kindle_display_request_refresh(d, POCKET_EINK_WAVEFORM_GC16);
  }
}

void pocket_kindle_display_request_refresh(pocket_kindle_display *d,
                                           pocket_eink_waveform waveform) {
  if (d == NULL || !d->painted) {
    return;
  }
  pthread_mutex_lock(&d->lock);
  eink_planner_request(d->planner, waveform);
  pthread_cond_signal(&d->plan_wake);
  pthread_mutex_unlock(&d->lock);
}

void pocket_kindle_display_request_swipe(pocket_kindle_display *d, pocket_eink_swipe swipe) {
  if (d == NULL) {
    return;
  }
  pthread_mutex_lock(&d->lock);
  eink_planner_request_swipe(d->planner, swipe);
  pthread_mutex_unlock(&d->lock);
}

void pocket_kindle_display_get_stats(pocket_kindle_display *d, pocket_kindle_eink_stats *out) {
  if (d == NULL || out == NULL) {
    return;
  }
  pthread_mutex_lock(&d->lock);
  out->refresh_count = d->refresh_count;
  out->last_refresh_us = d->last_refresh_us;
  out->mode = d->mode;
  out->last_waveform = d->last_waveform;
  pthread_mutex_unlock(&d->lock);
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
  case POCKET_EINK_WAVEFORM_GL16:
    return "GL16";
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

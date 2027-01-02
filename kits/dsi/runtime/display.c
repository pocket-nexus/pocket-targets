/* The DSi's screens as the runtime's CPU displays. The software renderer (renderer 0) draws into
 * each display's RGB565 surface; flush converts the flushed rectangles into the screen. A display
 * with no screen owns its surface only: the bottom screen, which the app does not draw to yet,
 * has none, so the runtime's empty surface never overwrites what the host draws there. */
#include "display.h"
#include "present.h"
#ifdef POCKET_PROFILE
#include "profile.h"
#endif
#include <stddef.h>
#include <string.h>

#define HAS(out, type, field) \
  ((out) && (out)->struct_size >= offsetof(type, field) + sizeof((out)->field))
#define WRITE_RECORD(out, value, type, field) \
  (HAS(out, type, field) \
     ? (memcpy((out), &(value), (out)->struct_size < sizeof(value) ? (out)->struct_size : sizeof(value)), true) \
     : false)

static bool inside(const pocket_rect *inner, const pocket_rect *outer) {
  return inner->x >= outer->x && inner->y >= outer->y &&
         inner->x + inner->width <= outer->x + outer->width &&
         inner->y + inner->height <= outer->y + outer->height;
}

static int32_t descriptor(void *context, pocket_display_descriptor *out) {
  pocket_dsi_display *d = context;
  if (!d) return POCKET_STATUS_INVALID;
  pocket_display_descriptor value = {
    .struct_size = sizeof value,
    .role = d->role,
    .width = d->width,
    .height = d->height,
    .pixel_format = POCKET_PIXEL_FORMAT_RGB565,
    .stride_bytes = (size_t)d->width * 2,
    .target_kind = POCKET_TARGET_CPU_VISIBLE,
    .flags = POCKET_DISPLAY_PARTIAL_REFRESH | POCKET_DISPLAY_FRAME_STORAGE,
    .refresh_width = d->width,
    .refresh_height = d->height,
    .window_x_alignment = 1,
    .window_y_alignment = 1,
    .vsync_source = POCKET_VSYNC_NONE};
  return WRITE_RECORD(out, value, pocket_display_descriptor, vsync_source) ? 0 : POCKET_STATUS_INVALID;
}

static int32_t acquire(void *context, const pocket_rect *region, pocket_target *out) {
  pocket_dsi_display *d = context;
  if (!d || !region || !out || d->acquired || d->pending) return POCKET_STATUS_INVALID;
  if (region->width == 0 || region->height == 0) return POCKET_STATUS_INVALID;
  pocket_rect bounds = {.struct_size = sizeof bounds, .x = 0, .y = 0, .width = d->width, .height = d->height};
  if (!inside(region, &bounds)) return POCKET_STATUS_INVALID;
  d->region = *region;
  d->acquired = true;
  size_t offset = ((size_t)region->y * d->width + region->x) * 2;
  d->surface = (pocket_surface){
    .struct_size = sizeof d->surface,
    .pixels = d->pixels + offset,
    .byte_length = (size_t)d->width * d->height * 2 - offset,
    .region = &d->region,
    .stride_bytes = (size_t)d->width * 2,
    .pixel_format = POCKET_PIXEL_FORMAT_RGB565};
  *out = (pocket_target){
    .struct_size = sizeof *out,
    .kind = POCKET_TARGET_CPU_VISIBLE,
    .region = &d->region,
    .pixel_format = POCKET_PIXEL_FORMAT_RGB565,
    .surface = &d->surface,
    .device_handle = 0};
  return 0;
}

static int32_t flush(void *context, const pocket_rect *regions, size_t count, uint64_t *token) {
  pocket_dsi_display *d = context;
  if (!d || !d->acquired || d->pending || !regions || count == 0 || !token) return POCKET_STATUS_INVALID;
  for (size_t i = 0; i < count; i++) {
    if (!inside(&regions[i], &d->region)) return POCKET_STATUS_INVALID;
  }
#ifdef POCKET_PROFILE
  uint32_t start = profile_now();
#endif
#ifdef POCKET_PROFILE
  if (d->screen) for (size_t i = 0; i < count; i++) profile_damage(regions[i].width * regions[i].height);
#endif
  for (size_t i = 0; i < count && d->screen; i++) {
    const pocket_rect *r = &regions[i];
    int32_t rect[4] = {(int32_t)r->x, (int32_t)r->y, (int32_t)(r->x + r->width), (int32_t)(r->y + r->height)};
    pocket_dsi_present(d->screen, d->pixels, (uint32_t)d->width * 2, d->width, d->height, rect);
  }
#ifdef POCKET_PROFILE
  if (d->screen) profile_add(PROFILE_CONVERT, start);
#endif
  d->acquired = false;
  d->pending = true;
  *token = ++d->token;
  return 0;
}

static int32_t wait(void *context, uint64_t token) {
  pocket_dsi_display *d = context;
  if (!d || !d->pending || token != d->token) return POCKET_STATUS_INVALID;
  d->pending = false;
  return 0;
}

static uint32_t vsync(void *context) {
  (void)context;
  return POCKET_VSYNC_NONE;
}

/* The surface keeps its pixels from frame to frame, so the runtime paints only what changed. */
static int32_t frame_identity(void *context, pocket_buffer_identity *out) {
  pocket_dsi_display *d = context;
  if (!d || !out || out->struct_size < offsetof(pocket_buffer_identity, generation) + sizeof out->generation)
    return POCKET_STATUS_INVALID;
  out->buffer = d->id;
  out->generation = 1;
  return 0;
}

static const pocket_display_output_v1 DISPLAY_API = {sizeof DISPLAY_API, descriptor, acquire,
  flush, wait, vsync, frame_identity, NULL, NULL, NULL};

const pocket_display_output_v1 *pocket_dsi_display_vtable(void) { return &DISPLAY_API; }

void pocket_dsi_display_init(pocket_dsi_display *display, uint32_t role, uint32_t width,
  uint32_t height, uint16_t *screen, uint8_t *pixels, uint64_t id) {
  memset(display, 0, sizeof *display);
  display->role = role;
  display->width = width;
  display->height = height;
  display->screen = screen;
  display->pixels = pixels;
  display->id = id;
}

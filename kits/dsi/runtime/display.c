/* The DSi's screens as the runtime's CPU displays. The software renderer (renderer 0) draws into each
 * display's RGB565 surface, and flush converts the flushed rectangles into the screen. A display with
 * no screen owns its surface only: the profile overlay's bottom screen has none, so the runtime's
 * empty surface never overwrites what the overlay draws there.
 *
 * The runtime's records are packed: each carries its own struct_size, and a reader takes the prefix
 * it knows. Every record read here goes through a copy bounded by that size (see read_record). */
#include "display.h"
#include "present.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef POCKET_PROFILE
#include "profile.h"
#endif

/* The most rectangles one flush takes: the flush copies them onto the stack. */
#define MAX_FLUSH_REGIONS 32

/* The prefix of a record of `struct_size` bytes that holds a field ending at `end`. */
#define HOLDS(struct_size, end) ((struct_size) >= (end))
#define FIELD_END(type, field) (offsetof(type, field) + sizeof(((type *)0)->field))

/* Copies the prefix of a `struct_size`-byte record at `at` into `out`, which is zeroed first. Returns
 * false when the record is too small to hold `end` bytes. */
static bool read_record(const void *at, size_t struct_size, size_t end, void *out, size_t out_size) {
  if (!at || !HOLDS(struct_size, end)) return false;
  memset(out, 0, out_size);
  memcpy(out, at, struct_size < out_size ? struct_size : out_size);
  return true;
}

/* Writes `value` into the caller's record at `out`, for as much of the record as its struct_size covers. */
static bool write_record(void *out, size_t out_struct_size, size_t end, const void *value, size_t value_size) {
  if (!out || !HOLDS(out_struct_size, end)) return false;
  memcpy(out, value, out_struct_size < value_size ? out_struct_size : value_size);
  return true;
}

/* Whether `inner` lies within `outer`. The sums are taken in 64 bits, so they cannot wrap. */
static bool inside(const pocket_rect *inner, const pocket_rect *outer) {
  uint64_t inner_right = (uint64_t)inner->x + inner->width;
  uint64_t inner_bottom = (uint64_t)inner->y + inner->height;
  uint64_t outer_right = (uint64_t)outer->x + outer->width;
  uint64_t outer_bottom = (uint64_t)outer->y + outer->height;
  return inner->x >= outer->x && inner->y >= outer->y && inner_right <= outer_right && inner_bottom <= outer_bottom;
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
  return write_record(out, out ? out->struct_size : 0, FIELD_END(pocket_display_descriptor, vsync_source), &value, sizeof value)
    ? POCKET_STATUS_OK : POCKET_STATUS_INVALID;
}

static int32_t acquire(void *context, const pocket_rect *raw, pocket_target *out) {
  pocket_dsi_display *d = context;
  pocket_rect region;
  if (!d || d->acquired || d->pending) return POCKET_STATUS_INVALID;
  if (!read_record(raw, raw ? raw->struct_size : 0, FIELD_END(pocket_rect, height), &region, sizeof region)) return POCKET_STATUS_INVALID;
  if (region.width == 0 || region.height == 0) return POCKET_STATUS_INVALID;
  pocket_rect bounds = {.struct_size = sizeof bounds, .x = 0, .y = 0, .width = d->width, .height = d->height};
  if (!inside(&region, &bounds)) return POCKET_STATUS_INVALID;
  d->region = region;
  d->acquired = true;
  size_t offset = ((size_t)region.y * d->width + region.x) * 2;
  d->surface = (pocket_surface){
    .struct_size = sizeof d->surface,
    .pixels = d->pixels + offset,
    .byte_length = (size_t)d->width * d->height * 2 - offset,
    .region = &d->region,
    .stride_bytes = (size_t)d->width * 2,
    .pixel_format = POCKET_PIXEL_FORMAT_RGB565};
  pocket_target value = {
    .struct_size = sizeof value,
    .kind = POCKET_TARGET_CPU_VISIBLE,
    .region = &d->region,
    .pixel_format = POCKET_PIXEL_FORMAT_RGB565,
    .surface = &d->surface,
    .device_handle = 0};
  return write_record(out, out ? out->struct_size : 0, FIELD_END(pocket_target, device_handle), &value, sizeof value)
    ? POCKET_STATUS_OK : POCKET_STATUS_INVALID;
}

static int32_t flush(void *context, const pocket_rect *regions, size_t count, uint64_t *token) {
  pocket_dsi_display *d = context;
  if (!d || !d->acquired || d->pending || !regions || count == 0 || count > MAX_FLUSH_REGIONS || !token) return POCKET_STATUS_INVALID;
  /* The records are strided by the first record's struct_size, and each is read through its prefix. */
  size_t stride = regions[0].struct_size;
  if (stride % _Alignof(pocket_rect) != 0 || !HOLDS(stride, FIELD_END(pocket_rect, height))) return POCKET_STATUS_INVALID;
  const uint8_t *base = (const uint8_t *)regions;
  pocket_rect rects[count];
  for (size_t i = 0; i < count; i++) {
    if (!read_record(base + i * stride, stride, FIELD_END(pocket_rect, height), &rects[i], sizeof rects[i])) return POCKET_STATUS_INVALID;
    if (rects[i].width == 0 || rects[i].height == 0 || !inside(&rects[i], &d->region)) return POCKET_STATUS_INVALID;
  }
#ifdef POCKET_PROFILE
  if (d->screen) for (size_t i = 0; i < count; i++) profile_damage(rects[i].width * rects[i].height);
#endif
#ifdef POCKET_PROFILE
  uint32_t start = profile_now();
#endif
  for (size_t i = 0; i < count && d->screen; i++) {
    const pocket_rect *r = &rects[i];
    int32_t rect[4] = {(int32_t)r->x, (int32_t)r->y, (int32_t)(r->x + r->width), (int32_t)(r->y + r->height)};
    pocket_dsi_present(d->screen, d->pixels, (uint32_t)d->width * 2, d->width, d->height, rect);
  }
#ifdef POCKET_PROFILE
  if (d->screen) profile_add(PROFILE_CONVERT, start);
#endif
  d->acquired = false;
  d->pending = true;
  *token = ++d->token;
  return POCKET_STATUS_OK;
}

static int32_t wait(void *context, uint64_t token) {
  pocket_dsi_display *d = context;
  if (!d || !d->pending || token != d->token) return POCKET_STATUS_INVALID;
  d->pending = false;
  return POCKET_STATUS_OK;
}

static uint32_t vsync(void *context) {
  (void)context;
  return POCKET_VSYNC_NONE;
}

static const pocket_display_output_v1 DISPLAY_API = {sizeof DISPLAY_API, descriptor, acquire,
  flush, wait, vsync, NULL, NULL, NULL, NULL};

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

/* Unit checks for the DSi runtime's portable code: the present conversion against a plain
 * reference on random frames, the CPU display's acquire, flush and wait, the key and touch
 * mapping through the input source, and the memory package source's bounds. The device
 * compiles the same sources; only the libnds code (input.c, profile.c, main.c) runs there alone. */
#include <assert.h>
#include <pocket_drivers.h>
#include <pocket_runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bundle.h"
#include "display.h"
#include "input_source.h"
#include "package_source.h"
#include "present.h"

#define WIDTH 256u
#define HEIGHT 192u
#define STRIDE (WIDTH * 2u)

/* The 15-bit value an RGB565 pixel gets (little-endian): the reference every path must match. */
static uint16_t reference_pixel(const uint8_t *p) {
  uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8);
  return (uint16_t)(((v >> 11) & 0x1f) | (((v >> 6) & 0x1f) << 5) | ((v & 0x1f) << 10) | 0x8000u);
}

static int32_t clamp_i32(int32_t v, int32_t hi) { return v < 0 ? 0 : v > hi ? hi : v; }

/* Random frames: the screen holds the previous frame, the new frame differs only inside the
 * damage. After present, the screen must equal the new frame everywhere. */
static void check_present(unsigned seed_base, uint32_t width, uint32_t height, unsigned offset) {
  size_t stride = width * 2u;
  size_t frame_bytes = stride * height;
  uint8_t *previous = malloc(frame_bytes + 8), *next = malloc(frame_bytes + 8);
  uint16_t *screen = malloc(width * height * 2 + 8);
  uint16_t *expected = malloc(width * height * 2 + 8);
  assert(previous && next && screen && expected);
  uint8_t *previous_frame = previous + offset, *next_frame = next + offset;
  for (unsigned trial = 0; trial < 400; trial++) {
    srand(seed_base + trial);
    for (size_t i = 0; i < frame_bytes; i++) previous_frame[i] = (uint8_t)rand();
    for (size_t i = 0; i < width * height; i++) screen[i] = reference_pixel(previous_frame + i * 2);
    memcpy(next_frame, previous_frame, frame_bytes);
    int32_t rect[4] = {rand() % (int)(width + 20) - 10, rand() % (int)(height + 20) - 10,
      rand() % (int)(width + 20) - 10, rand() % (int)(height + 20) - 10};
    if (trial % 5 == 0) { rect[0] = 0; rect[1] = 0; rect[2] = (int32_t)width; rect[3] = (int32_t)height; }
    int32_t x0 = clamp_i32(rect[0], width), y0 = clamp_i32(rect[1], height);
    int32_t x1 = clamp_i32(rect[2], width), y1 = clamp_i32(rect[3], height);
    for (int32_t y = y0; y < y1; y++)
      for (int32_t x = x0; x < x1; x++)
        for (int c = 0; c < 2; c++) next_frame[((size_t)y * stride) + (size_t)x * 2 + c] = (uint8_t)rand();
    for (size_t i = 0; i < width * height; i++) expected[i] = reference_pixel(next_frame + i * 2);
    pocket_dsi_present(screen, next_frame, (uint32_t)stride, width, height, rect);
    for (size_t i = 0; i < width * height; i++) {
      if (screen[i] != expected[i]) {
        fprintf(stderr, "present %ux%u offset %u trial %u rect %d,%d,%d,%d: pixel %zu is %04x, want %04x\n",
          width, height, offset, trial, rect[0], rect[1], rect[2], rect[3], i, screen[i], expected[i]);
        abort();
      }
    }
  }
  free(previous); free(next); free(screen); free(expected);
}

static void check_present_edges(void) {
  /* Word-aligned, so the fast path is the one under test. */
  static uint8_t frame[WIDTH * HEIGHT * 2] __attribute__((aligned(4)));
  static uint16_t screen[WIDTH * HEIGHT] __attribute__((aligned(4)));
  memset(frame, 0xff, sizeof frame);
  memset(screen, 0, sizeof screen);
  /* An empty or inverted rectangle copies nothing. */
  int32_t empty[4] = {10, 10, 10, 50}, inverted[4] = {50, 50, 10, 10};
  pocket_dsi_present(screen, frame, STRIDE, WIDTH, HEIGHT, empty);
  pocket_dsi_present(screen, frame, STRIDE, WIDTH, HEIGHT, inverted);
  for (unsigned i = 0; i < WIDTH * HEIGHT; i++) assert(screen[i] == 0);
  /* A rectangle entirely off the frame copies nothing. */
  int32_t off[4] = {300, 300, 400, 400};
  pocket_dsi_present(screen, frame, STRIDE, WIDTH, HEIGHT, off);
  for (unsigned i = 0; i < WIDTH * HEIGHT; i++) assert(screen[i] == 0);
  /* A null screen, frame or rectangle is ignored. */
  pocket_dsi_present(NULL, frame, STRIDE, WIDTH, HEIGHT, empty);
  pocket_dsi_present(screen, NULL, STRIDE, WIDTH, HEIGHT, empty);
  pocket_dsi_present(screen, frame, STRIDE, WIDTH, HEIGHT, NULL);
  /* An odd left edge widens to whole words: column 2 is written too, with the frame's own pixel,
   * and nothing beyond the rectangle's right edge is. */
  int32_t odd[4] = {3, 5, 8, 9};
  pocket_dsi_present(screen, frame, STRIDE, WIDTH, HEIGHT, odd);
  assert(screen[5 * WIDTH + 3] == 0xffff && screen[5 * WIDTH + 2] == 0xffff);
  assert(screen[5 * WIDTH + 1] == 0 && screen[5 * WIDTH + 8] == 0 && screen[4 * WIDTH + 3] == 0);
}

static void check_display(void) {
  static uint16_t screen[WIDTH * HEIGHT];
  static uint8_t pixels[WIDTH * HEIGHT * 2];
  memset(screen, 0, sizeof screen);
  memset(pixels, 0, sizeof pixels);
  pocket_dsi_display display;
  pocket_dsi_display_init(&display, POCKET_DISPLAY_ROLE_PRIMARY, WIDTH, HEIGHT, screen, pixels, 1);
  const pocket_display_output_v1 *api = pocket_dsi_display_vtable();

  pocket_display_descriptor descriptor = {.struct_size = sizeof descriptor};
  assert(api->descriptor(&display, &descriptor) == 0);
  assert(descriptor.width == WIDTH && descriptor.height == HEIGHT);
  assert(descriptor.target_kind == POCKET_TARGET_CPU_VISIBLE);
  assert(descriptor.pixel_format == POCKET_PIXEL_FORMAT_RGB565 && descriptor.stride_bytes == STRIDE);

  /* A region beyond the screen, or empty, is refused. */
  pocket_rect outside = {sizeof outside, 250, 0, 20, 10};
  pocket_rect empty = {sizeof empty, 0, 0, 0, 10};
  pocket_target target = {.struct_size = sizeof target};
  assert(api->acquire(&display, &outside, &target) != 0);
  assert(api->acquire(&display, &empty, &target) != 0);

  /* The region the runtime draws into is a CPU surface that starts at the region's corner. */
  pocket_rect region = {sizeof region, 8, 4, 32, 16};
  assert(api->acquire(&display, &region, &target) == 0);
  assert(target.kind == POCKET_TARGET_CPU_VISIBLE && target.surface != NULL);
  assert(target.surface->stride_bytes == STRIDE && target.surface->region == target.region);
  /* A second acquire before the flush is refused. */
  assert(api->acquire(&display, &region, &target) != 0);

  /* The software renderer paints the region's first pixel red. */
  /* Pure red: 0xf800 little-endian. */
  target.surface->pixels[0] = 0x00;
  target.surface->pixels[1] = 0xf8;
  pocket_rect flushed = {sizeof flushed, 8, 4, 1, 1};
  uint64_t token = 0;
  /* A flushed rectangle outside the acquired region is refused. */
  pocket_rect beyond = {sizeof beyond, 0, 0, 1, 1};
  assert(api->flush(&display, &beyond, 1, &token) != 0);
  assert(api->flush(&display, &flushed, 1, &token) == 0);
  assert(screen[4 * WIDTH + 8] == (31u | 0x8000u));
  /* The fast path widens the column to its word, so column 9 converts the surface's own pixel
   * (opaque black); pixels outside the widened word keep what the screen had. */
  assert(screen[4 * WIDTH + 9] == 0x8000u && screen[4 * WIDTH + 10] == 0 && screen[0] == 0);
  assert(api->wait(&display, token + 1) != 0);
  assert(api->wait(&display, token) == 0);
  /* Another frame can be acquired once the flush has been waited on. */
  assert(api->acquire(&display, &region, &target) == 0);

  /* A display with no screen converts nothing: the host's pixels stay. */
  pocket_dsi_display bottom;
  pocket_dsi_display_init(&bottom, POCKET_DISPLAY_ROLE_AUXILIARY, WIDTH, HEIGHT, NULL, pixels, 2);
  pocket_rect bottom_region = {sizeof bottom_region, 0, 0, WIDTH, HEIGHT};
  pocket_target bottom_target = {.struct_size = sizeof bottom_target};
  assert(api->acquire(&bottom, &bottom_region, &bottom_target) == 0);
  pocket_rect bottom_flush = {sizeof bottom_flush, 0, 0, WIDTH, HEIGHT};
  assert(api->flush(&bottom, &bottom_flush, 1, &token) == 0);
  assert(api->wait(&bottom, token) == 0);
  assert(screen[4 * WIDTH + 8] == (31u | 0x8000u));
}

static void check_keys(void) {
  struct { uint32_t key, button; } pairs[] = {
    {POCKET_DSI_KEY_A, POCKET_BUTTON_CIRCLE}, {POCKET_DSI_KEY_B, POCKET_BUTTON_CROSS},
    {POCKET_DSI_KEY_X, POCKET_BUTTON_TRIANGLE}, {POCKET_DSI_KEY_Y, POCKET_BUTTON_SQUARE},
    {POCKET_DSI_KEY_L, POCKET_BUTTON_LTRIGGER}, {POCKET_DSI_KEY_R, POCKET_BUTTON_RTRIGGER},
    {POCKET_DSI_KEY_START, POCKET_BUTTON_START}, {POCKET_DSI_KEY_SELECT, POCKET_BUTTON_SELECT},
    {POCKET_DSI_KEY_UP, POCKET_BUTTON_UP}, {POCKET_DSI_KEY_DOWN, POCKET_BUTTON_DOWN},
    {POCKET_DSI_KEY_LEFT, POCKET_BUTTON_LEFT}, {POCKET_DSI_KEY_RIGHT, POCKET_BUTTON_RIGHT},
  };
  uint32_t all = 0, all_buttons = 0;
  for (unsigned i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
    assert(pocket_dsi_buttons_from_keys(pairs[i].key) == pairs[i].button);
    all |= pairs[i].key;
    all_buttons |= pairs[i].button;
  }
  assert(pocket_dsi_buttons_from_keys(all) == all_buttons);
  /* Keys with no contract button (touch, and the unused bits) map to nothing. */
  assert(pocket_dsi_buttons_from_keys(POCKET_DSI_KEY_TOUCH) == 0);
  assert(pocket_dsi_buttons_from_keys(0xf000u) == 0);
  assert(pocket_dsi_buttons_from_keys(0) == 0);
}

static void check_touch(void) {
  assert(pocket_dsi_touch_pack(0, 0) == 0);
  assert(pocket_dsi_touch_pack(255, 191) == ((191u << 9) | 255u));
  assert(pocket_dsi_touch_pack(511, 511) == ((511u << 9) | 511u));
  /* Coordinates beyond nine bits are masked, not carried into each other. */
  assert(pocket_dsi_touch_pack(512, 0) == 0);
  assert(pocket_dsi_touch_pack(0x3ff, 0) == 0x1ff);

  pocket_dsi_input_source input = {0};
  uint32_t touch = pocket_dsi_touch_pack(100, 50);
  pocket_dsi_input_source_set(&input, POCKET_BUTTON_CROSS, &touch, 1);
  assert(input.buttons == POCKET_BUTTON_CROSS && input.contact_count == 1);
  assert(input.contacts[0].x == 100.0f && input.contacts[0].y == 50.0f && input.contacts[0].cancelled == 0);
  /* The DS has one contact: a second is not kept. */
  uint32_t two[2] = {touch, touch};
  pocket_dsi_input_source_set(&input, 0, two, 2);
  assert(input.contact_count == 1 && input.buttons == 0);
  pocket_dsi_input_source_set(&input, 0, NULL, 0);
  assert(input.contact_count == 0);
}

static void check_package_source(void) {
  static const uint8_t data[] = {1, 2, 3, 4, 5, 6, 7, 8};
  pocket_dsi_memory_source source = {.bytes = data, .length = sizeof data};
  const pocket_package_source_v1 *api = pocket_dsi_memory_source_vtable();
  size_t length = 0;
  assert(api->length(&source, &length) == POCKET_STATUS_OK && length == sizeof data);
  uint8_t out[16];
  size_t read = 0;
  assert(api->range(&source, 2, out, sizeof out, &read) == POCKET_STATUS_OK && read == 6);
  assert(memcmp(out, data + 2, 6) == 0);
  /* An offset past the end is refused; one at the end reads nothing. */
  assert(api->range(&source, sizeof data + 1, out, sizeof out, &read) != POCKET_STATUS_OK);
  assert(api->range(&source, sizeof data, out, sizeof out, &read) == POCKET_STATUS_OK && read == 0);
}

static void check_empty_slot(void) {
  const uint8_t *bytes = NULL;
  size_t length = 0;
  /* The ROM's slot is empty until the repack writes a bundle into it. */
  assert(pocket_dsi_bundle_view(&bytes, &length) == 0);
  assert(bytes == NULL && length == 0);
}

int main(void) {
  check_present(1000, WIDTH, HEIGHT, 0);
  check_present(2000, WIDTH, HEIGHT, 1);
  check_present(3000, 5, 7, 2);
  check_present_edges();
  check_display();
  check_keys();
  check_touch();
  check_package_source();
  check_empty_slot();
  puts("dsi units passed");
  return 0;
}

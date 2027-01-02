/* RGB565 to the DS's 15-bit pixels. The fast path converts two pixels per 32-bit word and needs
 * word-aligned buffers and an even width; anything else takes the per-pixel path, which computes
 * the same values. */
#include "present.h"
#include <stdbool.h>
#include <stddef.h>

/* One RGB565 pixel as an opaque 15-bit pixel: red's top five bits to 0..4, green's top five (of six)
 * to 5..9, blue's five to 10..14, bit 15 set. */
static inline uint16_t rgb15_from_565(uint32_t v) {
  return (uint16_t)(((v >> 11) & 0x1fu) | ((v >> 1) & 0x3e0u) | ((v << 10) & 0x7c00u) | 0x8000u);
}

static int32_t clamp_to(int32_t value, uint32_t limit) {
  if (value < 0) return 0;
  return (uint32_t)value > limit ? (int32_t)limit : value;
}

POCKET_DSI_FAST void pocket_dsi_present(uint16_t *screen, const uint8_t *rgb565,
  uint32_t stride, uint32_t width, uint32_t height, const int32_t rect[4]) {
  if (!screen || !rgb565 || !rect) return;
  int32_t x0 = clamp_to(rect[0], width), y0 = clamp_to(rect[1], height);
  int32_t x1 = clamp_to(rect[2], width), y1 = clamp_to(rect[3], height);
  if (x0 >= x1 || y0 >= y1) return;
  bool aligned = !(((uintptr_t)rgb565 | (uintptr_t)screen | stride) & 3) && !(width & 1);
  if (!aligned) {
    for (int32_t y = y0; y < y1; y++)
      for (int32_t x = x0; x < x1; x++) {
        const uint8_t *p = rgb565 + (size_t)y * stride + (size_t)x * 2;
        screen[(size_t)y * width + (size_t)x] = rgb15_from_565((uint32_t)p[0] | ((uint32_t)p[1] << 8));
      }
    return;
  }
  /* Whole words: the rectangle's columns widen to even bounds. */
  x0 &= ~1;
  x1 = (x1 + 1) & ~1;
  if (x1 > (int32_t)width) x1 = (int32_t)width;
  for (int32_t y = y0; y < y1; y++) {
    const uint32_t *src = (const uint32_t *)(rgb565 + (size_t)y * stride);
    uint32_t *dst = (uint32_t *)(screen + (size_t)y * width);
    for (int32_t x = x0; x < x1; x += 2) {
      uint32_t word = src[x >> 1];
      dst[x >> 1] = rgb15_from_565(word & 0xffffu) | ((uint32_t)rgb15_from_565(word >> 16) << 16);
    }
  }
}

/* SPDX-License-Identifier: MIT */
/* Check the committed frame pair and its packed bytes in wire order. */
#undef NDEBUG
#include <assert.h>
#include <string.h>

#include "epd_diff.h"
#include "tone.h"

#define WIDTH (DRIVE_SIDE * DRIVE_COLUMNS)
#define HEIGHT (DRIVE_SIDE * DRIVE_ROWS)
static diff_drive d;
static uint32_t bw[DRIVE_SIDE * DRIVE_ROWS], red[DRIVE_SIDE * DRIVE_ROWS];
typedef uint8_t plane[WIDTH][HEIGHT / 8];
static plane previous, next;

static void check_lut(void) {
  static const uint8_t selected[105] = {
      [10] = 0xa0, [20] = 0x50, [50] = 10, 10, 1, [100] = 255, 255, 255, 255, 255,
  };
  _Static_assert(sizeof(diff_image) == 48000, "one packed 480x800 plane");
  _Static_assert(sizeof(diff_lut) == sizeof(selected), "SSD1677 payload");
  assert(memcmp(selected, diff_lut, sizeof(selected)) == 0);
  for (unsigned code = 0; code < 4; ++code) {
    assert(diff_clear_lut[10 * code] == 0x66);
    assert(diff_clear_lut[50 + code] == 34);
  }
  assert(diff_clear_lut[55] == 1);
}

static void check_pair(void) {
  for (unsigned c = 0; c < DRIVE_COLUMNS; ++c) {
    diff_column(&d, c, bw, red);
    assert(memcmp(red, previous + c * DRIVE_SIDE, sizeof(red)) == 0);
    assert(memcmp(bw, next + c * DRIVE_SIDE, sizeof(bw)) == 0);
  }
}

static void finish(void) {
  check_pair();
  diff_complete(&d);
  memcpy(previous, next, sizeof(previous));
}

/* Each call replaces one block with a single black pixel or plain white. */
static void put(unsigned x, unsigned y, bool ink) {
  uint8_t strip[DRIVE_SIDE][DRIVE_SIDE][2] __attribute__((aligned(4))) = {0};
  for (unsigned i = 0; i < DRIVE_SIDE; ++i)
    for (unsigned j = 0; j < DRIVE_SIDE; ++j)
      strip[i][j][0] = 255;
  strip[y % DRIVE_SIDE][x % DRIVE_SIDE][0] = ink ? 0 : 255;
  drive_content block;
  tone_binary(&strip[0][0][0], sizeof(strip[0]), &block);
  assert(!block.grays);
  diff_put(&d, y / DRIVE_SIDE, x / DRIVE_SIDE, &block);
}

int main(void) {
  check_lut();
  tone_init(false);
  memset(previous, 0xff, sizeof(previous));
  memset(next, 0xff, sizeof(next));
  diff_restart(&d);
  assert(!diff_prepare(&d));
  put(0, 0, true);
  assert(!diff_prepare(&d)); /* an uncommitted strip */
  put(479, 799, true);
  assert(diff_commit(&d) && diff_prepare(&d));
  next[0][0] = 0x7f;
  next[479][99] = 0xfe;
  /* Multiple commits and a partial frame during SPI/BUSY. */
  put(0, 0, false);
  assert(diff_commit(&d));
  put(322, 171, true);
  assert(diff_commit(&d));
  put(401, 32, true);
  finish(); /* the initial pair is immutable */
  assert(diff_prepare(&d));
  next[0][0] = 0xff;
  next[322][21] = 0xef;
  finish();
  assert(!diff_prepare(&d));
  assert(diff_commit(&d) && diff_prepare(&d));
  next[401][4] = 0x7f;
  finish();
  put(401, 32, true);
  assert(!diff_commit(&d) && !diff_prepare(&d));
  put(401, 32, false);
  assert(diff_commit(&d));
  put(401, 32, true);
  assert(diff_commit(&d) && !diff_prepare(&d)); /* canceled before BUSY ended */

  put(479, 799, false);
  assert(diff_commit(&d) && diff_prepare(&d));
  next[479][99] = 0xff;
  check_pair(); /* timeout, no completion */
  put(44, 303, true);
  assert(diff_commit(&d));
  next[44][37] = 0xfe;
  put(0, 0, true); /* still being drawn at the reset */
  diff_restart(&d);
  memset(previous, 0xff, sizeof(previous));
  assert(diff_prepare(&d));
  finish();
  assert(diff_commit(&d) && diff_prepare(&d));
  next[0][0] = 0x7f;
  finish();

  static plane app;
  memcpy(app, next, sizeof(app));
  diff_chart(&d);
  /* Read the chart back in wire order. Each 4x4 tile in a patch should
   * have the patch's density, including the white band at the bottom. */
  static const unsigned ink[16] = {16, 15, 14, 13, 12, 11, 10, 9, 7, 6, 5, 4, 3, 2, 1, 0};
  for (unsigned c = 0; c < DRIVE_COLUMNS; ++c) {
    diff_column(&d, c, bw, red);
    memcpy(next + c * DRIVE_SIDE, bw, sizeof(bw));
    for (unsigned x = 0; x < DRIVE_SIDE; x += 4) {
      for (unsigned y = 0; y < HEIGHT; y += 4) {
        const unsigned patch = y < 768 ? y / 256 * 5 + c / 3 : 15;
        unsigned count = 0;
        for (unsigned i = x; i < x + 4; ++i)
          for (unsigned j = y; j < y + 4; ++j) {
            const uint8_t byte = next[c * DRIVE_SIDE + i][j / 8];
            count += (byte & (0x80u >> (j % 8))) == 0;
          }
        assert(count == ink[patch]);
      }
    }
  }
  finish();
  assert(diff_blank(&d));
  memset(next, 0xff, sizeof(next));
  finish();
  assert(!diff_blank(&d));
  diff_restart(&d);
  memcpy(next, app, sizeof(app));
  assert(diff_prepare(&d));
  finish();
  assert(!diff_prepare(&d));
  return 0;
}

/* SPDX-License-Identifier: MIT */
#include "epd_diff.h"

#include <string.h>

/* SSD1677 0x32. The two RAM bits are old (0x26), new (0x24).
 * 00 and 11 stay at VSS in every phase, including the final frame. */
const uint8_t diff_lut[DRIVE_LUT_BYTES] = {
    [10] = 0xa0, /* 01: white, white, VSS */
    [20] = 0x50, /* 10: black, black, VSS */
    [50] = DIFF_FRAMES / 2, DIFF_FRAMES / 2, 1,
    [100] = 0xff, 0xff, 0xff, 0xff, 0xff,
};

/* Unknown image at reset. All four selectors end on white. */
const uint8_t diff_clear_lut[DRIVE_LUT_BYTES] = {
    [0] = 0x66, [10] = 0x66, [20] = 0x66, [30] = 0x66,
    [50] = 34, 34, 34, 34, 0, 1,
    [100] = 0xff, 0xff, 0xff, 0xff, 0xff,
};

void diff_put(diff_drive *d, unsigned row, unsigned column, const drive_content *block) {
  uint32_t *const dst = d->drawing.black[row][column];
  if (memcmp(dst, block->black, sizeof(block->black)) == 0)
    return;
  memcpy(dst, block->black, sizeof(block->black));
  d->dirty[row] |= 1u << column;
}

bool diff_commit(diff_drive *d) {
  bool changed = false;
  for (unsigned r = 0; r < DRIVE_ROWS; ++r) {
    for (uint32_t bits = d->dirty[r]; bits; bits &= bits - 1u) {
      const unsigned c = (unsigned)__builtin_ctz(bits);
      memcpy(d->latest.black[r][c], d->drawing.black[r][c], sizeof(d->drawing.black[r][c]));
      changed = true;
    }
    d->dirty[r] = 0;
  }
  d->pending |= changed;
  return changed;
}

bool diff_prepare(diff_drive *d) {
  if (!d->pending)
    return false;
  d->pending = false;
  if (memcmp(&d->latest, &d->pair[d->front], sizeof(diff_image)) == 0)
    return false;
  memcpy(&d->pair[d->front ^ 1u], &d->latest, sizeof(diff_image));
  return true;
}

/* A clean returns the last displayed image to white before the balanced
 * clear. Never use or overwrite the application's pending image for this. */
bool diff_blank(diff_drive *d) {
  diff_image *const blank = &d->pair[d->front ^ 1u];
  memset(blank, 0, sizeof(*blank));
  return memcmp(&d->pair[d->front], blank, sizeof(*blank)) != 0;
}

/* Sixteen ordered dot densities, from black to white, in the same three
 * rows of five patches and final white band as the grayscale chart. */
void diff_chart(diff_drive *d) {
  static const uint8_t order[4][4] = {
      {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  diff_image *const chart = &d->pair[d->front ^ 1u];
  for (unsigned r = 0; r < DRIVE_ROWS; ++r)
    for (unsigned c = 0; c < DRIVE_COLUMNS; ++c) {
      const unsigned level = r < 24u ? r / 8u * 5u + c / 3u : 15u;
      for (unsigned x = 0; x < DRIVE_SIDE; ++x) {
        uint32_t bits = 0;
        for (unsigned y = 0; y < 4; ++y)
          if (order[y][x % 4u] >= (level * 16u + 7u) / 15u)
            bits |= 0x11111111u << (3u - y);
        chart->black[r][c][x] = bits;
      }
    }
}

void diff_column(const diff_drive *d, unsigned column, uint32_t *bw, uint32_t *red) {
  for (unsigned x = 0; x < DRIVE_SIDE; ++x) {
    for (unsigned r = 0; r < DRIVE_ROWS; ++r) {
      *red++ = ~d->pair[d->front].black[r][column][x];
      *bw++ = ~d->pair[d->front ^ 1u].black[r][column][x];
    }
  }
}

void diff_complete(diff_drive *d) { d->front ^= 1u; }

void diff_restart(diff_drive *d) {
  /* A clear, including recovery from a failed scan, invalidates the previous
   * image but leaves every committed update available for the next scan. */
  memset(&d->pair[d->front], 0, sizeof(diff_image));
  d->pending = true;
}

/* SPDX-License-Identifier: MIT */
/* Checks the Paper Mono's conversion of Gray8Class pixels to panel blocks. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "tone.h"

static uint32_t pixels[32][240 / 2 * 2];
static m5_papermono_epd_block block;

static void set(unsigned x, unsigned y, unsigned gray, unsigned class) {
  uint8_t *const p = (uint8_t *)pixels[y] + 2 * x;
  p[0] = (uint8_t)gray;
  p[1] = (uint8_t)class;
}

static void fill(unsigned gray, unsigned class) {
  for (unsigned y = 0; y < 32; ++y)
    for (unsigned x = 0; x < 480; ++x)
      set(x, y, gray, class);
}

static unsigned bit(const uint32_t words[32], unsigned x, unsigned y) {
  return words[x] >> (y ^ 7) & 1u;
}

/* 0 white, 15 black. */
static unsigned ink(unsigned x, unsigned y) {
  unsigned n = 0;
  if (block.grays == 0)
    return 15 * bit(block.black, x, y);
  for (unsigned p = 0; p < 4; ++p)
    n |= bit(block.tone[p], x, y) << p;
  return n;
}

static void convert(void) {
  tone_block((const uint8_t *)pixels, sizeof(pixels[0]), &block);
  m5_papermono_epd_block binary;
  tone_binary((const uint8_t *)pixels, sizeof(pixels[0]), &binary);
  assert(binary.grays == 0 && memcmp(binary.black, block.black, sizeof(block.black)) == 0);
  unsigned grays = 0;
  for (unsigned y = 0; y < 32; ++y)
    for (unsigned x = 0; x < 32; ++x) {
      const unsigned n = ink(x, y);
      grays += n != 0 && n != 15;
      /* A pixel that has no gray is white or black for good. */
      if (n == 0 || n == 15)
        assert(bit(block.black, x, y) == (n == 15));
    }
  assert((block.grays != 0) == (grays != 0));
}

int main(void) {
  tone_init(false);

  /* Orientation: one pixel, anywhere, black or gray. */
  for (unsigned at = 0; at < 1024; at += 37)
    for (unsigned gray = 0; gray <= 0x55; gray += 0x55) {
      fill(255, TONE_AREA);
      set(at % 32, at / 32, gray, TONE_EDGE);
      convert();
      for (unsigned y = 0; y < 32; ++y)
        for (unsigned x = 0; x < 32; ++x)
          assert(ink(x, y) == (y * 32 + x == at ? (gray == 0 ? 15u : M5_PAPERMONO_EPD_DARK) : 0u));
    }

  /* Neighbors do not disturb each other: every tone in one block. */
  for (unsigned y = 0; y < 32; ++y)
    for (unsigned x = 0; x < 480; ++x)
      set(x, y, (x * 7 + y * 3) % 16 * 17, TONE_AREA);
  convert();
  for (unsigned y = 0; y < 32; ++y)
    for (unsigned x = 0; x < 32; ++x)
      assert(ink(x, y) == 15 - (x * 7 + y * 3) % 16);

  /* Areas: the nearest of 16 tones without a pattern when still, and a pattern
   * whose ink falls from black to white while moving. */
  double last_moving = 2;
  for (unsigned gray = 0; gray < 256; ++gray) {
    fill(gray, TONE_AREA);
    convert();
    double moving = 0;
    for (unsigned y = 0; y < 32; ++y)
      for (unsigned x = 0; x < 32; ++x) {
        const int off = 255 - (int)gray - 17 * (int)ink(x, y);
        assert(off >= -8 && off <= 8 && ink(x, y) == ink(0, 0));
        moving += bit(block.black, x, y) / 1024.0;
      }
    assert(moving <= last_moving + 1e-9);
    if (gray == 0x80)
      assert(moving > 0.5 && moving < 0.8); /* half way to the eye is mostly ink */
    last_moving = moving;
  }

  /* Text: no pattern, and only the four tones of one scan. */
  for (unsigned class = TONE_EDGE; class <= TONE_LIGHT_INK; ++class)
    for (unsigned gray = 0; gray < 256; ++gray) {
      fill(gray, class);
      convert();
      const int off = 255 - (int)gray - 17 * (int)ink(0, 0);
      assert(ink(0, 0) == 0 || ink(0, 0) == 15 || ink(0, 0) == M5_PAPERMONO_EPD_LIGHT ||
             ink(0, 0) == M5_PAPERMONO_EPD_DARK);
      assert(off >= -60 && off <= 60);
      for (unsigned i = 1; i < 1024; ++i)
        assert(ink(i % 32, i / 32) == ink(0, 0) &&
               bit(block.black, i % 32, i / 32) == bit(block.black, 0, 0));
      if (gray == 0x80)
        assert(bit(block.black, 0, 0) == (class == TONE_DARK_INK));
    }

  /* The same four for areas. */
  tone_init(true);
  for (unsigned gray = 0; gray < 256; ++gray) {
    fill(gray, TONE_AREA);
    convert();
    assert((ink(0, 0) == 0 || ink(0, 0) == 15 || ink(0, 0) == M5_PAPERMONO_EPD_LIGHT ||
            ink(0, 0) == M5_PAPERMONO_EPD_DARK) && ink(0, 0) == ink(17, 9));
  }
  puts("ok");
  return 0;
}

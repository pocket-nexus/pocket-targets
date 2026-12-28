/* SPDX-License-Identifier: MIT */
#include "tone.h"

#include <math.h>
#include <string.h>

#define SIDE M5_PAPERMONO_EPD_SIDE
#define ORDERS 64u /* thresholds of the pattern, 0 to 63 */

/* The darkest and the brightest the panel shows are not black and white: black
 * reflects 0.07 of the light that white does. The grays between 0 and 255 are
 * even steps to the eye from the one to the other. */
#define BLACK_REFLECTANCE 0.07f
#define GAMMA 2.2f

/* Grays of an area that are plain black or white while something moves. The
 * pattern of a tone near them has single pixels that attract attention. */
#define PLAIN_BLACK_END 32u
#define PLAIN_WHITE_FIRST 224u
/* Grays from which the other classes are white while something moves: an edge
 * from one half on, dark ink only at the gray of white, light ink from the first
 * gray after black. Thin strokes keep their width that way. */
#define EDGE_WHITE_FIRST 0x80u
#define DARK_INK_WHITE_FIRST 0xf7u
#define LIGHT_INK_WHITE_FIRST 0x09u

/* Per class and gray. A pixel is black while moving where `black` is above the
 * threshold of its position. When still it is `ink`, without a pattern. */
typedef struct {
  uint8_t black, ink;
} tone;
static tone tones[4][256];
static uint8_t thresholds[8][8];
/* Bit p of an ink in bit 8 * p. */
static uint32_t planes_of[M5_PAPERMONO_EPD_TONES];

/* The share of pixels that have to be black for a gray of an area. */
static float ink_of_area(unsigned gray) {
  const float darkest = powf(BLACK_REFLECTANCE, 1.0f / GAMMA);
  const float shown = powf(darkest + (1.0f - darkest) * (float)gray / 255.0f, GAMMA);
  return (1.0f - shown) / (1.0f - BLACK_REFLECTANCE);
}

static unsigned share(float value) {
  const int n = (int)lroundf(value * (float)ORDERS);
  return n < 0 ? 0u : n > (int)ORDERS ? ORDERS : (unsigned)n;
}

/* The nearest of 16 tones, or of the four that take one scan. */
static unsigned ink_of(unsigned gray, bool four) {
  static const uint8_t inks[4] = {0, M5_PAPERMONO_EPD_LIGHT, M5_PAPERMONO_EPD_DARK,
                                  M5_PAPERMONO_EPD_TONES - 1u};
  const unsigned dark = 255u - gray;
  if (!four)
    return (dark + 8u) / 17u;
  unsigned i = 0;
  while (i < 3u && 2u * dark > 17u * (inks[i] + inks[i + 1u]))
    ++i;
  return inks[i];
}

void tone_init(bool four) {
  for (unsigned ink = 0; ink < M5_PAPERMONO_EPD_TONES; ++ink)
    planes_of[ink] = (ink & 1u) | (ink >> 1 & 1u) << 8 | (ink >> 2 & 1u) << 16 | (ink >> 3) << 24;
  for (unsigned y = 0; y < 8u; ++y)
    for (unsigned x = 0; x < 8u; ++x) {
      /* Bayer: interleave the bits of x ^ y and y, lowest bit first. */
      unsigned order = 0;
      for (unsigned bit = 0; bit < 3u; ++bit)
        order = order << 2 | ((x ^ y) >> bit & 1u) << 1 | (y >> bit & 1u);
      thresholds[y][x] = (uint8_t)order;
    }
  static const unsigned white_first[4] = {[TONE_EDGE] = EDGE_WHITE_FIRST,
                                          [TONE_DARK_INK] = DARK_INK_WHITE_FIRST,
                                          [TONE_LIGHT_INK] = LIGHT_INK_WHITE_FIRST};
  for (unsigned gray = 0; gray < 256u; ++gray) {
    const unsigned black = gray < PLAIN_BLACK_END      ? ORDERS
                           : gray >= PLAIN_WHITE_FIRST ? 0u
                                                       : share(ink_of_area(gray));
    tones[TONE_AREA][gray] = (tone){.black = (uint8_t)black, .ink = (uint8_t)ink_of(gray, four)};
    /* Text and edges have no pattern while moving, and develop in one scan. */
    for (unsigned class = TONE_EDGE; class <= TONE_LIGHT_INK; ++class)
      tones[class][gray] = (tone){.black = gray < white_first[class] ? ORDERS : 0u,
                                  .ink = (uint8_t)ink_of(gray, true)};
  }
}

/* Exchange the bits of `mask` << `step` in a with those of `mask` in b. */
#define EXCHANGE(a, b, step, mask)                                                                 \
  do {                                                                                             \
    const uint32_t other = ((a) >> (step) ^ (b)) & (mask);                                         \
    (a) ^= other << (step);                                                                        \
    (b) ^= other;                                                                                  \
  } while (0)

/* Bit i of word j becomes bit j of word i. */
static void transpose(uint32_t at[SIDE]) {
  uint32_t mask = 0x0000ffffu;
  for (unsigned step = 16; step != 0u; step >>= 1, mask ^= mask << step)
    for (unsigned i = 0; i < SIDE; i = (i + step + 1u) & ~step)
      EXCHANGE(at[i], at[i + step], step, mask);
}

static inline __attribute__((always_inline)) void
convert(const uint8_t *pixels, size_t stride, m5_papermono_epd_block *out, bool binary) {
  /* Two white pixels of an area: most of a page. */
  const uint32_t paper = 0x00ff00ffu | (uint32_t)TONE_AREA * 0x01000100u;
  const unsigned last = M5_PAPERMONO_EPD_TONES - 1u;
  uint32_t any = 0, grays = 0;
  for (unsigned y = 0; y < SIDE; ++y, pixels += stride) {
    const uint8_t *const limits = thresholds[y & 7u];
    const uint32_t *const pairs = (const uint32_t *)(const void *)pixels;
    uint32_t black = 0, inks[4] = {0}; /* of eight pixels each, a byte per plane */
    for (unsigned x = 0; x < SIDE; x += 2u) {
      const uint32_t pair = pairs[x / 2u];
      if (pair == paper)
        continue;
      for (unsigned i = 0; i < 2u; ++i) {
        const unsigned value = pair >> 16u * i & 0xffffu, at = x + i;
        const tone *const t = &tones[value >> 8 & 3u][value & 0xffu];
        const unsigned ink = t->ink;
        /* A pixel that is white or black when still is so while moving. */
        const unsigned dark = ink == last || (ink != 0u && t->black > limits[at & 7u]);
        black |= dark << at;
        if (!binary) {
          inks[at / 8u] |= planes_of[ink] << (at & 7u);
          grays |= (ink != 0u) & (ink != last);
        }
      }
    }
    /* The panel's memory has the first of eight rows in the highest bit. */
    out->black[y ^ 7u] = black;
    for (unsigned p = 0; !binary && p < 4u; ++p)
      out->tone[p][y ^ 7u] = (inks[0] >> 8u * p & 0xffu) | (inks[1] >> 8u * p & 0xffu) << 8 |
                             (inks[2] >> 8u * p & 0xffu) << 16 | (inks[3] >> 8u * p & 0xffu) << 24;
    any |= black;
  }
  out->grays = grays;
  if ((any | grays) == 0u)
    return;
  transpose(out->black);
  if (grays == 0u)
    return;
  for (unsigned p = 0; p < 4u; ++p)
    transpose(out->tone[p]);
}

void tone_block(const uint8_t *pixels, size_t stride, m5_papermono_epd_block *out) {
  convert(pixels, stride, out, false);
}

void tone_binary(const uint8_t *pixels, size_t stride, m5_papermono_epd_block *out) {
  convert(pixels, stride, out, true);
}

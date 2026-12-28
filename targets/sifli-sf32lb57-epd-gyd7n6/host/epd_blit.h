/* SPDX-License-Identifier: MIT */
/* Rows of a luminance texture into Gray8Class pixels, drawn by the chip's 2D
 * engine (EPIC) in place of the rasterizer's loop: one texel per pixel, as it
 * is, with a palette or without one.
 *
 * The engine has no output of two bytes that are a gray and a class. It writes
 * RGB565, and a palette entry of red 0, green `gray >> 5` and blue `gray & 31`
 * is the 16-bit word whose low byte is the gray and whose high byte is the
 * class of an area color, 0. A palette entry of alpha 0 shows the pixel below,
 * which is the target itself, read as RGB565. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint8_t *pixels;        /* the first pixel: its gray, then its class */
  size_t stride;          /* bytes from one row of pixels to the next */
  uint32_t width, height; /* pixels */
  const uint8_t *texels;  /* the whole texture, in rows of `texel_width` bytes */
  size_t texel_bytes;
  uint32_t texel_width;
  uint32_t x, y; /* the texel of the first pixel */
  /* 256 entries of three equal grays and an alpha, or NULL: a texel is its gray. */
  const uint8_t *palette;
  /* Texels and a palette that keep their address and revision keep their bytes. */
  uint64_t revision;
} epd_blit_rows;

typedef struct {
  uint32_t drawn;    /* calls the engine drew */
  uint32_t declined; /* calls left to the rasterizer */
  uint32_t jobs;     /* runs of the engine */
  uint32_t pixels;
  uint32_t cycles; /* of the drawn calls, tables and cache lines included */
  uint32_t tables; /* palettes written to the engine */
  uint32_t cleans; /* textures written out of the data cache */
  uint32_t faults; /* runs that did not end */
} epd_blit_stats;

/* Rows of fewer pixels are faster in the rasterizer. */
#define EPD_BLIT_MIN_PIXELS 256u

/* Draws a pattern with the engine and compares it with what the rasterizer
 * writes. False: they differ or the engine did not end, and every call
 * declines. */
bool epd_blit_init(void);
/* Draw the rows. False: no pixel is written that the rasterizer would not
 * write with the same bytes, and the rasterizer draws the rows. */
bool epd_blit_draw(const epd_blit_rows *rows);
void epd_blit_stats_get(epd_blit_stats *out);

/* SPDX-License-Identifier: MIT */
/* Gray8Class pixels to what the panel shows: black and white while something
 * moves, 16 tones when it is still, text and edges 4. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "m5_papermono/epd_block.h"

/* PocketJS's POCKET_PIXEL_CLASS_*. */
enum { TONE_AREA, TONE_EDGE, TONE_DARK_INK, TONE_LIGHT_INK };

/* `four`: areas have 4 tones, too. They develop in one scan instead of two. */
void tone_init(bool four);

/* The 32 x 32 pixels at `pixels`, `stride` bytes from row to row; a pixel is its
 * gray, then its class. Both are aligned to four bytes. The block's position on
 * the screen is a multiple of 32 pixels in both directions. */
void tone_block(const uint8_t *pixels, size_t stride, m5_papermono_epd_block *out);
/* Same black bits, without generating any gray planes. */
void tone_binary(const uint8_t *pixels, size_t stride, m5_papermono_epd_block *out);

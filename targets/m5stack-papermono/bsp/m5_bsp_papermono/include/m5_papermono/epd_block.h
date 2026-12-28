/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* What the application shows in a block of 32 x 32 pixels. */
#pragma once

#include <stdint.h>

#define M5_PAPERMONO_EPD_SIDE 32u
#define M5_PAPERMONO_EPD_COLUMNS 15u /* 480 pixels */
#define M5_PAPERMONO_EPD_ROWS 25u    /* 800 pixels */

/* Ink from 0, white, to 15, black, in about even steps to the eye. The four of a 2-bit
 * picture take one scan to develop, the others two. */
#define M5_PAPERMONO_EPD_TONES 16u
#define M5_PAPERMONO_EPD_LIGHT 4u
#define M5_PAPERMONO_EPD_DARK 11u

/* Word x is the pixel column x of the block, from the left. Bit y ^ 7 of it is
 * pixel row y, from the top: the order of the controller's memory. */
typedef struct {
  uint32_t grays; /* 0: every pixel is white or black, and `tone` is not used */
  /* While the block changes, and for good where the pixel is white or black. */
  uint32_t black[M5_PAPERMONO_EPD_SIDE];
  /* When it is still: bit planes of the ink, lowest first. */
  uint32_t tone[4][M5_PAPERMONO_EPD_SIDE];
} m5_papermono_epd_block;

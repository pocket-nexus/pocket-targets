/* SPDX-License-Identifier: MIT */
/* What the application drew, one bit per pixel for its rail and one for its
 * class. Content that only moved is moved here instead of being rasterized and
 * converted again: a word holds 32 pixels of a screen column, so a vertical
 * scroll is a shift.
 *
 * The planes hold the pixels in the format of epd_tone.h: 32x32 blocks, a word
 * per gate row, which run against x. Coordinates are the portrait screen's. One
 * page, one thread. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define EPD_PAGE_WIDTH 684u
#define EPD_PAGE_HEIGHT 1216u
#define EPD_PAGE_SIDE 32u
#define EPD_PAGE_STRIPS (EPD_PAGE_HEIGHT / EPD_PAGE_SIDE)
#define EPD_PAGE_COLUMNS ((EPD_PAGE_WIDTH + EPD_PAGE_SIDE - 1u) / EPD_PAGE_SIDE)

/* About a block. The first three are the results of epd_tone_rails. A move may
 * leave a gray flag on a block that has lost its gray; drawing it clears that. */
#define EPD_PAGE_INK_GRAY 1u  /* text or an edge has a gray between the rails */
#define EPD_PAGE_AREA_GRAY 2u /* an area has one */
#define EPD_PAGE_DITHER 4u    /* and shows it as a pattern that is fixed to the screen */
#define EPD_PAGE_WHITE 8u     /* white area, all of it */

typedef struct {
  uint32_t rails[EPD_PAGE_STRIPS][EPD_PAGE_WIDTH];
  uint32_t area[EPD_PAGE_STRIPS][EPD_PAGE_WIDTH];
} epd_page;

typedef struct {
  unsigned x0, y0, x1, y1; /* the ends are exclusive */
} epd_page_rect;

/* White. `page` stays in use. */
void epd_page_init(epd_page *page);

/* A block was drawn. */
void epd_page_put(unsigned strip, unsigned column, const uint32_t rails[EPD_PAGE_SIDE],
                  const uint32_t area[EPD_PAGE_SIDE], unsigned flags);
void epd_page_put_white(unsigned strip, unsigned column);
/* Its pixels. Returns its flags. Pass NULL for area to copy only the rails. */
unsigned epd_page_get(unsigned strip, unsigned column, uint32_t rails[EPD_PAGE_SIDE],
                      uint32_t area[EPD_PAGE_SIDE]);

/* Would the moved pixels be the ones the application would draw there? Not when
 * a dither pattern would leave its place on the screen. */
bool epd_page_movable(const epd_page_rect *to, int dx, int dy);
/* Every pixel of `to` takes the value of the pixel at (-dx, -dy) from it. Both
 * rectangles lie on the screen. Adds the blocks that changed to `changed`: bit c
 * of a strip is column c. */
void epd_page_move(const epd_page_rect *to, int dx, int dy, uint32_t changed[EPD_PAGE_STRIPS]);

typedef struct {
  unsigned top, end, left, right; /* blocks; end and right are exclusive */
} epd_page_box;

/* Cover the requested blocks (bit c is column c) with up to capacity
 * disjoint rectangles. Use spare rectangles to skip empty columns. */
unsigned epd_page_cover(const uint32_t blocks[EPD_PAGE_STRIPS], epd_page_box *boxes,
                        unsigned capacity);

/* Remove incomplete groups of adjacent blocks from the set ready for gray.
 * Returns true when at least one whole group remains. */
bool epd_page_still(const uint32_t wants[EPD_PAGE_STRIPS], uint32_t ready[EPD_PAGE_STRIPS]);

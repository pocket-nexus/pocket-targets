/* SPDX-License-Identifier: MIT */
/* Requested rails, deferred erasures and the tags the lookup table sees. */
#include <assert.h>
#include <string.h>

#include "epd_page.h"
#include "epd_transition.h"

static const epd_stream_wave wave = {.black = 12, .white = 14, .pre = 2, .delay_max = 4};
static epd_page page;

static void timing(void) {
  for (unsigned phase = 0; phase < EPD_RING; ++phase) {
    for (unsigned delay = 0; delay <= wave.delay_max; ++delay) {
      const unsigned first = phase + 1u + delay;
      const epd_transition tags = epd_transition_tags(&wave, first);
      assert(tags.black == (first + 12u) % EPD_RING);
      assert(tags.white == EPD_TAG_WHITE + (first + 14u) % EPD_RING);
      assert(tags.from_black == EPD_TAG_WHITE + (first + 16u) % EPD_RING);
    }
  }
}

/* Each sequence of twelve requests on adjacent text and area pixels. */
static void sequences(void) {
  const uint32_t area = 0x33333333u;
  for (unsigned history = 0; history < (1u << 12); ++history) {
    uint32_t shown = UINT32_MAX, previous = UINT32_MAX, keep = 0;
    for (unsigned frame = 0; frame < 12; ++frame) {
      const uint32_t want = (history >> frame & 1u) ? 0xaaaaaaaa : 0x55555555;
      const uint32_t deferred = epd_defer_white(shown, want, keep, 0);
      shown = want & ~deferred;
      assert((shown & area) == (want & previous & area));
      assert((shown & ~area) == (want & ~area));
      keep = epd_keep_black(want, area);
      previous = want;
    }
    assert(!epd_defer_white(shown, previous, keep, 0));
  }
  /* A change of class on black affects the next erasure. */
  assert(!epd_defer_white(0, 0, UINT32_MAX, 0));
  assert(epd_defer_white(0, UINT32_MAX, epd_keep_black(0, area), 0) == area);
  assert(epd_defer_white(0, UINT32_MAX, UINT32_MAX, 0x80000001) == 0x7ffffffe);
}

/* A glyph and a solid bar move two pixels across a strip boundary, then
 * back. The vacated pixels all become white area. Only the bar may linger. */
static void scroll(void) {
  epd_page_init(&page);
  uint32_t fast[EPD_BLOCK], area[EPD_BLOCK], changed[EPD_PAGE_STRIPS] = {0};
  memset(fast, 0xff, sizeof(fast));
  memset(area, 0xff, sizeof(area));
  const unsigned text = 11, bar = 12;
  fast[text] = fast[bar] = area[text] = ~15u;
  const uint32_t old_text = epd_keep_black(fast[text], area[text]);
  const uint32_t old_bar = epd_keep_black(fast[bar], area[bar]);
  epd_page_put(2, 0, fast, area, 0);
  const epd_page_rect up = {.x0 = 0, .x1 = 32, .y0 = 32, .y1 = 96};
  epd_page_move(&up, 0, -2, changed);
  assert(changed[1] == 1u && changed[2] == 1u);
  epd_page_get(1, 0, fast, area);
  assert(fast[text] == 0x3fffffffu && fast[text] == fast[bar]);
  const uint32_t new_text = epd_keep_black(fast[text], area[text]);
  const uint32_t new_bar = epd_keep_black(fast[bar], area[bar]);
  epd_page_get(2, 0, fast, area);
  assert(fast[text] == ~3u && fast[text] == fast[bar]);
  assert((area[text] & 12u) == 12u && (area[bar] & 12u) == 12u);
  assert(epd_defer_white(~15u, fast[text], old_text, 0) == 0);
  assert(epd_defer_white(~15u, fast[bar], old_bar, 0) == 12u);

  const epd_page_rect down = {.x0 = 0, .x1 = 32, .y0 = 34, .y1 = 98};
  epd_page_move(&down, 0, 2, changed);
  epd_page_get(2, 0, fast, NULL);
  assert(fast[text] == ~15u && fast[text] == fast[bar]);
  epd_page_get(1, 0, fast, NULL);
  assert(fast[text] == UINT32_MAX && fast[bar] == UINT32_MAX);
  assert(epd_defer_white(0x3fffffffu, fast[text], new_text, 0) == 0);
  assert(epd_defer_white(0x3fffffffu, fast[bar], new_bar, 0) == 0xc0000000u);
}

int main(void) {
  timing();
  sequences();
  scroll();
  return 0;
}

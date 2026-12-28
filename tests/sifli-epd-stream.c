/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stddef.h>
#include <string.h>

#include "epd_stream.h"

static uint8_t state[EPD_PIXELS] __attribute__((aligned(64)));
static uint32_t target[EPD_HEIGHT * EPD_BLOCK_COLUMNS];
static const epd_stream_wave wave = {.black = 12, .white = 14, .pre = 2, .delay_max = 4};

static unsigned code(unsigned column) {
  return epd_stream_lut()[state[column]] & 3u;
}

/* A two-pixel stroke moves one pixel and reverses while the outgoing
 * pixel is already being erased. A solid pixel shares the same row. */
static void light_text(void) {
  uint32_t rails[EPD_BLOCK], area[EPD_BLOCK] = {8u};
  memset(rails, 0xff, sizeof(rails));
  epd_stream_init(&wave, state, target, 15);
  rails[0] = ~11u;
  assert(epd_stream_write_pending(0, 0, rails, NULL, false, 0, NULL, area) == EPD_WROTE);
  const uint8_t overlap = state[1];
  assert(epd_stream_begin());
  for (unsigned scan = 1; scan <= 23; ++scan) {
    /* Overlap keeps its original schedule. Both it and the area get
     * twelve black pulses, with just one hold on moving ink. */
    assert(state[1] == overlap);
    assert(code(1) == (scan == 2 || scan > 13 ? EPD_CODE_HOLD : EPD_CODE_BLACK));
    assert(code(3) == (scan > 12 ? EPD_CODE_HOLD : EPD_CODE_BLACK));
    if (scan == 6)
      assert(code(0) == EPD_CODE_WHITE);
    if (scan >= 7) {
      assert(code(0) == (scan == 8 || scan > 19 ? EPD_CODE_HOLD : EPD_CODE_BLACK));
      assert(code(2) == (scan <= 8 ? EPD_CODE_BLACK :
                         scan <= 22 ? EPD_CODE_WHITE : EPD_CODE_HOLD));
    }
    if (scan == 2) {
      assert(epd_stream_frame_done(false) == EPD_FRAME_REPEAT);
      assert(code(1) == EPD_CODE_HOLD);
    }
    if (scan == 3 || scan == 6) {
      rails[0] = scan == 3 ? ~14u : ~11u;
      assert(epd_stream_write_pending(0, 0, rails, NULL, false, 0, NULL, area) == EPD_WROTE);
    }
    assert(epd_stream_frame_done(true) == (scan < 23 ? EPD_FRAME_NEXT : EPD_FRAME_STOP));
    epd_stream_retire(20);
  }
  assert(epd_stream_quiet());
  for (unsigned i = 0; i < 4; ++i)
    assert(state[i] == (i == 2 ? EPD_REST_WHITE : EPD_REST_BLACK));
}

/* A queued ordinary stroke may already own the extended end tag. It must
 * neither start early nor miss its first pulse to lighten another stroke. */
static void delayed_black(void) {
  uint32_t rails[EPD_BLOCK], area[EPD_BLOCK] = {0};
  memset(rails, 0xff, sizeof(rails));
  rails[0] = ~1u;
  epd_stream_init(&wave, state, target, 15);
  assert(epd_stream_write(1, 0, rails, NULL, false, 1) == EPD_WROTE);
  assert(epd_stream_write_pending(0, 0, rails, NULL, false, 0, NULL, area) == EPD_WROTE);
  assert(epd_stream_begin());
  assert(code(0) == EPD_CODE_BLACK && code(EPD_BLOCK) == EPD_CODE_HOLD);
  for (unsigned i = 0; i < wave.black; ++i) {
    assert(epd_stream_frame_done(true) == EPD_FRAME_NEXT);
    assert(code(EPD_BLOCK) == EPD_CODE_BLACK);
  }
  while (epd_stream_frame_done(true) == EPD_FRAME_NEXT)
    epd_stream_retire(20);
  assert(!epd_stream_retire(20));
}

/* A stationary gray page starts moving. Mixed black and white strokes land
 * in the same words and reverse while their previous drives are still live. */
int main(void) {
  for (unsigned step = 0; step < EPD_RING; ++step)
    light_text();
  delayed_black();
  const unsigned block = 1, first = epd_block_first_row(block);
  for (unsigned level = 1; level <= EPD_CONVERGE_LEVELS; ++level) {
    uint32_t rails[EPD_BLOCK];
    epd_stream_init(&wave, state, target, (uint8_t)level);
    assert(epd_stream_has_gray(0, block));
    for (unsigned row = 0; row < EPD_BLOCK; ++row)
      rails[row] = 0xf0f0f0f0u ^ (0x12345678u << row);
    assert(epd_stream_write(0, block, rails, NULL, false, 0) == EPD_WROTE);
    assert(!epd_stream_has_gray(0, block));
    assert(epd_stream_begin());
    for (unsigned row = 0; row < EPD_BLOCK; ++row) {
      for (unsigned x = 0; x < EPD_BLOCK; ++x) {
        const uint8_t tag = state[(first + row) * EPD_WIDTH + x];
        const unsigned code = (rails[row] >> x & 1u) ? EPD_CODE_WHITE : EPD_CODE_BLACK;
        assert(epd_stream_lut()[tag] == EPD_LUT_ENTRY(code));
      }
    }
    for (unsigned step = 0; step < EPD_RING; ++step) {
      for (unsigned scan = 0; scan < 3; ++scan) {
        assert(epd_stream_frame_done(true) == EPD_FRAME_NEXT);
        epd_stream_retire(20);
      }
      for (unsigned row = 0; row < EPD_BLOCK; ++row)
        rails[row] ^= 1u << ((step + row) % EPD_BLOCK);
      assert(epd_stream_write(0, block, rails, NULL, false, 0) == EPD_WROTE);
    }
    /* A write during a scan starts on the next one. The scan at the
     * exclusive deadline holds the pixels before the panel stops. */
    for (unsigned scan = 0; scan < 1u + wave.white + wave.pre; ++scan) {
      assert(epd_stream_frame_done(true) == EPD_FRAME_NEXT);
      epd_stream_retire(20);
    }
    assert(epd_stream_frame_done(true) == EPD_FRAME_STOP);
    assert(!epd_stream_retire(20));
    assert(epd_stream_quiet());
    for (unsigned row = 0; row < EPD_BLOCK; ++row) {
      for (unsigned x = 0; x < EPD_BLOCK; ++x) {
        const unsigned rest = (rails[row] >> x & 1u) ? EPD_REST_WHITE : EPD_REST_BLACK;
        assert(state[(first + row) * EPD_WIDTH + x] == rest);
      }
    }
  }
  return 0;
}

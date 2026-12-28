/* SPDX-License-Identifier: MIT */
#include "epd_hold.h"

#include <string.h>

#include "epd_bytes.h"

#include "mem_section.h"
#define HOLD_CODE(name) L1_RET_CODE_SECT(epd_hold, name)

void epd_hold_init(epd_hold_block *blocks, unsigned count) {
  for (unsigned i = 0; i < count; ++i) {
    memset(blocks[i].shown, 0xff, sizeof(blocks[i].shown));
    memset(blocks[i].home, 0xff, sizeof(blocks[i].home));
    memset(blocks[i].solid, 0, sizeof(blocks[i].solid));
    memset(blocks[i].held, 0, sizeof(blocks[i].held));
    memset(blocks[i].since, 0, sizeof(blocks[i].since));
    blocks[i].changed = 0;
  }
}

/* The pixels of `among` whose time began at least `ticks` ago. */
static inline uint32_t older(const uint8_t *since, uint32_t among, uint8_t now, uint8_t ticks) {
  const uint32_t nows = EPD_REPEAT4(now), least = EPD_REPEAT4(ticks);
  uint32_t out = 0;
  while (among != 0u) {
    const unsigned i = (unsigned)__builtin_ctz(among) & ~3u;
    const uint32_t old = epd_at_least4(epd_sub4(nows, epd_load4(since + i)), least);
    out |= (old & among >> i) << i;
    among &= ~(15u << i);
  }
  return out;
}

static inline void stamp(uint8_t *since, uint32_t among, uint8_t now) {
  const uint32_t nows = EPD_REPEAT4(now);
  while (among != 0u) {
    const unsigned i = (unsigned)__builtin_ctz(among) & ~3u;
    const uint32_t four = among >> i & 15u, bytes = epd_spread4(four);
    epd_store4(since + i, four == 15u ? nows : (epd_load4(since + i) & ~bytes) | (nows & bytes));
    among &= ~(15u << i);
  }
}

/* The pixels of `among`, shown as `shown`, whose visit began long enough ago. */
static inline uint32_t since_both(const uint8_t *since, uint32_t among, uint32_t shown, uint8_t now,
                                  uint8_t black, uint8_t white) {
  return older(since, among & ~shown, now, black) | older(since, among & shown, now, white);
}

static inline uint32_t finished(const uint8_t *since, uint32_t among, uint32_t shown, uint8_t now) {
  return since_both(since, among, shown, now, EPD_HOLD_BLACK_TICKS, EPD_HOLD_WHITE_TICKS);
}

/* The visit is as old as one that ends after the longest wait. */
enum {
  BLACK_CUT = EPD_HOLD_BLACK_TICKS - EPD_HOLD_BLACK_LATE,
  WHITE_CUT = EPD_HOLD_WHITE_TICKS - EPD_HOLD_WHITE_LATE,
};

bool HOLD_CODE(epd_hold_draw)(epd_hold_block *block, unsigned rows, uint32_t fast[EPD_HOLD_SIDE],
                              const uint32_t area[EPD_HOLD_SIDE], uint32_t tick) {
  const uint8_t now = (uint8_t)tick;
  uint32_t holding = 0, sent = 0;
  for (unsigned row = 0; row < rows; ++row) {
    const uint32_t shown = block->shown[row], change = fast[row] ^ shown;
    const uint32_t solid = block->solid[row];
    uint8_t *const since = block->since + row * EPD_HOLD_SIDE;
    uint32_t home = block->home[row];
    /* A held pixel that is wanted at its rail again: the shape is back. */
    uint32_t held = block->held[row] & change;
    if (change == 0u) {
      const uint32_t covered = area[row] & ~solid;
      if (covered != 0u) {
        block->solid[row] = solid | covered;
        stamp(since, covered & (shown ^ home), now);
      }
      if (block->held[row] != 0u)
        block->held[row] = 0;
      continue;
    }
    const uint32_t fresh = change & ~held;
    /* On its way home: the pixel was not at home, for less than HOME_TICKS. */
    const uint32_t visit = fresh & (shown ^ home) & solid;
    uint32_t wait = 0;
    if (visit != 0u) {
      const uint32_t moved = older(since, visit, now, EPD_HOLD_HOME_TICKS);
      if (moved != 0u)
        block->home[row] = home ^= moved;
      wait = older(since, visit & ~moved, now, EPD_HOLD_VISIT_TICKS);
      wait &= ~finished(since, wait, shown, now);
      const uint32_t cut = wait & ~since_both(since, wait, shown, now, BLACK_CUT, WHITE_CUT);
      stamp(since, cut & ~shown, (uint8_t)(now - BLACK_CUT));
      stamp(since, cut & shown, (uint8_t)(now - WHITE_CUT));
    }
    const uint32_t pass = fresh & ~wait, next = shown ^ pass, kept = solid & ~pass;
    held |= wait;
    const uint32_t covered = area[row] & ~held;
    /* A visit begins. */
    stamp(since, covered & ~kept & (next ^ home), now);
    block->shown[row] = next;
    block->solid[row] = kept | covered;
    block->held[row] = held;
    holding |= held;
    sent |= pass;
    fast[row] = next;
  }
  if (sent != 0u)
    block->changed = tick;
  return holding != 0u;
}

bool HOLD_CODE(epd_hold_release)(epd_hold_block *block, unsigned rows,
                                 uint32_t change[EPD_HOLD_SIDE], uint32_t fast[EPD_HOLD_SIDE],
                                 uint32_t tick, bool *holding) {
  const uint8_t now = (uint8_t)tick;
  uint32_t any = 0, left = 0;
  for (unsigned row = 0; row < rows; ++row) {
    const uint8_t *const since = block->since + row * EPD_HOLD_SIDE;
    const uint32_t held = block->held[row];
    const uint32_t over = held == 0u ? 0u : finished(since, held, block->shown[row], now);
    block->shown[row] ^= over;
    block->solid[row] &= ~over;
    block->held[row] = held & ~over;
    change[row] = over;
    fast[row] = block->shown[row];
    any |= over;
    left |= held & ~over;
  }
  if (any != 0u)
    block->changed = tick;
  *holding = left != 0u;
  return any != 0u;
}

bool epd_hold_settle(epd_hold_block *block, unsigned rows, uint32_t tick) {
  const bool still = tick - block->changed >= EPD_HOLD_HOME_TICKS;
  uint32_t away = 0;
  for (unsigned row = 0; row < rows; ++row) {
    const uint32_t visit = block->shown[row] ^ block->home[row];
    if (visit == 0u)
      continue;
    const uint32_t timed = visit & block->solid[row];
    uint32_t moved = still ? visit & ~timed : 0u;
    moved |= older(block->since + row * EPD_HOLD_SIDE, timed & ~block->held[row], (uint8_t)tick,
                   EPD_HOLD_HOME_TICKS);
    if (moved != 0u)
      block->home[row] ^= moved;
    away |= visit ^ moved;
  }
  return away != 0u;
}

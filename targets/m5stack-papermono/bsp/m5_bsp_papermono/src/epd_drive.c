/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
#include "epd_drive.h"

#include <string.h>

/* The part of a scan in which a code drives: frames of 6.56 ms, then of 4.92 ms,
 * without a pause, because one makes the grays speckled. */
typedef struct {
  uint8_t slow, fast;
} window;
/* README.md, "Measuring the grays", says where these come from. */
static const window GRAY_WINDOWS[2][3] = {{{1, 2}, {0, 4}, {2, 6}}, {{1, 0}, {1, 1}, {1, 2}}};
#define CHARGE(slow, fast) ((slow) * DRIVE_SLOW_FRAME + (fast) * DRIVE_FRAME)
const uint8_t drive_gray_charge[2][4] = {{0, CHARGE(1, 2), CHARGE(0, 4), CHARGE(2, 6)},
                                         {0, CHARGE(1, 0), CHARGE(1, 1), CHARGE(1, 2)}};
/* By ink. Frames of the second scan do more than frames of the first, so the sum of
 * a pair does not say how light it is. From one ink to the next lighter one, a scan
 * gets longer and the other stays, or the second gets longer, or the sum grows by a
 * frame. 4, 11 and 12 are done after the first scan. */
const drive_gray drive_grays[DRIVE_INKS] = {
    [1] = {{3, 3}},  [2] = {{3, 2}},  [3] = {{3, 1}},  [4] = {{3, 0}},  [5] = {{2, 3}},
    [6] = {{1, 3}},  [7] = {{2, 2}},  [8] = {{1, 2}},  [9] = {{2, 1}},  [10] = {{1, 1}},
    [11] = {{2, 0}}, [12] = {{1, 0}}, [13] = {{0, 2}}, [14] = {{0, 1}},
};

_Static_assert(DRIVE_BLACK <= DRIVE_DEEP && DRIVE_LIMIT < 1u << DRIVE_BITS,
               "a charge has room for the limit");
_Static_assert(DRIVE_SHORT == 2u && DRIVE_LONG % 2u == 0u, "half a short pulse is one frame");

/* A long pulse pays off when writing the RAM takes long, too. Two planes of a
 * block are 256 bytes, 51 us at 40 MHz; a column costs 0.15 ms more. */
#define SHORT_BLOCKS 40u
#define SHORT_COLUMNS 8u

void drive_init(drive *d, drive_block *blocks) {
  memset(d, 0, sizeof(*d));
  d->blocks = blocks;
}

static void forget_grays(drive_block *b) {
  if (b->had_grays == 0u)
    return;
  memset(b->shown, 0, sizeof(b->shown));
  memset(b->half, 0, sizeof(b->half));
  memset(b->left_gray, 0, sizeof(b->left_gray));
  memset(b->via_white, 0, sizeof(b->via_white));
  b->had_grays = 0;
}

static void redraw_all(drive *d) {
  for (unsigned row = 0; row < DRIVE_ROWS; ++row) {
    d->moving[row] = d->unsettled[row] = (1u << DRIVE_COLUMNS) - 1u;
    d->settling[row] = d->half[row] = d->cleaning[row] = 0;
  }
  d->cleaning_black = d->shake = false;
  d->coarse = true;
}

void drive_restart(drive *d) {
  for (unsigned i = 0; i < DRIVE_ROWS * DRIVE_COLUMNS; ++i) {
    memset(d->blocks[i].charge, 0, sizeof(d->blocks[i].charge));
    forget_grays(&d->blocks[i]);
  }
  memset(d->written, 0, sizeof(d->written));
  redraw_all(d);
}

void drive_blank(drive *d, bool blank, uint32_t now) {
  d->blank = blank;
  redraw_all(d);
  /* The content comes back with its grays, without waiting for them. */
  d->last_change = now - DRIVE_STILL_MS;
  for (unsigned row = 0; row < DRIVE_ROWS; ++row)
    for (unsigned column = 0; column < DRIVE_COLUMNS; ++column)
      d->changed_at[row][column] = now - DRIVE_STILL_BESIDE_MS;
}

bool drive_put(drive *d, unsigned row, unsigned column, const drive_content *content) {
  drive_content *const at = &d->blocks[row * DRIVE_COLUMNS + column].content;
  if (at->grays == content->grays && memcmp(at->black, content->black, sizeof(at->black)) == 0 &&
      (content->grays == 0u || memcmp(at->tone, content->tone, sizeof(at->tone)) == 0))
    return false;
  /* The engine may read the block at the same time. A pixel it takes a mix of
   * old and new bits for is driven like any other, and the next scan, which
   * sees the bit below, corrects it. */
  if (content->grays != 0u)
    memcpy(at->tone, content->tone, sizeof(at->tone));
  memcpy(at->black, content->black, sizeof(at->black));
  at->grays = content->grays;
  atomic_fetch_or_explicit(&d->changed[row], 1u << column, memory_order_release);
  return true;
}

void drive_clean(drive *d) { atomic_store(&d->clean_all, true); }

/* ---- Planning ------------------------------------------------------------- */

static bool any_block(const uint32_t blocks[DRIVE_ROWS]) {
  uint32_t any = 0;
  for (unsigned row = 0; row < DRIVE_ROWS; ++row)
    any |= blocks[row];
  return any != 0u;
}

static bool any_common(const uint32_t a[DRIVE_ROWS], const uint32_t b[DRIVE_ROWS]) {
  uint32_t any = 0;
  for (unsigned row = 0; row < DRIVE_ROWS; ++row)
    any |= a[row] & b[row];
  return any != 0u;
}

static void take_changes(drive *d, uint32_t now) {
  for (unsigned row = 0; row < DRIVE_ROWS; ++row) {
    if (atomic_load_explicit(&d->changed[row], memory_order_relaxed) == 0u)
      continue;
    const uint32_t blocks = atomic_exchange_explicit(&d->changed[row], 0u, memory_order_acquire);
    d->last_change = now;
    d->moving[row] |= blocks;
    d->unsettled[row] |= blocks;
    d->settling[row] &= ~blocks;
    d->half[row] &= ~blocks;
    d->coarse = true;
    for (uint32_t left = blocks; left != 0u; left &= left - 1u) {
      const unsigned column = (unsigned)__builtin_ctz(left);
      d->changed_at[row][column] = now;
      if (d->changes[row][column] < UINT8_MAX)
        ++d->changes[row][column];
    }
  }
}

/* Milliseconds until a block has been still for `still`, and all of the screen for a
 * moment, or until it has been still for `beside`. */
static uint32_t due_in(const drive *d, unsigned row, unsigned column, uint32_t still,
                       uint32_t beside, uint32_t now) {
  const uint32_t age = now - d->changed_at[row][column], quiet = now - d->last_change;
  if (age >= beside)
    return 0;
  const uint32_t block = age < still ? still - age : 0u;
  const uint32_t others = quiet < DRIVE_STILL_MS ? DRIVE_STILL_MS - quiet : 0u;
  const uint32_t wait = block > others ? block : others;
  return wait < beside - age ? wait : beside - age;
}

static uint32_t settles_in(const drive *d, unsigned row, unsigned column, uint32_t now) {
  return due_in(d, row, column, DRIVE_STILL_MS, DRIVE_STILL_BESIDE_MS, now);
}

static uint32_t cleaned_in(const drive *d, unsigned row, unsigned column, uint32_t now) {
  return d->changes[row][column] < DRIVE_CLEAN_CHANGES
             ? UINT32_MAX
             : due_in(d, row, column, DRIVE_CLEAN_STILL_MS, DRIVE_CLEAN_BESIDE_MS, now);
}

static void begin_cleaning(drive *d, uint32_t now) {
  const bool all = atomic_exchange(&d->clean_all, false);
  bool due = all;
  for (unsigned row = 0; row < DRIVE_ROWS && !due; ++row)
    for (unsigned column = 0; column < DRIVE_COLUMNS && !due; ++column)
      due = cleaned_in(d, row, column, now) == 0u;
  if (!due)
    return;
  for (unsigned row = 0; row < DRIVE_ROWS; ++row) {
    for (unsigned column = 0; column < DRIVE_COLUMNS; ++column)
      if (all || (d->changes[row][column] >= DRIVE_CLEAN_CHANGES / 2u &&
                  now - d->changed_at[row][column] >= DRIVE_CLEAN_STILL_MS)) {
        d->cleaning[row] |= 1u << column;
        d->changes[row][column] = 0;
      }
    d->moving[row] |= d->cleaning[row];
    d->settling[row] &= ~d->cleaning[row];
  }
  d->cleaning_black = true;
  /* The controller takes nothing new during a shake, so blocks that are cleaned
   * by themselves, beside others that may move, go without. */
  d->shake = all;
  d->coarse = true;
}

/* True when the next scan is a shake. */
static bool go_on_cleaning(drive *d, uint32_t now) {
  if (any_common(d->moving, d->cleaning))
    return false;
  if (d->shake) {
    d->shake = false;
    return true;
  }
  for (unsigned row = 0; row < DRIVE_ROWS; ++row) {
    d->moving[row] |= d->cleaning[row];
    if (d->cleaning_black)
      continue;
    d->unsettled[row] |= d->cleaning[row];
    /* The content comes back at once, its grays included. */
    for (uint32_t left = d->cleaning[row]; left != 0u; left &= left - 1u)
      d->changed_at[row][(unsigned)__builtin_ctz(left)] = now - DRIVE_STILL_BESIDE_MS;
    d->cleaning[row] = 0;
  }
  d->cleaning_black = false;
  d->coarse = true;
  return false;
}

/* Blocks that have not changed for a while go on to deepen their black and to
 * develop their grays. A block may still be moving: beside content that is always
 * scanned with long pulses, the last frame of a pixel's way to white waits. */
static void begin_settling(drive *d, uint32_t now) {
  bool due = false;
  for (unsigned row = 0; row < DRIVE_ROWS && !due; ++row)
    for (uint32_t left = d->unsettled[row] & ~d->cleaning[row]; left != 0u && !due;
         left &= left - 1u)
      due = settles_in(d, row, (unsigned)__builtin_ctz(left), now) == 0u;
  if (!due)
    return;
  /* All that are still go together, so that they hold the others up once. */
  for (unsigned row = 0; row < DRIVE_ROWS; ++row)
    for (uint32_t left = d->unsettled[row] & ~d->cleaning[row]; left != 0u;
         left &= left - 1u) {
      const unsigned column = (unsigned)__builtin_ctz(left);
      if (now - d->changed_at[row][column] < DRIVE_STILL_MS)
        continue;
      d->settling[row] |= 1u << column;
      d->moving[row] |= 1u << column;
      d->coarse = true;
    }
}

/* The rows of every column from the first to the last block of `a` or `b`. */
static unsigned extent(const uint32_t a[DRIVE_ROWS], const uint32_t b[DRIVE_ROWS],
                       drive_scan *scan, unsigned *columns) {
  unsigned blocks = 0;
  *columns = 0;
  for (unsigned column = 0; column < DRIVE_COLUMNS; ++column) {
    unsigned first = DRIVE_ROWS, end = 0;
    for (unsigned row = 0; row < DRIVE_ROWS; ++row)
      if (((a[row] | b[row]) >> column & 1u) != 0u) {
        if (first == DRIVE_ROWS)
          first = row;
        end = row + 1u;
      }
    if (end == 0u)
      first = 0;
    scan->first[column] = (uint8_t)first;
    scan->end[column] = (uint8_t)end;
    blocks += end - first;
    *columns += end > first;
  }
  return blocks;
}

void drive_next(drive *d, uint32_t now, drive_scan *scan) {
  unsigned columns;
  take_changes(d, now);
  if (any_block(d->half)) {
    scan->kind = DRIVE_GRAYS_2;
    scan->frames = 0;
    (void)extent(d->half, d->written, scan, &columns);
    return;
  }
  if (any_block(d->cleaning)) {
    if (go_on_cleaning(d, now)) {
      *scan = (drive_scan){.kind = DRIVE_SHAKE};
      return;
    }
  } else if (!d->blank) {
    begin_cleaning(d, now);
  }

  if (any_block(d->settling) && !any_common(d->moving, d->settling)) {
    scan->kind = DRIVE_GRAYS;
    scan->frames = 0;
    (void)extent(d->settling, d->written, scan, &columns);
    return;
  }
  if (!d->blank && !any_block(d->settling))
    begin_settling(d, now);
  if (!any_block(d->moving)) {
    scan->kind = extent(d->moving, d->written, scan, &columns) != 0u ? DRIVE_ZERO : DRIVE_NONE;
    scan->frames = 0;
    return;
  }
  scan->kind = DRIVE_PULSE;
  const unsigned blocks = extent(d->moving, d->written, scan, &columns);
  const bool large = blocks > SHORT_BLOCKS || columns > SHORT_COLUMNS;
  const bool settling = any_block(d->settling);
  scan->frames = (large || settling) && d->coarse && !d->fine ? DRIVE_LONG : DRIVE_SHORT;
  d->coarse = d->fine = false;
}

uint32_t drive_idle_ms(const drive *d, uint32_t now) {
  uint32_t least = UINT32_MAX;
  for (unsigned row = 0; row < DRIVE_ROWS; ++row) {
    if ((d->moving[row] | d->cleaning[row] | d->settling[row] | d->half[row]) != 0u)
      return 0;
    for (uint32_t left = d->unsettled[row]; left != 0u; left &= left - 1u) {
      const uint32_t wait = settles_in(d, row, (unsigned)__builtin_ctz(left), now);
      least = wait < least ? wait : least;
    }
    for (unsigned column = 0; column < DRIVE_COLUMNS; ++column) {
      const uint32_t wait = cleaned_in(d, row, column, now);
      least = wait < least ? wait : least;
    }
  }
  return least;
}

/* ---- Pixels ----------------------------------------------------------------- */

/* 32 pixels at once. Bit p of `value` for all of them. */
#define SPREAD(value, p) (((value) >> (p) & 1u) != 0u ? UINT32_MAX : 0u)

/* charge >= value */
static inline __attribute__((always_inline)) uint32_t
at_least(const uint32_t c[DRIVE_BITS], unsigned value) {
  uint32_t result = UINT32_MAX; /* equal so far */
  for (unsigned p = 0; p < DRIVE_BITS; ++p)
    result = SPREAD(value, p) != 0u ? c[p] & result : c[p] | result;
  return result;
}

typedef struct {
  uint32_t driven;  /* pixels that get a voltage */
  uint32_t left;    /* pixels that need another pulse */
  uint32_t coarse;  /* those that a long one drives */
  uint32_t unsettled; /* pixels whose gray has not developed or whose black is not deep */
} outcome;

typedef enum { TO_CONTENT, TO_SETTLE, TO_BLACK, TO_WHITE } goal;

/* charge += add, modulo 1 << DRIVE_BITS */
static inline __attribute__((always_inline)) void add_to(uint32_t c[DRIVE_BITS],
                                                         const uint32_t add[DRIVE_BITS]) {
  uint32_t carry = 0;
  for (unsigned p = 0; p < DRIVE_BITS; ++p) {
    const uint32_t either = c[p] ^ add[p];
    const uint32_t both = c[p] & add[p];
    c[p] = either ^ carry;
    carry = both | (either & carry);
  }
}

static void no_drive(uint32_t *bw, uint32_t *red, unsigned stride) {
  for (unsigned j = 0; j < DRIVE_SIDE; ++j, bw += stride, red += stride)
    bw[0] = red[0] = 0;
}

/* `grays`: the content or the pixels have some, and `to` is TO_CONTENT or TO_SETTLE. */
static inline __attribute__((always_inline)) outcome
pulse_block(drive_block *b, goal to, unsigned frames, bool grays, uint32_t *bw, uint32_t *red,
            unsigned stride) {
  const unsigned whole = frames * DRIVE_FRAME, part = whole / 2u;
  outcome sum = {0};
  const uint32_t has = b->content.grays != 0u ? UINT32_MAX : 0u;
  uint32_t had = 0;
  for (unsigned j = 0; j < DRIVE_SIDE; ++j, bw += stride, red += stride) {
    uint32_t c[DRIVE_BITS];
    for (unsigned p = 0; p < DRIVE_BITS; ++p)
      c[p] = b->charge[p][j];
    uint32_t black = to == TO_BLACK ? UINT32_MAX : to == TO_WHITE ? 0u : b->content.black[j];
    uint32_t gray = 0, keep = 0, left_gray = 0, via_white = 0;
    if (grays) {
      uint32_t some = 0, all = UINT32_MAX, other = b->half[j], shown = 0;
      for (unsigned p = 0; p < 4u; ++p) {
        const uint32_t tone = b->content.tone[p][j] & has;
        some |= tone;
        all &= tone;
        other |= tone ^ b->shown[p][j];
        shown |= b->shown[p][j];
      }
      gray = some & ~all;
      keep = gray & ~other;
      for (unsigned p = 0; p < 4u; ++p)
        b->shown[p][j] &= keep;
      b->half[j] = 0;
      left_gray = b->left_gray[j] | (shown & ~keep);
      via_white = b->via_white[j] | (shown & ~keep & at_least(c, DRIVE_DEEP));
      had |= keep;
      if (to == TO_SETTLE)
        black |= gray;
    }

    const unsigned enough = to == TO_SETTLE ? DRIVE_DEEP : DRIVE_BLACK;
    const uint32_t push = black & ~keep & ~via_white &
                          ~(at_least(c, DRIVE_DEEP) | (at_least(c, enough) & ~left_gray));
    const uint32_t white = (~black | via_white) & ~keep;
    const uint32_t pull = white & at_least(c, whole);
    const uint32_t half = white & ~pull & at_least(c, part);
    bw[0] = push | half;
    red[0] = pull | half;
    sum.driven |= push | pull | half;

    uint32_t add[DRIVE_BITS];
    for (unsigned p = 0; p < DRIVE_BITS; ++p)
      add[p] = (push & SPREAD(whole, p)) | (pull & SPREAD(0u - whole, p)) |
               (half & SPREAD(0u - part, p));
    add_to(c, add);
    for (unsigned p = 0; p < DRIVE_BITS; ++p)
      b->charge[p][j] = c[p];

    /* A gray leaves thirds of a frame behind. They stay in the charge. */
    const uint32_t deep = at_least(c, DRIVE_DEEP), colored = at_least(c, DRIVE_FRAME);
    if (grays) {
      b->left_gray[j] = left_gray &= colored & ~deep;
      b->via_white[j] = via_white &= colored;
      had |= left_gray | via_white;
    }
    const uint32_t to_black =
        black & ~keep & (via_white | ~(deep | (at_least(c, enough) & ~left_gray)));
    const uint32_t to_white = white & colored;
    sum.left |= to_black | to_white;
    if (to == TO_CONTENT)
      sum.unsettled |= (gray & ~keep) | (black & ~keep & ~deep);
    sum.coarse |= to_black | (to_white & at_least(c, 2u * DRIVE_FRAME));
  }
  if (grays)
    b->had_grays = had;
  return sum;
}

/* The pixels that get a gray, `ink`, in one of its scans: their codes and charge. */
static inline __attribute__((always_inline)) uint32_t
gray_word(drive_block *b, unsigned j, const uint32_t ink[4], uint32_t gray, unsigned scan,
          uint32_t *bw, uint32_t *red) {
  uint32_t low = 0, high = 0;
  for (unsigned i = 1; i < DRIVE_INKS - 1u; ++i) {
    const unsigned code = drive_grays[i].code[scan];
    if (code == 0u)
      continue;
    uint32_t is = gray;
    for (unsigned p = 0; p < 4u; ++p)
      is &= ~(ink[p] ^ SPREAD(i, p));
    low |= is & SPREAD(code, 0);
    high |= is & SPREAD(code, 1);
  }
  *bw = low;
  *red = high;
  if ((low | high) == 0u)
    return 0;
  const uint32_t one = low & ~high, two = high & ~low, three = low & high;
  const uint8_t *const charge = drive_gray_charge[scan];
  uint32_t c[DRIVE_BITS], add[DRIVE_BITS];
  for (unsigned p = 0; p < DRIVE_BITS; ++p) {
    c[p] = b->charge[p][j];
    add[p] = (one & SPREAD(0u - charge[1], p)) | (two & SPREAD(0u - charge[2], p)) |
             (three & SPREAD(0u - charge[3], p));
  }
  add_to(c, add);
  for (unsigned p = 0; p < DRIVE_BITS; ++p)
    b->charge[p][j] = c[p];
  return low | high;
}

/* The first scan of a settling block: its pixels that have a gray to develop are
 * deep black. False when none of them needs the second scan. */
static __attribute__((noinline)) bool develop_block(drive_block *b, uint32_t *bw, uint32_t *red,
                                                    unsigned stride, uint32_t *driven) {
  if (b->content.grays == 0u) {
    no_drive(bw, red, stride);
    return false;
  }
  uint32_t any_half = 0;
  for (unsigned j = 0; j < DRIVE_SIDE; ++j, bw += stride, red += stride) {
    uint32_t c[DRIVE_BITS], ink[4], some = 0, all = UINT32_MAX;
    for (unsigned p = 0; p < 4u; ++p) {
      ink[p] = b->content.tone[p][j];
      some |= ink[p];
      all &= ink[p];
    }
    for (unsigned p = 0; p < DRIVE_BITS; ++p)
      c[p] = b->charge[p][j];
    /* A dark gray that stays may still have the charge of deep black. */
    uint32_t other = 0;
    for (unsigned p = 0; p < 4u; ++p)
      other |= ink[p] ^ b->shown[p][j];
    const uint32_t gray = some & ~all & other & at_least(c, DRIVE_DEEP) & ~b->via_white[j];
    if (gray == 0u) {
      bw[0] = red[0] = 0;
      continue;
    }
    *driven |= gray_word(b, j, ink, gray, 0, bw, red);
    uint32_t half = gray;
    for (unsigned i = 1; i < DRIVE_INKS - 1u; ++i)
      if (drive_grays[i].code[1] == 0u) {
        uint32_t is = gray;
        for (unsigned p = 0; p < 4u; ++p)
          is &= ~(ink[p] ^ SPREAD(i, p));
        half &= ~is;
      }
    for (unsigned p = 0; p < 4u; ++p)
      b->shown[p][j] = (b->shown[p][j] & ~gray) | (ink[p] & gray);
    b->half[j] = half;
    b->had_grays |= gray;
    any_half |= half;
  }
  return any_half != 0u;
}

/* The second scan goes by what the first one began, not by the content. */
static __attribute__((noinline)) uint32_t finish_block(drive_block *b, uint32_t *bw, uint32_t *red,
                                                       unsigned stride) {
  uint32_t driven = 0;
  for (unsigned j = 0; j < DRIVE_SIDE; ++j, bw += stride, red += stride) {
    const uint32_t ink[4] = {b->shown[0][j], b->shown[1][j], b->shown[2][j], b->shown[3][j]};
    driven |= gray_word(b, j, ink, b->half[j], 1, bw, red);
    b->half[j] = 0;
  }
  return driven;
}

/* `frames` and `grays` are constant in each copy of the loop. */
#define PULSE(name, frames, grays)                                                                 \
  static __attribute__((noinline)) outcome name(drive_block *b, goal to, uint32_t *bw,             \
                                                uint32_t *red, unsigned stride) {                  \
    return pulse_block(b, to, frames, grays, bw, red, stride);                                     \
  }
PULSE(pulse_long, DRIVE_LONG, false)
PULSE(pulse_short, DRIVE_SHORT, false)
PULSE(pulse_long_grays, DRIVE_LONG, true)
PULSE(pulse_short_grays, DRIVE_SHORT, true)

static outcome pulse(drive_block *b, goal to, unsigned frames, uint32_t *bw, uint32_t *red,
                     unsigned stride) {
  if ((to == TO_CONTENT || to == TO_SETTLE) && (b->content.grays | b->had_grays) != 0u)
    return frames == DRIVE_LONG ? pulse_long_grays(b, to, bw, red, stride)
                                : pulse_short_grays(b, to, bw, red, stride);
  forget_grays(b);
  return frames == DRIVE_LONG ? pulse_long(b, to, bw, red, stride)
                              : pulse_short(b, to, bw, red, stride);
}

bool drive_column(drive *d, const drive_scan *scan, unsigned column, uint32_t *bw,
                  uint32_t *red) {
  const unsigned stride = scan->end[column] - scan->first[column];
  const uint32_t bit = 1u << column;
  bool any = false;
  for (unsigned row = scan->first[column]; row < scan->end[column]; ++row, ++bw, ++red) {
    drive_block *const b = &d->blocks[row * DRIVE_COLUMNS + column];
    bool driven = false;
    if (scan->kind == DRIVE_GRAYS) {
      if ((d->settling[row] & bit) != 0u) {
        uint32_t pixels = 0;
        if (develop_block(b, bw, red, stride, &pixels))
          d->half[row] |= bit;
        driven = pixels != 0u;
        d->settling[row] &= ~bit;
        d->unsettled[row] &= ~bit;
      } else {
        no_drive(bw, red, stride);
      }
    } else if (scan->kind == DRIVE_GRAYS_2) {
      if ((d->half[row] & bit) != 0u) {
        driven = finish_block(b, bw, red, stride) != 0u;
        d->half[row] &= ~bit;
      } else {
        no_drive(bw, red, stride);
      }
    } else if ((d->moving[row] & bit) != 0u) {
      const goal to = d->blank ? TO_WHITE
                      : (d->cleaning[row] & bit) != 0u
                          ? (d->cleaning_black ? TO_BLACK : TO_WHITE)
                      : (d->settling[row] & bit) != 0u ? TO_SETTLE
                                                       : TO_CONTENT;
      const outcome o = pulse(b, to, scan->frames, bw, red, stride);
      driven = o.driven != 0u;
      d->coarse |= o.coarse != 0u;
      if (o.left == 0u)
        d->moving[row] &= ~bit;
      else if (o.coarse == 0u && to != TO_CONTENT)
        d->fine = true; /* the grays or the next color wait for it */
      if (to == TO_CONTENT && o.unsettled == 0u)
        d->unsettled[row] &= ~bit;
    } else {
      no_drive(bw, red, stride);
    }
    if (driven)
      d->written[row] |= bit;
    else
      d->written[row] &= ~bit;
    any |= driven;
  }
  return any;
}

/* ---- Waveforms ------------------------------------------------------------------- */

/* Source voltage codes, two bits per phase, phase A in the top bits. */
#define BLACK 1u /* VSH1 */
#define WHITE 2u /* VSL */
#define PHASES(a, b, c, d) (uint8_t)((a) << 6 | (b) << 4 | (c) << 2 | (d))

/* Byte 10 * code + group holds a group's phases, bytes 50 + 5 * group their
 * frames and the repeats, and bytes 100 to 104 the frame rate, 8 for 5 ms. */
static void waveform(uint8_t lut[DRIVE_LUT_BYTES], const uint8_t codes[4],
                     const uint8_t frames[4]) {
  memset(lut, 0, DRIVE_LUT_BYTES);
  for (unsigned code = 0; code < 4u; ++code)
    lut[10u * code] = codes[code];
  memcpy(lut + 50, frames, 4);
  memset(lut + 100, 0x88, 5);
}

void drive_waveform_steps(const uint8_t frames[3], bool white, uint8_t lut[DRIVE_LUT_BYTES]) {
  const unsigned v = white ? WHITE : BLACK;
  const uint8_t codes[4] = {0, PHASES(v, 0, 0, 0), PHASES(v, v, 0, 0), PHASES(v, v, v, 0)};
  const uint8_t phases[4] = {frames[0], (uint8_t)(frames[1] - frames[0]),
                             (uint8_t)(frames[2] - frames[1]), 1};
  waveform(lut, codes, phases);
}

static void sort3(uint8_t v[3]) {
  for (unsigned i = 0; i < 3u; ++i)
    for (unsigned j = 0; j < 2u; ++j)
      if (v[j] > v[j + 1u]) {
        const uint8_t more = v[j];
        v[j] = v[j + 1u];
        v[j + 1u] = more;
      }
}

/* Group 0 has the slow frames, which end together, and group 1 the fast ones, which
 * begin together. */
static void waveform_grays(const window w[3], uint8_t lut[DRIVE_LUT_BYTES]) {
  uint8_t slow[3] = {w[0].slow, w[1].slow, w[2].slow};
  uint8_t fast[3] = {w[0].fast, w[1].fast, w[2].fast};
  sort3(slow);
  sort3(fast);
  uint8_t codes[4] = {0};
  for (unsigned code = 1; code < 4u; ++code) {
    const window at = w[code - 1u];
    codes[code] = PHASES(at.slow >= slow[2] ? WHITE : 0u, at.slow >= slow[1] ? WHITE : 0u,
                         at.slow >= slow[0] ? WHITE : 0u, 0);
  }
  waveform(lut, codes,
           (const uint8_t[4]){(uint8_t)(slow[2] - slow[1]), (uint8_t)(slow[1] - slow[0]), slow[0],
                              0});
  for (unsigned code = 1; code < 4u; ++code) {
    const window at = w[code - 1u];
    lut[10u * code + 1u] =
        PHASES(at.fast >= fast[0] ? WHITE : 0u, at.fast >= fast[1] ? WHITE : 0u,
               at.fast >= fast[2] ? WHITE : 0u, 0);
  }
  lut[55] = fast[0];
  lut[56] = (uint8_t)(fast[1] - fast[0]);
  lut[57] = (uint8_t)(fast[2] - fast[1]);
  lut[58] = 1; /* at 0 V */
  lut[100] = 0x68;
}

void drive_waveform(const drive_scan *scan, uint8_t lut[DRIVE_LUT_BYTES]) {
  if (scan->kind == DRIVE_GRAYS || scan->kind == DRIVE_GRAYS_2) {
    waveform_grays(GRAY_WINDOWS[scan->kind == DRIVE_GRAYS_2], lut);
    return;
  }
  if (scan->kind == DRIVE_SHAKE) {
    drive_waveform_shake(lut);
    return;
  }
  /* Code 0 rests, 1 pushes, 2 pulls and 3 pulls for the first half. */
  const uint8_t codes[4] = {0, PHASES(BLACK, BLACK, 0, 0), PHASES(WHITE, WHITE, 0, 0),
                            PHASES(WHITE, 0, 0, 0)};
  const uint8_t half = (uint8_t)(scan->frames / 2u);
  waveform(lut, codes, (const uint8_t[4]){half, half, 1, 0});
}

void drive_waveform_clear(uint8_t lut[DRIVE_LUT_BYTES]) {
  const uint8_t all = PHASES(BLACK, WHITE, 0, 0);
  waveform(lut, (const uint8_t[4]){all, all, all, all},
           (const uint8_t[4]){DRIVE_DEEP_FRAMES, DRIVE_DEEP_FRAMES, 1, 0});
}

/* The first 60 frames of M5GFX's "quality" waveform: six turns there and back, 5
 * frames each way, at its frame rate, code 2: 19.6 ms a frame on this panel. It
 * starts with black; this one starts with white, because it starts from black:
 * the charge falls by 20 frames of 5 ms and comes back. */
void drive_waveform_shake(uint8_t lut[DRIVE_LUT_BYTES]) {
  const uint8_t all = PHASES(WHITE, BLACK, WHITE, BLACK);
  waveform(lut, (const uint8_t[4]){all, all, all, all}, (const uint8_t[4]){5, 5, 5, 5});
  lut[50 + 4] = 2; /* group 0 runs three times */
  lut[50 + 5] = 1; /* group 1 is one frame at 0 V */
  memset(lut + 100, 0x22, 5);
}

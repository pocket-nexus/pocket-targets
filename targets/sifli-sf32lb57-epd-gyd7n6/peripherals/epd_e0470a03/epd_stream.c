/* SPDX-License-Identifier: MIT */
#include "epd_stream.h"

#include <string.h>

#include "epd_stream_port.h"
#include "epd_transition.h"

/* Block flags. */
#define GRAY 1u  /* may hold pixels at rest between the rails, or codes */
#define CODES 2u /* holds convergence codes */

#define REPEAT4(value) ((uint32_t)(value) * 0x01010101u)

enum converge { CONVERGE_IDLE, CONVERGE_OPEN, CONVERGE_RUN, CONVERGE_ENDED };
enum black_drive { BLACK_UNUSED, BLACK_NORMAL, BLACK_LIGHT };

static struct {
  epd_stream_wave wave;
  uint32_t in_flight; /* INFL_MAX: the most frames a tag can have left */
  uint32_t retire_window;
  uint32_t retire_late; /* frames an ended tag stays while the panel scans */
  uint8_t *state;
  uint32_t *target;
  bool updating, wake; /* writer only, until the last block of a presentation */

  /* Shared with the frame interrupt. Threads write them with it masked. */
  volatile uint32_t time;
  uint32_t phase; /* time mod EPD_RING */
  volatile uint32_t deadline;
  volatile uint32_t oldest;
  volatile bool have_oldest, scanning, repeat;
  bool stalled;
  volatile enum converge converge;
  uint32_t converge_start, converge_frames;
  const uint8_t (*converge_drive)[EPD_CONVERGE_CODES];
  bool converge_table; /* the table holds drive codes of a batch */
  uint8_t live[2 * EPD_RING];
  uint32_t live_count;
  uint8_t black_drive[EPD_RING]; /* indexed by exclusive end, like the pixel tags */

  /* Under the lock. */
  uint32_t cursor;
  bool open_codes; /* the open batch has pixels */
  uint32_t dmin[EPD_BLOCKS];
  uint32_t tagged[EPD_BLOCKS]; /* rows that may hold tags */
  uint8_t flags[EPD_BLOCKS];
  epd_stream_stats stats;
} s;

static uint32_t lut[256];

static inline bool before(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }

/* ---- Frame interrupt ----------------------------------------------------- */

static void EPD_FRAME_CODE(set)(uint32_t tag, uint32_t code) {
  lut[tag] = EPD_LUT_ENTRY(code);
  s.live[s.live_count++] = (uint8_t)tag;
}

static void EPD_FRAME_CODE(build)(void) {
  for (uint32_t i = 0; i < s.live_count; ++i)
    lut[s.live[i]] = EPD_LUT_ENTRY(EPD_CODE_HOLD);
  s.live_count = 0;
  /* Light strokes start immediately, hold on scan two, then finish the
   * remaining black pulses. No redraw or white drive is needed to settle. */
  s.black_drive[s.phase] = BLACK_UNUSED;
  for (uint32_t left = 1; left < s.wave.black; ++left)
    set(epd_phase(s.phase + left), EPD_CODE_BLACK);
  const uint32_t normal = epd_phase(s.phase + s.wave.black);
  const uint32_t light = epd_phase(normal + 1u);
  if (s.wave.black && s.black_drive[normal] != BLACK_LIGHT)
    set(normal, EPD_CODE_BLACK);
  if (s.black_drive[light] == BLACK_LIGHT)
    set(light, EPD_CODE_BLACK);
  for (uint32_t left = 1; left <= (uint32_t)s.wave.white + s.wave.pre; ++left)
    set(EPD_TAG_WHITE + epd_phase(s.phase + left),
        left <= s.wave.white ? EPD_CODE_WHITE : EPD_CODE_BLACK);

  if (s.converge == CONVERGE_RUN) {
    const uint32_t frame = s.time - s.converge_start;
    if (frame < s.converge_frames) {
      for (uint32_t code = 0; code < EPD_CONVERGE_CODES; ++code)
        lut[EPD_CONVERGE + code] = EPD_LUT_ENTRY(s.converge_drive[frame][code]);
      s.converge_table = true;
      return;
    }
    s.converge = CONVERGE_ENDED;
  }
  if (s.converge_table) {
    for (uint32_t code = 0; code < EPD_CONVERGE_CODES; ++code)
      lut[EPD_CONVERGE + code] = EPD_LUT_ENTRY(EPD_CODE_HOLD);
    s.converge_table = false;
  }
}

static void EPD_FRAME_CODE(advance)(void) {
  ++s.time;
  if (++s.phase == EPD_RING)
    s.phase = 0;
  build();
}

epd_frame_action EPD_FRAME_CODE(epd_stream_frame_done)(bool ok) {
  if (!ok) {
    ++s.stats.repeats;
    return s.stalled ? EPD_FRAME_STALL : EPD_FRAME_REPEAT;
  }
  ++s.stats.frames;
  if (!before(s.time, s.deadline)) {
    s.stalled = false;
    s.scanning = false;
    return EPD_FRAME_STOP;
  }
  if (s.have_oldest && before(s.oldest + s.retire_window, s.time)) {
    s.stalled = true;
    ++s.stats.stalls;
    return EPD_FRAME_STALL;
  }
  s.stalled = false;
  advance();
  return EPD_FRAME_NEXT;
}

bool epd_stream_begin(void) {
  const uint32_t level = epd_port_mask();
  const bool due = !s.scanning && (s.repeat || before(s.time, s.deadline));
  if (due) {
    s.scanning = true;
    s.stalled = false;
    if (!s.repeat)
      advance();
    s.repeat = false;
  }
  epd_port_unmask(level);
  return due;
}

void epd_stream_abort(void) {
  const uint32_t level = epd_port_mask();
  if (s.scanning) {
    s.scanning = false;
    s.repeat = true;
  }
  epd_port_unmask(level);
}

const uint32_t *EPD_FRAME_CODE(epd_stream_lut)(void) { return lut; }

/* ---- Writing ------------------------------------------------------------- */

typedef struct {
  uint32_t frame; /* the first driven frame */
  epd_transition tags;
  uint32_t light;
} issue;

/* Union of each kind of change across the rows of one block. */
typedef struct {
  uint32_t black, light, white, rows;
} changes;

/* Sample the ring time and announce the deadlines before a pixel carries one. */
static void open_issue(issue *out, uint32_t delay, const changes *bits) {
  const uint32_t first_end = s.wave.black < s.wave.white ? s.wave.black : s.wave.white;
  const uint32_t full = (uint32_t)s.wave.white + s.wave.pre;
  const uint32_t last_end = s.wave.black > full ? s.wave.black : full;
  const uint32_t level = epd_port_mask();
  const uint32_t phase = s.phase;
  const uint32_t frame = s.time + 1u + delay;
  out->frame = frame;
  out->tags = epd_transition_tags(&s.wave, phase + 1u + delay);
  const uint32_t black = out->tags.black;
  const uint32_t later = epd_phase(black + 1u);
  /* Two writes can share an end tag. A regular stroke must always start on
   * time, including a delayed one already queued for the next scan. */
  if (bits->light && s.wave.black != 0u && s.wave.black < full &&
      s.black_drive[later] != BLACK_NORMAL) {
    s.black_drive[later] = BLACK_LIGHT;
    out->light = later;
  } else {
    out->light = black;
  }
  if (bits->black || (bits->light && out->light == black))
    s.black_drive[black] = BLACK_NORMAL;
  if (before(s.deadline, frame + last_end))
    s.deadline = frame + last_end;
  if (!s.have_oldest || before(frame + first_end, s.oldest)) {
    s.oldest = frame + first_end;
    s.have_oldest = true;
  }
  epd_port_unmask(level);
}

static inline uint32_t all_rows(unsigned rows) { return UINT32_MAX >> (EPD_BLOCK - rows); }

/* The core has no instruction for it, and the library's function is a call. */
static inline uint32_t count_ones(uint32_t word) {
  word -= word >> 1 & 0x55555555u;
  word = (word & 0x33333333u) + (word >> 2 & 0x33333333u);
  return ((word + (word >> 4)) & 0x0f0f0f0fu) * 0x01010101u >> 24;
}

/* A thin stroke changes few bytes of a row. Write just those bytes, without
 * reading and merging the adjacent, still-running tags in PSRAM. */
static inline void write_tags(uint8_t *line, uint32_t bits, uint8_t tag) {
  if (bits == UINT32_MAX) {
    memset(line, tag, EPD_BLOCK);
    return;
  }
  for (; bits != 0u; bits &= bits - 1u)
    line[__builtin_ctz(bits)] = tag;
}

static inline void write_row(uint8_t *line, uint32_t change, uint32_t fast,
                             uint32_t grays, uint32_t area, const issue *with) {
  const uint32_t white = change & fast;
  const uint32_t black = change & ~fast;
  write_tags(line, black & area, (uint8_t)with->tags.black);
  write_tags(line, black & ~area, (uint8_t)with->light);
  /* On retry the row contains our own tags. Use the original gray mask. */
  write_tags(line, white & ~grays, (uint8_t)with->tags.from_black);
  write_tags(line, white & grays, (uint8_t)with->tags.white);
}

/* Most scrolling blocks use a single black tag and have no gray to erase.
 * Keep the two masks and the two tags in registers throughout the block. */
static void EPD_FRAME_CODE(write_rails)(uint8_t *base, uint32_t rows, const uint32_t *change,
                                        const uint32_t *fast, uint8_t black, uint8_t white) {
  for (; rows; rows &= rows - 1u) {
    const unsigned row = (unsigned)__builtin_ctz(rows);
    uint8_t *const line = base + row * EPD_WIDTH;
    write_tags(line, change[row] & ~fast[row], black);
    write_tags(line, change[row] & fast[row], white);
  }
}

/* The gray a pixel rests at or converges to, or 0xff on a rail or a tag. */
static inline uint8_t level_of(uint8_t value) {
  if (value > EPD_REST_BLACK && value < EPD_REST_WHITE)
    return (uint8_t)(value - EPD_REST);
  if (value >= EPD_CONVERGE && value < EPD_CONVERGE + EPD_CONVERGE_CODES)
    return (uint8_t)((value - EPD_CONVERGE) % EPD_CONVERGE_LEVELS + 1u);
  return 0xffu;
}

static inline uint32_t load4(const uint8_t *bytes) {
  uint32_t word;
  memcpy(&word, bytes, sizeof(word));
  return word;
}

/* Does one of four levels lie between the rails? */
static inline bool between4(uint32_t levels) {
  return ((levels + 0x01010101u) & 0x0e0e0e0eu) != 0u;
}

static inline bool at_rail4(uint32_t values) {
  return values == REPEAT4(EPD_REST_BLACK) || values == REPEAT4(EPD_REST_WHITE);
}

/* Drive the pixels of `change`, at least one, to the rails `fast` names. */
static void EPD_FRAME_CODE(drive)(unsigned block, uint8_t *base,
                                  const uint32_t *change, const uint32_t *fast,
                                  const uint32_t *grays, unsigned delay,
                                  const uint32_t *scroll_area, const changes *bits) {
  ++s.stats.blocks;
  for (;;) {
    issue with;
    open_issue(&with, delay, bits);
    if (!grays && !(bits->black && bits->light)) {
      write_rails(base, bits->rows, change, fast, (uint8_t)(bits->light ? with.light : with.tags.black),
                  (uint8_t)with.tags.from_black);
    } else {
      for (uint32_t left = bits->rows; left; left &= left - 1u) {
        const unsigned row = (unsigned)__builtin_ctz(left);
        write_row(base + row * EPD_WIDTH, change[row], fast[row], grays ? grays[row] : 0u,
                  scroll_area ? scroll_area[row] : UINT32_MAX, &with);
      }
    }
    /* The earliest end in this write; a white drive with a pre-pulse ends
     * later, which costs one early visit of the retiring thread. */
    uint32_t length = s.wave.black + (!bits->black && with.light != with.tags.black);
    if (!(bits->black | bits->light) || (bits->white && s.wave.white < length))
      length = s.wave.white;
    const uint32_t end = with.frame + length;
    if (s.tagged[block] == 0u || before(end, s.dmin[block]))
      s.dmin[block] = end;
    s.tagged[block] |= bits->rows;
    epd_port_clean(base, EPD_WIDTH, bits->rows);
    if (before(s.time, with.frame))
      break;
    /* The first frame began before the bytes were visible: some rows may
     * have missed it. Drive every pixel of this write again in full. */
    ++s.stats.late;
    delay = 0;
  }
}

void epd_stream_update_begin(void) {
  s.updating = true;
  s.wake = false;
}

void epd_stream_update_end(void) {
  s.updating = false;
  if (s.wake)
    epd_port_start();
}

static void wake_if_idle(bool start) {
  if (start && s.updating)
    s.wake = true;
  else if (start)
    epd_port_start();
}

unsigned EPD_FRAME_CODE(epd_stream_write_pending)(unsigned block_column, unsigned block_row,
                                                  const uint32_t *fast, const uint8_t *gray,
                                                  bool converge, unsigned delay,
                                                  const uint32_t *keep, const uint32_t *scroll_area) {
  const unsigned block = block_row * EPD_BLOCK_COLUMNS + block_column;
  const unsigned first = epd_block_first_row(block_row);
  const unsigned rows = epd_block_row_count(block_row);
  uint8_t *const base = s.state + first * EPD_WIDTH + block_column * EPD_BLOCK;
  uint32_t *const target = s.target + first * EPD_BLOCK_COLUMNS + block_column;
  uint32_t change[EPD_BLOCK], gray_mask[EPD_BLOCK];
  changes bits = {0};
  uint32_t changed = 0;
  unsigned result = 0;

  if (delay > s.wave.delay_max)
    delay = s.wave.delay_max;
  epd_port_lock();
  const bool grays = (s.flags[block] & GRAY) != 0u;
  for (unsigned row = 0; row < rows; ++row) {
    const uint32_t old = target[row * EPD_BLOCK_COLUMNS];
    change[row] = old ^ fast[row];
    uint32_t off_rail = 0;
    if (grays) {
      const uint8_t *const line = base + row * EPD_WIDTH;
      for (unsigned i = 0; i < EPD_BLOCK; ++i) {
        if ((i & 3u) == 0u && at_rail4(load4(line + i))) {
          i += 3u;
          continue;
        }
        const uint8_t level = level_of(line[i]);
        if (level == 0xffu)
          continue;
        off_rail |= 1u << i;
        if (gray != NULL && level == gray[row * EPD_BLOCK + i])
          change[row] &= ~(1u << i);
        else
          change[row] |= 1u << i;
      }
      gray_mask[row] = off_rail;
    }
    uint32_t next = fast[row];
    if (keep != NULL && !converge) {
      const uint32_t deferred = epd_defer_white(old, next, keep[row], off_rail);
      if (deferred != 0u) {
        next &= ~deferred;
        change[row] &= ~deferred;
        result |= EPD_PENDING_WHITE;
      }
    }
    if (old != next)
      target[row * EPD_BLOCK_COLUMNS] = next;
    if (change[row] == 0u)
      continue;
    bits.rows |= 1u << row;
    changed += count_ones(change[row]);
    const uint32_t black = change[row] & ~fast[row];
    const uint32_t area = scroll_area ? scroll_area[row] : UINT32_MAX;
    bits.black |= black & area;
    bits.light |= black & ~area;
    bits.white |= change[row] & fast[row];
  }

  if (bits.rows != 0u) {
    s.stats.changed += changed;
    drive(block, base, change, fast, grays ? gray_mask : NULL, delay, scroll_area, &bits);
    result |= EPD_WROTE;
  }

  if (gray == NULL) {
    /* A retained move supplies only rails. Every off-rail pixel above was
     * sent to its rail, even if it had already started converging. */
    s.flags[block] &= (uint8_t)~(GRAY | CODES);
  } else if (!grays && !converge) {
    for (unsigned i = 0; i < rows * EPD_BLOCK; i += 4u)
      if (between4(load4(gray + i))) {
        result |= EPD_WANTS_GRAY;
        break;
      }
  } else {
    bool remain = false, codes = false;
    for (unsigned row = 0; row < rows; ++row) {
      uint8_t *const line = base + row * EPD_WIDTH;
      const uint8_t *const want = gray + row * EPD_BLOCK;
      for (unsigned i = 0; i < EPD_BLOCK; ++i) {
        if ((i & 3u) == 0u && at_rail4(load4(line + i)) && !between4(load4(want + i))) {
          i += 3u;
          continue;
        }
        const uint8_t value = line[i];
        if (level_of(value) != 0xffu) {
          remain = true; /* it holds its gray: others were sent to a rail */
          continue;
        }
        if ((uint8_t)(want[i] - 1u) >= EPD_CONVERGE_LEVELS)
          continue;
        if (converge && s.converge == CONVERGE_OPEN && value >= EPD_REST) {
          const uint32_t from = value == EPD_REST_WHITE ? EPD_CONVERGE_LEVELS : 0u;
          line[i] = (uint8_t)(EPD_CONVERGE + from + want[i] - 1u);
          codes = true;
        } else {
          result |= EPD_WANTS_GRAY;
        }
      }
    }
    if (codes) {
      epd_port_clean(base, EPD_WIDTH, all_rows(rows));
      s.flags[block] |= GRAY | CODES;
      s.open_codes = true;
      result |= EPD_CONVERGING;
    } else if (!remain) {
      s.flags[block] &= (uint8_t)~GRAY;
    }
  }
  const bool start = (result & EPD_WROTE) != 0u && !s.scanning;
  epd_port_unlock();
  wake_if_idle(start);
  return result;
}

unsigned epd_stream_write(unsigned block_column, unsigned block_row, const uint32_t *fast,
                          const uint8_t *gray, bool converge, unsigned delay) {
  return epd_stream_write_pending(block_column, block_row, fast, gray, converge, delay, NULL, NULL);
}

void EPD_FRAME_CODE(epd_stream_send)(unsigned block_column, unsigned block_row,
                                     const uint32_t *change, const uint32_t *fast) {
  const unsigned block = block_row * EPD_BLOCK_COLUMNS + block_column;
  const unsigned first = epd_block_first_row(block_row);
  const unsigned rows = epd_block_row_count(block_row);
  uint32_t *const target = s.target + first * EPD_BLOCK_COLUMNS + block_column;
  uint32_t turn[EPD_BLOCK];
  changes bits = {0};
  uint32_t changed = 0;

  epd_port_lock();
  for (unsigned row = 0; row < rows; ++row) {
    uint32_t *const word = &target[row * EPD_BLOCK_COLUMNS];
    turn[row] = change[row] & (*word ^ fast[row]);
    if (turn[row] == 0u)
      continue;
    *word ^= turn[row];
    bits.rows |= 1u << row;
    changed += count_ones(turn[row]);
    bits.black |= turn[row] & ~fast[row];
    bits.white |= turn[row] & fast[row];
  }
  if (bits.rows != 0u) {
    s.stats.changed += changed;
    drive(block, s.state + first * EPD_WIDTH + block_column * EPD_BLOCK, turn, fast, NULL, 0,
          NULL, &bits);
  }
  const bool start = bits.rows != 0u && !s.scanning;
  epd_port_unlock();
  wake_if_idle(start);
}

bool epd_stream_block_busy(unsigned block_column, unsigned block_row) {
  const unsigned block = block_row * EPD_BLOCK_COLUMNS + block_column;
  return s.tagged[block] != 0u || (s.flags[block] & CODES) != 0u;
}

bool epd_stream_has_gray(unsigned block_column, unsigned block_row) {
  return (s.flags[block_row * EPD_BLOCK_COLUMNS + block_column] & GRAY) != 0u;
}

bool epd_stream_quiet(void) {
  return !s.scanning && !s.repeat && !s.have_oldest && s.converge == CONVERGE_IDLE &&
         !before(s.time, s.deadline);
}

/* ---- Retiring ------------------------------------------------------------ */

/* One lookup per pixel when retiring a block. Low byte: the replacement
 * tag. Next byte: scans remaining, or 255 for a pixel that is not running.
 * Bit 24: one completed drive for the stats. */
#define REST_DONE (1u << 24)
#define NOT_RUNNING 255u

static void build_rest(uint32_t *rest, uint32_t phase) {
  for (unsigned i = 0; i < EPD_RING; ++i) {
    rest[i] = REST_DONE | (NOT_RUNNING << 8) | EPD_REST_BLACK;
    rest[i + EPD_TAG_WHITE] = REST_DONE | (NOT_RUNNING << 8) | EPD_REST_WHITE;
  }
  for (unsigned i = EPD_CONVERGE; i < 256u; ++i)
    rest[i] = (NOT_RUNNING << 8) | i;
  for (uint32_t left = 1; left <= s.in_flight; ++left) {
    const uint32_t tag = epd_phase(phase + left);
    rest[tag] = (left << 8) | tag;
    rest[EPD_TAG_WHITE + tag] = (left << 8) | (tag + EPD_TAG_WHITE);
  }
}

static uint8_t *block_base(unsigned block, unsigned *rows) {
  const unsigned block_row = block / EPD_BLOCK_COLUMNS;
  *rows = epd_block_row_count(block_row);
  return s.state + epd_block_first_row(block_row) * EPD_WIDTH +
         block % EPD_BLOCK_COLUMNS * EPD_BLOCK;
}

static inline unsigned earlier(uint32_t a, uint32_t b) {
  const unsigned left = a >> 8 & 255u, right = b >> 8 & 255u;
  return left < right ? left : right;
}

static void EPD_FRAME_CODE(retire_block)(unsigned block, const uint32_t *rest, uint32_t time) {
  unsigned rows;
  uint8_t *const base = block_base(block, &rows);
  unsigned nearest = NOT_RUNNING, retired = 0;
  uint32_t wrote = 0;
  for (uint32_t left_rows = s.tagged[block]; left_rows != 0u; left_rows &= left_rows - 1u) {
    const unsigned row = (unsigned)__builtin_ctz(left_rows);
    uint32_t *words = (uint32_t *)(void *)(base + row * EPD_WIDTH);
    unsigned soonest = NOT_RUNNING;
    for (unsigned group = 0; group < EPD_BLOCK / 4u; ++group, ++words) {
      const uint32_t old = *words;
      if (old == REPEAT4(EPD_REST_WHITE) || old == REPEAT4(EPD_REST_BLACK))
        continue;
      const uint32_t a = rest[old & 255u], b = rest[old >> 8 & 255u];
      const uint32_t c = rest[old >> 16 & 255u], d = rest[old >> 24];
      const uint32_t next = (a & 255u) | ((b & 255u) << 8) | ((c & 255u) << 16) | (d << 24);
      /* Bits 16..23 are clear, so the sum cannot carry into the count. */
      retired += (a + b + c + d) >> 24;
      const unsigned ab = earlier(a, b), cd = earlier(c, d);
      if (ab < soonest)
        soonest = ab;
      if (cd < soonest)
        soonest = cd;
      if (next != old) {
        *words = next;
        wrote |= 1u << row;
      }
    }
    if (soonest < nearest)
      nearest = soonest;
    if (soonest == NOT_RUNNING)
      s.tagged[block] &= ~(1u << row);
  }
  if (wrote != 0u)
    epd_port_clean(base, EPD_WIDTH, wrote);
  s.stats.retired += retired;
  if (nearest != NOT_RUNNING)
    s.dmin[block] = time + nearest;
}

static void settle_codes(unsigned block) {
  unsigned rows;
  uint8_t *const base = block_base(block, &rows);
  for (unsigned row = 0; row < rows; ++row) {
    uint8_t *const line = base + row * EPD_WIDTH;
    for (unsigned i = 0; i < EPD_BLOCK; ++i)
      if (line[i] >= EPD_CONVERGE && line[i] < EPD_CONVERGE + EPD_CONVERGE_CODES)
        line[i] = (uint8_t)(EPD_REST + level_of(line[i]));
  }
  epd_port_clean(base, EPD_WIDTH, all_rows(rows));
  s.flags[block] &= (uint8_t)~CODES;
}

/* Blocks handled between two releases of the lock. */
#define RETIRE_RUN 8u

bool epd_stream_retire(unsigned budget) {
  static uint32_t rest[256];
  uint32_t rest_phase = UINT32_MAX;
  unsigned looked = 0;
  bool remain = false;

  while (looked < EPD_BLOCKS && budget > 0u) {
    epd_port_lock();
    const uint32_t level = epd_port_mask();
    const uint32_t time = s.time;
    const uint32_t phase = s.phase;
    const bool ended = s.converge == CONVERGE_ENDED;
    /* An ended tag drives nothing. Moving content writes most blocks again and
     * again: one visit retires the tags of several writes. */
    const uint32_t late = s.scanning ? s.retire_late : 0u;
    epd_port_unmask(level);
    if (phase != rest_phase) {
      build_rest(rest, phase);
      rest_phase = phase;
    }
    for (unsigned run = 0; run < RETIRE_RUN && looked < EPD_BLOCKS && budget > 0u; ++looked) {
      const unsigned block = s.cursor;
      s.cursor = block + 1u == EPD_BLOCKS ? 0u : block + 1u;
      if (ended && (s.flags[block] & CODES) != 0u) {
        settle_codes(block);
        ++run;
        --budget;
      }
      if (s.tagged[block] != 0u && !before(time, s.dmin[block] + late)) {
        retire_block(block, rest, time);
        ++run;
        --budget;
      }
    }
    epd_port_unlock();
  }

  /* The earliest deadline left, and the end of a batch whose codes are gone. */
  epd_port_lock();
  uint32_t oldest = 0;
  bool busy = false, codes = false;
  for (unsigned block = 0; block < EPD_BLOCKS; ++block) {
    codes |= (s.flags[block] & CODES) != 0u;
    if (s.tagged[block] == 0u)
      continue;
    if (!busy || before(s.dmin[block], oldest))
      oldest = s.dmin[block];
    busy = true;
  }
  const uint32_t level = epd_port_mask();
  s.oldest = oldest;
  s.have_oldest = busy;
  if (s.converge == CONVERGE_ENDED) {
    if (codes)
      remain = true;
    else
      s.converge = CONVERGE_IDLE;
  }
  epd_port_unmask(level);
  epd_port_unlock();
  return remain || busy;
}

/* ---- Convergence --------------------------------------------------------- */

bool epd_stream_converge_open(void) {
  epd_port_lock();
  const bool open = s.converge == CONVERGE_IDLE;
  if (open) {
    s.open_codes = false;
    s.converge = CONVERGE_OPEN;
  }
  epd_port_unlock();
  return open;
}

void epd_stream_converge_run(const uint8_t (*drive)[EPD_CONVERGE_CODES], uint32_t frames) {
  epd_port_lock();
  const bool run = s.converge == CONVERGE_OPEN && s.open_codes && frames > 0u;
  const uint32_t level = epd_port_mask();
  if (run) {
    /* Every code is visible to the controller and drives nothing until the
     * table of the next frame is built. */
    s.converge_drive = drive;
    s.converge_frames = frames;
    s.converge_start = s.time + 1u;
    if (before(s.deadline, s.converge_start + frames))
      s.deadline = s.converge_start + frames;
    s.converge = CONVERGE_RUN;
    ++s.stats.batches;
  } else if (s.converge == CONVERGE_OPEN) {
    s.converge = CONVERGE_IDLE;
  }
  const bool start = run && !s.scanning;
  epd_port_unmask(level);
  epd_port_unlock();
  if (start)
    epd_port_start();
}

bool epd_stream_converge_idle(void) { return s.converge == CONVERGE_IDLE; }

/* ---- Whole-panel waveforms ----------------------------------------------- */

void epd_stream_to_pairs(void) {
  for (size_t i = 0; i < EPD_PIXELS; ++i)
    s.state[i] = (uint8_t)((s.state[i] - EPD_REST) * 17u);
  epd_port_clean_all(s.state, EPD_PIXELS);
}

void epd_stream_from_pairs(void) {
  for (size_t i = 0; i < EPD_PIXELS; ++i)
    s.state[i] = (uint8_t)(EPD_REST + (s.state[i] & 15u));
  epd_port_clean_all(s.state, EPD_PIXELS);
}

/* ---- Setup --------------------------------------------------------------- */

void epd_stream_init(const epd_stream_wave *wave, uint8_t *state, uint32_t *target,
                     uint8_t gray) {
  const epd_stream_stats stats = s.stats;
  const uint32_t time = s.time, phase = s.phase;
  memset(&s, 0, sizeof(s));
  s.stats = stats;
  s.time = time;
  s.phase = phase;
  s.deadline = time;
  s.wave = *wave;
  const uint32_t full = (uint32_t)wave->white + wave->pre;
  s.in_flight = (wave->black > full ? wave->black : full) + wave->delay_max + 1u;
  s.retire_window = EPD_RING - s.in_flight - 3u;
  /* The rest of the window is for the budget of a full screen. */
  s.retire_late = s.retire_window / 3u;
  s.state = state;
  s.target = target;
  for (unsigned i = 0; i < 256u; ++i)
    lut[i] = EPD_LUT_ENTRY(EPD_CODE_HOLD);
  memset(state, (int)(EPD_REST + gray), EPD_PIXELS);
  epd_port_clean_all(state, EPD_PIXELS);
  memset(target, gray >= 8u ? 0xff : 0, EPD_HEIGHT * EPD_BLOCK_COLUMNS * sizeof(*target));
  if (gray > 0u && gray < 15u)
    memset(s.flags, GRAY, sizeof(s.flags));
}

void epd_stream_stats_get(epd_stream_stats *out) {
  const uint32_t level = epd_port_mask();
  *out = s.stats;
  epd_port_unmask(level);
}

uint32_t epd_stream_time(void) { return s.time; }

/* SPDX-License-Identifier: MIT */
/* E-Ink refresh planner. See eink_planner.h for the panel model and policy. */
#include "eink_planner.h"

#include <stdlib.h>
#include <string.h>

/* Gray levels one step from black or white are drawn as black or white first;
 * the settle pass restores them. */
#define NEAR_BLACK 17u
#define NEAR_WHITE 238u
/* Consecutive quick changes that make a group count as motion. */
#define MOTION_STREAK 2u
/* At least one tile in this many has to have changed quickly before, or be next
 * to one that did, for the whole group to count. A page change that starts at a
 * pressed button stays a page change. */
#define MOTION_SHARE 8u
/* Splitting a FULL update costs one more submission (15-18 ms); it has to
 * spare at least this many tiles and a tenth of the area. */
#define SPLIT_MIN_TILES 8u
#define SPLIT_MIN_SHARE 10u
/* Settling and cleaning look at cells of this many tiles on a side; adjacent
 * active cells form one cluster. */
#define CELL_TILES 4u

#define DIFF_NEW 0x01u          /* wanted differs, not sent since it changed */
#define DIFF_RESIDUAL 0x02u     /* wanted differs only by a preview's rounding */
#define DIFF_PREVIEW 0x04u      /* differs after rounding to black/white */
#define TO_GRAY 0x08u           /* a changed pixel becomes a middle gray */
#define FROM_GRAY 0x10u         /* a preview pixel starts from a gray level */
#define AGAIN 0x20u             /* a preview pixel changed during this motion */
#define EXACT_BUSY 0x40u        /* a changed pixel is still in flight */
#define PREVIEW_BUSY 0x80u      /* a preview pixel is still in flight */

typedef enum { GHOST_NONE = 0, GHOST_LIGHT, GHOST_MOTION } ghost_kind;

typedef struct {
  uint64_t touched_us;      /* last content change; 0 = never */
  uint64_t prev_touched_us; /* the content change before that */
  uint64_t sent_us;         /* touched_us of the content sent last */
  uint64_t ghost_us;        /* when the tile first got ghosting */
  uint16_t drive[EINK_TILE];  /* pixels driven by updates in flight */
  uint16_t recent[EINK_TILE]; /* pixels driven since the tile was last still */
  uint8_t streak; /* quick changes in a row, shared by adjacent tiles */
  uint8_t prev_streak;
  uint8_t flight;
  uint8_t ghost;  /* ghost_kind */
  uint8_t cleans; /* GLR16 cleans since the last GC16 */
  bool dirty;
} tile_state;

typedef struct {
  uint64_t changed_at;
  uint64_t oldest_ghost;
  uint64_t oldest_preview;
  bool fresh;  /* has content that was not sent yet */
  bool motion; /* has ghosting left by motion */
  uint8_t group;
} cluster;

typedef struct {
  uint32_t x0, y0, x1, y1; /* tiles, end exclusive */
} tile_rect;

typedef struct {
  tile_rect rect;
  pocket_eink_waveform waveform; /* AUTO: GLR16, or GC16 when due */
  eink_reason reason;
} full_request;

typedef struct {
  bool active;
  uint32_t marker;
  uint64_t sent_us;
  tile_rect rect;
  uint32_t *tiles; /* bitset */
} flight_slot;

struct eink_planner {
  uint32_t width, height, cols, rows, count, words;
  uint32_t cell_cols, cell_rows;
  uint8_t *wanted;
  uint8_t *shown;
  tile_state *tiles;
  uint8_t *flags;  /* per tile, recomputed by scan() */
  uint8_t *group;  /* per tile scratch: visited / chosen class */
  uint32_t *queue; /* flood fill queue */
  uint32_t *lo;    /* split scratch, max(cols, rows) entries each */
  uint32_t *hi;
  uint32_t *before;
  uint8_t *cells;     /* per cell: group while flooding */
  uint16_t *cluster_of; /* per cell */
  cluster *clusters;

  flight_slot flights[EINK_MAX_FLIGHT];
  flight_slot *last;
  full_request fulls[EINK_MAX_FULL];
  uint32_t full_count;

  pocket_eink_waveform mode;
  pocket_eink_swipe swipe;
  bool inverted;
};

static uint32_t min_u32(uint32_t a, uint32_t b) { return a < b ? a : b; }
static uint32_t max_u32(uint32_t a, uint32_t b) { return a > b ? a : b; }
static uint64_t min_u64(uint64_t a, uint64_t b) { return a < b ? a : b; }
static uint64_t max_u64(uint64_t a, uint64_t b) { return a > b ? a : b; }

/* One row of a tile; most are 16 pixels wide. */
static bool same_row(const uint8_t *a, const uint8_t *b, uint32_t n) {
  if (n == EINK_TILE) {
    uint64_t x[2], y[2];
    memcpy(x, a, EINK_TILE);
    memcpy(y, b, EINK_TILE);
    return x[0] == y[0] && x[1] == y[1];
  }
  return memcmp(a, b, n) == 0;
}

static void copy_row(uint8_t *to, const uint8_t *from, uint32_t n) {
  if (n == EINK_TILE) {
    memcpy(to, from, EINK_TILE);
  } else {
    memcpy(to, from, n);
  }
}

static uint8_t to_mono(uint8_t v) { return v < 128u ? 0u : 255u; }
static bool is_mono(uint8_t v) { return v == 0u || v == 255u; }

eink_planner *eink_planner_create(uint32_t width, uint32_t height) {
  if (width == 0u || height == 0u) {
    return NULL;
  }
  eink_planner *p = (eink_planner *)calloc(1u, sizeof(*p));
  if (p == NULL) {
    return NULL;
  }
  p->width = width;
  p->height = height;
  p->cols = (width + EINK_TILE - 1u) / EINK_TILE;
  p->rows = (height + EINK_TILE - 1u) / EINK_TILE;
  p->count = p->cols * p->rows;
  p->words = (p->count + 31u) / 32u;
  p->cell_cols = (p->cols + CELL_TILES - 1u) / CELL_TILES;
  p->cell_rows = (p->rows + CELL_TILES - 1u) / CELL_TILES;
  const size_t cells = (size_t)p->cell_cols * p->cell_rows;
  const size_t pixels = (size_t)width * height;
  const size_t span = max_u32(p->cols, p->rows);
  p->wanted = (uint8_t *)malloc(pixels);
  p->shown = (uint8_t *)malloc(pixels);
  p->tiles = (tile_state *)calloc(p->count, sizeof(tile_state));
  p->flags = (uint8_t *)calloc(p->count, 1u);
  p->group = (uint8_t *)calloc(p->count, 1u);
  p->queue = (uint32_t *)calloc(p->count, sizeof(uint32_t));
  p->lo = (uint32_t *)calloc(span, sizeof(uint32_t));
  p->hi = (uint32_t *)calloc(span, sizeof(uint32_t));
  p->before = (uint32_t *)calloc(span, sizeof(uint32_t));
  p->cells = (uint8_t *)calloc(cells, 1u);
  p->cluster_of = (uint16_t *)calloc(cells, sizeof(uint16_t));
  p->clusters = (cluster *)calloc(cells, sizeof(cluster));
  bool ok = p->wanted != NULL && p->shown != NULL && p->tiles != NULL && p->flags != NULL &&
            p->group != NULL && p->queue != NULL && p->lo != NULL && p->hi != NULL &&
            p->before != NULL && p->cells != NULL && p->cluster_of != NULL &&
            p->clusters != NULL && cells <= UINT16_MAX;
  for (uint32_t i = 0u; ok && i < EINK_MAX_FLIGHT; ++i) {
    p->flights[i].tiles = (uint32_t *)calloc(p->words, sizeof(uint32_t));
    ok = p->flights[i].tiles != NULL;
  }
  if (!ok) {
    eink_planner_destroy(p);
    return NULL;
  }
  memset(p->wanted, 0xFF, pixels);
  memset(p->shown, 0xFF, pixels);
  return p;
}

void eink_planner_destroy(eink_planner *p) {
  if (p == NULL) {
    return;
  }
  free(p->wanted);
  free(p->shown);
  free(p->tiles);
  free(p->flags);
  free(p->group);
  free(p->queue);
  free(p->lo);
  free(p->hi);
  free(p->before);
  free(p->cells);
  free(p->cluster_of);
  free(p->clusters);
  for (uint32_t i = 0u; i < EINK_MAX_FLIGHT; ++i) {
    free(p->flights[i].tiles);
  }
  free(p);
}

void eink_planner_set_mode(eink_planner *p, pocket_eink_waveform mode) { p->mode = mode; }
void eink_planner_set_inverted(eink_planner *p, bool inverted) { p->inverted = inverted; }
void eink_planner_request_swipe(eink_planner *p, pocket_eink_swipe swipe) { p->swipe = swipe; }
const uint8_t *eink_planner_shown(const eink_planner *p) { return p->shown; }

/* ---- Content changes ---- */

enum { GROUP_NONE = 0, GROUP_OPEN, GROUP_DONE, GROUP_A2, GROUP_DU, GROUP_GL16, GROUP_FULL };

/* Move `start` and every GROUP_OPEN entry connected to it to GROUP_DONE.
 * Returns how many there are; p->queue lists them. */
static uint32_t flood(eink_planner *p, uint8_t *group, uint32_t cols, uint32_t rows,
                      uint32_t start) {
  uint32_t head = 0u, tail = 0u;
  p->queue[tail++] = start;
  group[start] = GROUP_DONE;
  while (head < tail) {
    const uint32_t col = p->queue[head] % cols;
    const uint32_t row = p->queue[head] / cols;
    ++head;
    for (uint32_t r = row > 0u ? row - 1u : 0u; r <= min_u32(row + 1u, rows - 1u); ++r) {
      for (uint32_t c = col > 0u ? col - 1u : 0u; c <= min_u32(col + 1u, cols - 1u); ++c) {
        const uint32_t n = r * cols + c;
        if (group[n] == GROUP_OPEN) {
          group[n] = GROUP_DONE;
          p->queue[tail++] = n;
        }
      }
    }
  }
  return tail;
}

/* The tile's content change before `now`. */
static void previous_touch(const tile_state *t, uint64_t now, uint64_t *when, uint8_t *streak) {
  const bool this_frame = t->touched_us == now;
  *when = this_frame ? t->prev_touched_us : t->touched_us;
  *streak = this_frame ? t->prev_streak : t->streak;
}

static void touch_tile(eink_planner *p, uint32_t col, uint32_t row, uint64_t now) {
  tile_state *t = &p->tiles[row * p->cols + col];
  t->dirty = true;
  if (t->touched_us == now) {
    return;
  }
  uint32_t streak = 0u;
  for (uint32_t r = row > 0u ? row - 1u : 0u; r <= min_u32(row + 1u, p->rows - 1u); ++r) {
    for (uint32_t c = col > 0u ? col - 1u : 0u; c <= min_u32(col + 1u, p->cols - 1u); ++c) {
      uint64_t when = 0u;
      uint8_t before = 0u;
      previous_touch(&p->tiles[r * p->cols + c], now, &when, &before);
      if (when != 0u && now - when < EINK_MOTION_US) {
        streak = max_u32(streak, (uint32_t)before + 1u);
      }
    }
  }
  if (t->touched_us == 0u || now - t->touched_us >= EINK_MOTION_US) {
    memset(t->recent, 0, sizeof(t->recent));
  }
  t->prev_touched_us = t->touched_us;
  t->prev_streak = t->streak;
  t->touched_us = now;
  t->streak = (uint8_t)min_u32(streak, MOTION_STREAK);
}

/* The streak of a group listed in p->queue: the longest among its tiles, or 0
 * when too few of them have one. */
static uint8_t group_streak(const eink_planner *p, uint32_t n) {
  uint32_t quick = 0u, longest = 0u;
  for (uint32_t k = 0u; k < n; ++k) {
    const uint32_t streak = p->tiles[p->queue[k]].streak;
    quick += streak > 0u ? 1u : 0u;
    longest = max_u32(longest, streak);
  }
  return quick * MOTION_SHARE >= n ? (uint8_t)longest : 0u;
}

/* Tiles that changed together share their streak. */
static void share_streaks(eink_planner *p, uint64_t now) {
  for (uint32_t i = 0u; i < p->count; ++i) {
    p->group[i] = p->tiles[i].touched_us == now ? GROUP_OPEN : GROUP_NONE;
  }
  for (uint32_t i = 0u; i < p->count; ++i) {
    if (p->group[i] != GROUP_OPEN) {
      continue;
    }
    const uint32_t n = flood(p, p->group, p->cols, p->rows, i);
    const uint8_t streak = group_streak(p, n);
    for (uint32_t k = 0u; k < n; ++k) {
      p->tiles[p->queue[k]].streak = streak;
    }
  }
}

void eink_planner_write(eink_planner *p, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        const uint8_t *src, size_t src_stride, uint64_t now_us) {
  if (x >= p->width || y >= p->height) {
    return;
  }
  const uint32_t x1 = min_u32(p->width, x + w);
  const uint32_t y1 = min_u32(p->height, y + h);
  bool any = false;
  for (uint32_t row = y / EINK_TILE; row * EINK_TILE < y1; ++row) {
    const uint32_t ty0 = max_u32(y, row * EINK_TILE);
    const uint32_t ty1 = min_u32(y1, (row + 1u) * EINK_TILE);
    for (uint32_t col = x / EINK_TILE; col * EINK_TILE < x1; ++col) {
      const uint32_t tx0 = max_u32(x, col * EINK_TILE);
      const uint32_t tx1 = min_u32(x1, (col + 1u) * EINK_TILE);
      bool changed = false;
      for (uint32_t py = ty0; py < ty1; ++py) {
        uint8_t *dst = p->wanted + (size_t)py * p->width + tx0;
        const uint8_t *from = src + (size_t)(py - y) * src_stride + (tx0 - x);
        if (!same_row(dst, from, tx1 - tx0)) {
          copy_row(dst, from, tx1 - tx0);
          changed = true;
        }
      }
      if (changed) {
        touch_tile(p, col, row, now_us);
        any = true;
      }
    }
  }
  if (any) {
    share_streaks(p, now_us);
  }
}

/* ---- Tile rectangles ---- */

static bool rect_contains(const tile_rect *r, uint32_t col, uint32_t row) {
  return col >= r->x0 && col < r->x1 && row >= r->y0 && row < r->y1;
}

static uint32_t rect_area(const tile_rect *r) { return (r->x1 - r->x0) * (r->y1 - r->y0); }

static tile_rect empty_rect(const eink_planner *p) {
  return (tile_rect){p->cols, p->rows, 0u, 0u};
}

static void rect_add(tile_rect *r, uint32_t col, uint32_t row) {
  r->x0 = min_u32(r->x0, col);
  r->y0 = min_u32(r->y0, row);
  r->x1 = max_u32(r->x1, col + 1u);
  r->y1 = max_u32(r->y1, row + 1u);
}

/* Shrink `r` to the tiles of `group` it contains. */
static tile_rect tighten(const eink_planner *p, const tile_rect *r, uint8_t group) {
  tile_rect out = empty_rect(p);
  for (uint32_t row = r->y0; row < r->y1; ++row) {
    for (uint32_t col = r->x0; col < r->x1; ++col) {
      if (p->group[row * p->cols + col] == group) {
        rect_add(&out, col, row);
      }
    }
  }
  return out;
}

/* Area left after the best single cut of `r` along one axis; *cut receives the
 * first line of the second half. */
static uint32_t best_cut(eink_planner *p, const tile_rect *r, uint8_t group, bool by_col,
                         uint32_t *cut) {
  const uint32_t a0 = by_col ? r->x0 : r->y0;
  const uint32_t a1 = by_col ? r->x1 : r->y1;
  const uint32_t b0 = by_col ? r->y0 : r->x0;
  const uint32_t b1 = by_col ? r->y1 : r->x1;
  const uint32_t n = a1 - a0;
  for (uint32_t a = 0u; a < n; ++a) {
    p->lo[a] = b1;
    p->hi[a] = b0;
    for (uint32_t b = b0; b < b1; ++b) {
      const uint32_t col = by_col ? a0 + a : b;
      const uint32_t row = by_col ? b : a0 + a;
      if (p->group[row * p->cols + col] == group) {
        p->lo[a] = min_u32(p->lo[a], b);
        p->hi[a] = max_u32(p->hi[a], b + 1u);
      }
    }
  }
  /* before[a] = area of the tight rectangle around lines [0, a). */
  uint32_t lo = b1, hi = b0, first = n, last = 0u;
  for (uint32_t a = 0u; a < n; ++a) {
    p->before[a] = first < n ? (last - first) * (hi - lo) : 0u;
    if (p->hi[a] > p->lo[a]) {
      lo = min_u32(lo, p->lo[a]);
      hi = max_u32(hi, p->hi[a]);
      first = min_u32(first, a);
      last = a + 1u;
    }
  }
  uint32_t best = UINT32_MAX;
  lo = b1;
  hi = b0;
  first = n;
  last = 0u;
  for (uint32_t a = n - 1u; a > 0u; --a) {
    if (p->hi[a] > p->lo[a]) {
      lo = min_u32(lo, p->lo[a]);
      hi = max_u32(hi, p->hi[a]);
      first = a;
      last = max_u32(last, a + 1u);
    }
    const uint32_t after = first < n ? (last - first) * (hi - lo) : 0u;
    if (p->before[a] + after < best) {
      best = p->before[a] + after;
      *cut = a0 + a;
    }
  }
  return best;
}

/* Cover the tiles of `group` with at most `max` rectangles. */
static uint32_t cover(eink_planner *p, uint8_t group, tile_rect *out, uint32_t max) {
  const tile_rect screen = {0u, 0u, p->cols, p->rows};
  out[0] = tighten(p, &screen, group);
  if (max == 0u || out[0].x1 <= out[0].x0) {
    return 0u;
  }
  uint32_t n = 1u;
  uint32_t total = rect_area(&out[0]);
  while (n < max) {
    uint32_t best_saving = 0u, best_i = 0u, best_at = 0u;
    bool best_by_col = false;
    for (uint32_t i = 0u; i < n; ++i) {
      for (uint32_t axis = 0u; axis < 2u; ++axis) {
        uint32_t at = 0u;
        const uint32_t left = best_cut(p, &out[i], group, axis == 0u, &at);
        const uint32_t area = rect_area(&out[i]);
        if (left < area && area - left > best_saving) {
          best_saving = area - left;
          best_i = i;
          best_at = at;
          best_by_col = axis == 0u;
        }
      }
    }
    if (best_saving < SPLIT_MIN_TILES || best_saving * SPLIT_MIN_SHARE < total) {
      break;
    }
    total -= best_saving;
    tile_rect a = out[best_i];
    tile_rect b = out[best_i];
    if (best_by_col) {
      a.x1 = best_at;
      b.x0 = best_at;
    } else {
      a.y1 = best_at;
      b.y0 = best_at;
    }
    out[best_i] = tighten(p, &a, group);
    out[n++] = tighten(p, &b, group);
  }
  return n;
}

/* ---- Updates in flight ---- */

static bool held(const eink_planner *p, uint32_t i) {
  for (uint32_t k = 0u; k < p->full_count; ++k) {
    if (rect_contains(&p->fulls[k].rect, i % p->cols, i / p->cols)) {
      return true;
    }
  }
  return false;
}

static void land(eink_planner *p, flight_slot *f) {
  for (uint32_t i = 0u; i < p->count; ++i) {
    if ((f->tiles[i / 32u] >> (i % 32u)) & 1u) {
      tile_state *t = &p->tiles[i];
      if (t->flight > 0u && --t->flight == 0u) {
        memset(t->drive, 0, sizeof(t->drive));
      }
    }
  }
  f->active = false;
}

static flight_slot *take_off(eink_planner *p, uint64_t now) {
  for (uint32_t i = 0u; i < EINK_MAX_FLIGHT; ++i) {
    flight_slot *f = &p->flights[i];
    if (!f->active) {
      memset(f->tiles, 0, p->words * sizeof(uint32_t));
      f->active = true;
      f->marker = 0u;
      f->sent_us = now;
      f->rect = empty_rect(p);
      p->last = f;
      return f;
    }
  }
  return NULL;
}

static void board(eink_planner *p, flight_slot *f, uint32_t i) {
  f->tiles[i / 32u] |= 1u << (i % 32u);
  ++p->tiles[i].flight;
  rect_add(&f->rect, i % p->cols, i / p->cols);
}

bool eink_planner_in_flight(const eink_planner *p) {
  for (uint32_t i = 0u; i < EINK_MAX_FLIGHT; ++i) {
    if (p->flights[i].active) {
      return true;
    }
  }
  return false;
}

static void enqueue_full(eink_planner *p, const tile_rect *r, pocket_eink_waveform waveform,
                         eink_reason reason) {
  if (p->full_count == EINK_MAX_FULL) {
    /* Grow the last request rather than losing this one. */
    tile_rect *last = &p->fulls[EINK_MAX_FULL - 1u].rect;
    rect_add(last, r->x0, r->y0);
    rect_add(last, r->x1 - 1u, r->y1 - 1u);
    return;
  }
  p->fulls[p->full_count++] = (full_request){*r, waveform, reason};
}

void eink_planner_request(eink_planner *p, pocket_eink_waveform waveform) {
  p->full_count = 0u;
  const tile_rect screen = {0u, 0u, p->cols, p->rows};
  enqueue_full(p, &screen, waveform, EINK_REASON_REQUEST);
}

void eink_planner_sent(eink_planner *p, uint32_t marker, uint64_t now_us) {
  flight_slot *f = p->last;
  if (f == NULL) {
    return;
  }
  p->last = NULL;
  f->marker = marker;
  f->sent_us = now_us;
  if (marker == 0u) {
    const tile_rect rect = f->rect;
    land(p, f);
    enqueue_full(p, &rect, POCKET_EINK_WAVEFORM_AUTO, EINK_REASON_REQUEST);
  }
}

uint64_t eink_planner_completed(eink_planner *p, uint32_t marker, uint64_t now_us) {
  for (uint32_t i = 0u; marker != 0u && i < EINK_MAX_FLIGHT; ++i) {
    flight_slot *f = &p->flights[i];
    if (f->active && f->marker == marker) {
      const uint64_t elapsed = now_us - f->sent_us;
      land(p, f);
      return elapsed > 0u ? elapsed : 1u;
    }
  }
  return 0u;
}

/* ---- Choosing ---- */

/* Pixel-level flags of a changed tile. */
static uint8_t inspect(const eink_planner *p, uint32_t i) {
  const tile_state *t = &p->tiles[i];
  const uint32_t x0 = (i % p->cols) * EINK_TILE;
  const uint32_t y0 = (i / p->cols) * EINK_TILE;
  const uint32_t w = min_u32(EINK_TILE, p->width - x0);
  const uint32_t h = min_u32(EINK_TILE, p->height - y0);
  uint8_t flags = p->flags[i];
  for (uint32_t y = 0u; y < h; ++y) {
    const uint8_t *want = p->wanted + (size_t)(y0 + y) * p->width + x0;
    const uint8_t *show = p->shown + (size_t)(y0 + y) * p->width + x0;
    if (same_row(want, show, w)) {
      continue;
    }
    for (uint32_t x = 0u; x < w; ++x) {
      if (want[x] == show[x]) {
        continue;
      }
      const uint32_t bit = 1u << x;
      if (want[x] > NEAR_BLACK && want[x] < NEAR_WHITE) {
        flags |= TO_GRAY;
      }
      if (t->drive[y] & bit) {
        flags |= EXACT_BUSY;
      }
      if (to_mono(want[x]) != show[x]) {
        flags |= DIFF_PREVIEW;
        if (!is_mono(show[x])) {
          flags |= FROM_GRAY;
        }
        if (t->recent[y] & bit) {
          flags |= AGAIN;
        }
        if (t->drive[y] & bit) {
          flags |= PREVIEW_BUSY;
        }
      }
    }
  }
  return flags;
}

static bool differs(const eink_planner *p, uint32_t i) {
  const uint32_t x0 = (i % p->cols) * EINK_TILE;
  const uint32_t y0 = (i / p->cols) * EINK_TILE;
  const uint32_t w = min_u32(EINK_TILE, p->width - x0);
  const uint32_t y1 = min_u32(y0 + EINK_TILE, p->height);
  for (uint32_t y = y0; y < y1; ++y) {
    const size_t at = (size_t)y * p->width + x0;
    if (!same_row(p->wanted + at, p->shown + at, w)) {
      return true;
    }
  }
  return false;
}

/* Find the tiles whose wanted pixels are not shown. */
static void scan(eink_planner *p) {
  for (uint32_t i = 0u; i < p->count; ++i) {
    tile_state *t = &p->tiles[i];
    p->flags[i] = 0u;
    if (t->dirty) {
      if (differs(p, i)) {
        p->flags[i] = t->touched_us == t->sent_us ? DIFF_RESIDUAL : DIFF_NEW;
      } else {
        t->dirty = false;
        t->sent_us = t->touched_us;
      }
    }
  }
}

static bool is_fast(pocket_eink_waveform waveform) {
  return waveform == POCKET_EINK_WAVEFORM_A2 || waveform == POCKET_EINK_WAVEFORM_DU;
}

/* Show the wanted pixels of a tile in a PARTIAL update. */
static uint32_t commit_partial(eink_planner *p, flight_slot *f, uint32_t i,
                               pocket_eink_waveform waveform, uint64_t now) {
  const bool preview = is_fast(waveform);
  tile_state *t = &p->tiles[i];
  const uint32_t x0 = (i % p->cols) * EINK_TILE;
  const uint32_t y0 = (i / p->cols) * EINK_TILE;
  const uint32_t w = min_u32(EINK_TILE, p->width - x0);
  const uint32_t h = min_u32(EINK_TILE, p->height - y0);
  uint32_t changed = 0u;
  bool residual = false, cleared = false;
  for (uint32_t y = 0u; y < h; ++y) {
    const uint8_t *want = p->wanted + (size_t)(y0 + y) * p->width + x0;
    uint8_t *show = p->shown + (size_t)(y0 + y) * p->width + x0;
    if (same_row(want, show, w)) {
      continue;
    }
    for (uint32_t x = 0u; x < w; ++x) {
      const uint8_t next = preview ? to_mono(want[x]) : want[x];
      if (want[x] == show[x]) {
        continue;
      }
      if (next != want[x]) {
        residual = true;
      }
      if (next == show[x]) {
        continue;
      }
      if (p->inverted ? next <= NEAR_BLACK && next < show[x]
                      : next >= NEAR_WHITE && next > show[x]) {
        cleared = true;
      }
      show[x] = next;
      t->drive[y] |= (uint16_t)(1u << x);
      t->recent[y] |= (uint16_t)(1u << x);
      ++changed;
    }
  }
  t->sent_us = t->touched_us;
  t->dirty = residual;
  p->flags[i] = residual ? (uint8_t)(DIFF_RESIDUAL | (p->flags[i] & EXACT_BUSY)) : 0u;
  if (changed > 0u) {
    board(p, f, i);
  }
  /* A2 also leaves black lighter than DU or GL16 do. */
  if (cleared || (changed > 0u && waveform == POCKET_EINK_WAVEFORM_A2)) {
    const bool motion = preview && t->streak >= MOTION_STREAK;
    if (t->ghost == GHOST_NONE) {
      t->ghost_us = now;
    }
    t->ghost = (uint8_t)max_u32(t->ghost, motion ? GHOST_MOTION : GHOST_LIGHT);
  }
  return changed;
}

/* Show the wanted pixels of a tile in a FULL update, which drives them all. */
static uint32_t commit_full(eink_planner *p, flight_slot *f, uint32_t i,
                            pocket_eink_waveform waveform) {
  tile_state *t = &p->tiles[i];
  const uint32_t x0 = (i % p->cols) * EINK_TILE;
  const uint32_t y0 = (i / p->cols) * EINK_TILE;
  const uint32_t w = min_u32(EINK_TILE, p->width - x0);
  const uint32_t y1 = min_u32(y0 + EINK_TILE, p->height);
  uint32_t changed = 0u;
  for (uint32_t y = y0; t->dirty && y < y1; ++y) {
    const uint8_t *want = p->wanted + (size_t)y * p->width + x0;
    uint8_t *show = p->shown + (size_t)y * p->width + x0;
    if (same_row(want, show, w)) {
      continue;
    }
    for (uint32_t x = 0u; x < w; ++x) {
      changed += want[x] != show[x] ? 1u : 0u;
    }
    copy_row(show, want, w);
  }
  if (waveform == POCKET_EINK_WAVEFORM_GC16) {
    t->cleans = 0u;
  } else if (changed > 0u || t->ghost != GHOST_NONE) {
    t->cleans = (uint8_t)min_u32(t->cleans + 1u, 255u);
  }
  memset(t->drive, 0xFF, sizeof(t->drive));
  t->ghost = GHOST_NONE;
  t->sent_us = t->touched_us;
  t->dirty = false;
  p->flags[i] = 0u;
  board(p, f, i);
  return changed;
}

static void emit(eink_planner *p, const tile_rect *r, eink_update *out) {
  out->x = r->x0 * EINK_TILE;
  out->y = r->y0 * EINK_TILE;
  out->w = min_u32(p->width, r->x1 * EINK_TILE) - out->x;
  out->h = min_u32(p->height, r->y1 * EINK_TILE) - out->y;
  out->swipe = POCKET_EINK_SWIPE_NONE;
  if (out->reason == EINK_REASON_CONTENT || out->reason == EINK_REASON_PAGE ||
      out->reason == EINK_REASON_REQUEST) {
    out->swipe = p->swipe;
    p->swipe = POCKET_EINK_SWIPE_NONE;
  }
}

/* Send every tile of `group` in one PARTIAL update. */
static bool send_partial(eink_planner *p, uint8_t group, pocket_eink_waveform waveform,
                         eink_reason reason, uint64_t now, eink_update *out) {
  flight_slot *f = take_off(p, now);
  if (f == NULL) {
    return false;
  }
  uint32_t changed = 0u;
  for (uint32_t i = 0u; i < p->count; ++i) {
    if (p->group[i] == group) {
      changed += commit_partial(p, f, i, waveform, now);
    }
  }
  if (changed == 0u) {
    land(p, f);
    p->last = NULL;
    return false;
  }
  out->waveform = waveform;
  out->full = false;
  out->reason = reason;
  out->changed_pixels = changed;
  emit(p, &f->rect, out);
  return true;
}

/* Send the first queued FULL update whose rectangle has nothing in flight. */
static bool send_full(eink_planner *p, uint64_t now, eink_update *out) {
  for (uint32_t k = 0u; k < p->full_count; ++k) {
    const full_request req = p->fulls[k];
    uint32_t worn = 0u;
    bool busy = false;
    for (uint32_t row = req.rect.y0; row < req.rect.y1 && !busy; ++row) {
      for (uint32_t col = req.rect.x0; col < req.rect.x1; ++col) {
        const tile_state *t = &p->tiles[row * p->cols + col];
        if (t->flight > 0u) {
          busy = true;
          break;
        }
        worn += t->cleans + 1u >= EINK_FLASH_EVERY ? 1u : 0u;
      }
    }
    if (busy) {
      continue;
    }
    flight_slot *f = take_off(p, now);
    if (f == NULL) {
      return false;
    }
    pocket_eink_waveform wf = req.waveform;
    if (wf == POCKET_EINK_WAVEFORM_AUTO) {
      wf = worn * 4u >= rect_area(&req.rect) ? POCKET_EINK_WAVEFORM_GC16
                                             : POCKET_EINK_WAVEFORM_GLR16;
    }
    uint32_t changed = 0u;
    for (uint32_t row = req.rect.y0; row < req.rect.y1; ++row) {
      for (uint32_t col = req.rect.x0; col < req.rect.x1; ++col) {
        changed += commit_full(p, f, row * p->cols + col, wf);
      }
    }
    for (uint32_t m = k + 1u; m < p->full_count; ++m) {
      p->fulls[m - 1u] = p->fulls[m];
    }
    --p->full_count;
    /* Dark mode has its own pair: they leave a black background undriven the
     * way GLR16 and GC16 treat a white one. */
    if (p->inverted) {
      wf = wf == POCKET_EINK_WAVEFORM_GC16 ? POCKET_EINK_WAVEFORM_GCK16
                                           : POCKET_EINK_WAVEFORM_GLKW16;
    }
    out->waveform = wf;
    out->full = true;
    out->reason = req.reason;
    out->changed_pixels = changed;
    emit(p, &req.rect, out);
    return true;
  }
  return false;
}

static void enqueue_group(eink_planner *p, uint8_t group, pocket_eink_waveform waveform,
                          eink_reason reason) {
  tile_rect rects[EINK_MAX_FULL];
  const uint32_t n = cover(p, group, rects, EINK_MAX_FULL - p->full_count);
  for (uint32_t k = 0u; k < n; ++k) {
    enqueue_full(p, &rects[k], waveform, reason);
  }
}

typedef enum { STEP_IDLE, STEP_SENT, STEP_QUEUED } step_result;

static step_result content_step(eink_planner *p, uint64_t now, eink_update *out) {
  uint32_t fresh = 0u, moving = 0u;
  for (uint32_t i = 0u; i < p->count; ++i) {
    p->group[i] = GROUP_NONE;
    if ((p->flags[i] & DIFF_NEW) != 0u && !held(p, i)) {
      p->group[i] = GROUP_OPEN;
      ++fresh;
      moving += p->tiles[i].streak >= MOTION_STREAK ? 1u : 0u;
    }
  }
  if (fresh == 0u) {
    return STEP_IDLE;
  }
  const pocket_eink_waveform mode = p->mode;
  if (mode == POCKET_EINK_WAVEFORM_AUTO && fresh * 100u >= p->count * EINK_PAGE_PERCENT &&
      moving * 2u < fresh && p->full_count < EINK_MAX_FULL) {
    const tile_rect screen = {0u, 0u, p->cols, p->rows};
    const tile_rect page = tighten(p, &screen, GROUP_OPEN);
    enqueue_full(p, &page, POCKET_EINK_WAVEFORM_AUTO, EINK_REASON_PAGE);
    return STEP_QUEUED;
  }
  if (mode == POCKET_EINK_WAVEFORM_GLR16 || mode == POCKET_EINK_WAVEFORM_GC16) {
    if (p->full_count == EINK_MAX_FULL) {
      return STEP_IDLE;
    }
    enqueue_group(p, GROUP_OPEN, mode, EINK_REASON_CONTENT);
    return STEP_QUEUED;
  }

  bool any[GROUP_FULL] = {false};
  bool motion_du = false;
  for (uint32_t i = 0u; i < p->count; ++i) {
    if (p->group[i] != GROUP_OPEN) {
      continue;
    }
    const uint32_t n = flood(p, p->group, p->cols, p->rows, i);
    const bool motion = group_streak(p, n) >= MOTION_STREAK;
    uint8_t all = 0u;
    for (uint32_t k = 0u; k < n; ++k) {
      const uint32_t q = p->queue[k];
      p->flags[q] = inspect(p, q);
      all |= p->flags[q];
    }
    uint8_t group = GROUP_DU;
    if (mode == POCKET_EINK_WAVEFORM_A2) {
      group = GROUP_A2;
    } else if (mode == POCKET_EINK_WAVEFORM_DU) {
      group = GROUP_DU;
    } else if (motion) {
      group = (all & AGAIN) != 0u && (all & FROM_GRAY) == 0u ? GROUP_A2 : GROUP_DU;
    } else if ((all & TO_GRAY) != 0u) {
      group = GROUP_GL16;
    }
    const uint8_t busy = group == GROUP_GL16 ? EXACT_BUSY : PREVIEW_BUSY;
    for (uint32_t k = 0u; k < n; ++k) {
      const uint32_t q = p->queue[k];
      if ((p->flags[q] & busy) != 0u) {
        continue; /* Sent with its newest content once the pixels land. */
      }
      p->group[q] = group;
      any[group] = true;
      motion_du = motion_du || (group == GROUP_DU && motion);
    }
  }
  if (any[GROUP_A2] && send_partial(p, GROUP_A2, POCKET_EINK_WAVEFORM_A2, EINK_REASON_MOTION, now,
                                    out)) {
    return STEP_SENT;
  }
  if (any[GROUP_DU] &&
      send_partial(p, GROUP_DU, POCKET_EINK_WAVEFORM_DU,
                   motion_du ? EINK_REASON_MOTION : EINK_REASON_CONTENT, now, out)) {
    return STEP_SENT;
  }
  if (any[GROUP_GL16] && send_partial(p, GROUP_GL16, POCKET_EINK_WAVEFORM_GL16,
                                      EINK_REASON_CONTENT, now, out)) {
    return STEP_SENT;
  }
  return STEP_IDLE;
}

/* Queue cleans for the tiles in GROUP_FULL. A rectangle that covers other tiles
 * still changing waits for them until its ghosting is EINK_GHOST_MAX_US old. */
static bool enqueue_cleans(eink_planner *p, uint64_t now, uint64_t *wake) {
  tile_rect rects[EINK_MAX_FULL];
  const uint32_t n = cover(p, GROUP_FULL, rects, EINK_MAX_FULL);
  bool queued = false;
  for (uint32_t k = 0u; k < n; ++k) {
    uint64_t quiet_at = 0u, limit = UINT64_MAX;
    for (uint32_t row = rects[k].y0; row < rects[k].y1; ++row) {
      for (uint32_t col = rects[k].x0; col < rects[k].x1; ++col) {
        const uint32_t i = row * p->cols + col;
        const tile_state *t = &p->tiles[i];
        if (p->group[i] != GROUP_FULL && t->touched_us != 0u) {
          quiet_at = max_u64(quiet_at, t->touched_us + EINK_QUIET_US);
        }
        if (t->ghost != GHOST_NONE) {
          limit = min_u64(limit, t->ghost_us + EINK_GHOST_MAX_US);
        }
      }
    }
    if (now < quiet_at && now < limit) {
      *wake = min_u64(*wake, min_u64(quiet_at, limit));
      continue;
    }
    enqueue_full(p, &rects[k], POCKET_EINK_WAVEFORM_AUTO, EINK_REASON_CLEAN);
    queued = true;
  }
  return queued;
}

static uint32_t cell_of(const eink_planner *p, uint32_t i) {
  return i / p->cols / CELL_TILES * p->cell_cols + i % p->cols / CELL_TILES;
}

/* Group the tiles that changed recently or need settling into clusters. Returns
 * the number of clusters, 0 when nothing needs settling. */
static uint32_t find_clusters(eink_planner *p, uint64_t now) {
  const uint32_t cells = p->cell_cols * p->cell_rows;
  memset(p->cells, GROUP_NONE, cells);
  bool work = false;
  for (uint32_t i = 0u; i < p->count; ++i) {
    const tile_state *t = &p->tiles[i];
    const bool unsettled =
        (p->flags[i] & DIFF_RESIDUAL) != 0u || t->ghost != GHOST_NONE;
    const bool recent = t->touched_us != 0u && now - t->touched_us < EINK_IDLE_US;
    p->group[i] = (unsettled || recent) && !held(p, i) ? GROUP_OPEN : GROUP_NONE;
    if (p->group[i] == GROUP_OPEN) {
      p->cells[cell_of(p, i)] = GROUP_OPEN;
      work = work || unsettled;
    }
  }
  uint32_t n = 0u;
  for (uint32_t c = 0u; work && c < cells; ++c) {
    if (p->cells[c] == GROUP_OPEN) {
      const uint32_t members = flood(p, p->cells, p->cell_cols, p->cell_rows, c);
      for (uint32_t k = 0u; k < members; ++k) {
        p->cluster_of[p->queue[k]] = (uint16_t)n;
      }
      p->clusters[n++] = (cluster){.oldest_ghost = UINT64_MAX, .oldest_preview = UINT64_MAX};
    }
  }
  for (uint32_t i = 0u; n > 0u && i < p->count; ++i) {
    if (p->group[i] != GROUP_OPEN) {
      continue;
    }
    const tile_state *t = &p->tiles[i];
    cluster *c = &p->clusters[p->cluster_of[cell_of(p, i)]];
    c->changed_at = max_u64(c->changed_at, t->touched_us);
    c->fresh = c->fresh || (p->flags[i] & DIFF_NEW) != 0u;
    if ((p->flags[i] & DIFF_RESIDUAL) != 0u) {
      c->oldest_preview = min_u64(c->oldest_preview, t->touched_us);
    }
    if (t->ghost != GHOST_NONE) {
      c->oldest_ghost = min_u64(c->oldest_ghost, t->ghost_us);
      c->motion = c->motion || t->ghost == GHOST_MOTION;
    }
  }
  return n;
}

/* What a cluster needs now: GROUP_FULL (clean), GROUP_GL16 (restore grays) or
 * nothing. */
static uint8_t cluster_need(const cluster *c, uint64_t now, uint64_t *wake) {
  const uint64_t never = UINT64_MAX;
  if (c->oldest_ghost != never) {
    const uint64_t rest = c->motion ? EINK_QUIET_US : EINK_IDLE_US;
    const uint64_t due = min_u64(c->oldest_ghost + EINK_GHOST_MAX_US,
                                 c->fresh ? never : c->changed_at + rest);
    if (now >= due) {
      return GROUP_FULL; /* This restores the grays too. */
    }
    *wake = min_u64(*wake, due);
  }
  if (c->oldest_preview != never) {
    const uint64_t due = min_u64(c->oldest_preview + EINK_SETTLE_MAX_US,
                                 c->fresh ? never : c->changed_at + EINK_QUIET_US);
    if (now >= due) {
      return GROUP_GL16;
    }
    *wake = min_u64(*wake, due);
  }
  return GROUP_NONE;
}

/* Restore the grays of previews and remove ghosting. */
static step_result settle_step(eink_planner *p, uint64_t now, eink_update *out, uint64_t *wake) {
  if (is_fast(p->mode)) {
    return STEP_IDLE;
  }
  const uint32_t n = find_clusters(p, now);
  if (n == 0u) {
    return STEP_IDLE;
  }
  for (uint32_t c = 0u; c < n; ++c) {
    p->clusters[c].group = cluster_need(&p->clusters[c], now, wake);
  }
  bool refine = false, clean = false;
  for (uint32_t i = 0u; i < p->count; ++i) {
    if (p->group[i] != GROUP_OPEN) {
      continue;
    }
    const tile_state *t = &p->tiles[i];
    const uint8_t need = p->clusters[p->cluster_of[cell_of(p, i)]].group;
    const bool rounded = (p->flags[i] & DIFF_RESIDUAL) != 0u;
    p->group[i] = GROUP_NONE;
    if (need == GROUP_FULL && (rounded || t->ghost != GHOST_NONE)) {
      p->group[i] = GROUP_FULL;
      clean = true;
    } else if (need == GROUP_GL16 && rounded && now >= t->touched_us + EINK_QUIET_US &&
               (inspect(p, i) & EXACT_BUSY) == 0u) {
      p->group[i] = GROUP_GL16;
      refine = true;
    }
  }
  if (refine &&
      send_partial(p, GROUP_GL16, POCKET_EINK_WAVEFORM_GL16, EINK_REASON_SETTLE, now, out)) {
    return STEP_SENT;
  }
  if (clean && p->full_count == 0u && enqueue_cleans(p, now, wake)) {
    return STEP_QUEUED;
  }
  return STEP_IDLE;
}

bool eink_planner_next(eink_planner *p, uint64_t now_us, eink_update *out, uint64_t *wake_us) {
  uint64_t wake = UINT64_MAX;
  bool free_slot = false;
  for (uint32_t i = 0u; i < EINK_MAX_FLIGHT; ++i) {
    flight_slot *f = &p->flights[i];
    if (f->active && now_us >= f->sent_us + EINK_FLIGHT_TIMEOUT_US) {
      land(p, f);
    }
    if (f->active) {
      wake = min_u64(wake, f->sent_us + EINK_FLIGHT_TIMEOUT_US);
    } else {
      free_slot = true;
    }
  }
  *wake_us = wake;
  if (!free_slot) {
    return false;
  }
  scan(p);
  for (;;) {
    if (send_full(p, now_us, out)) {
      return true;
    }
    step_result step = content_step(p, now_us, out);
    if (step == STEP_IDLE) {
      step = settle_step(p, now_us, out, wake_us);
    }
    if (step != STEP_QUEUED) {
      return step == STEP_SENT;
    }
  }
}

const char *eink_reason_name(eink_reason reason) {
  switch (reason) {
  case EINK_REASON_CONTENT:
    return "content";
  case EINK_REASON_MOTION:
    return "motion";
  case EINK_REASON_SETTLE:
    return "settle";
  case EINK_REASON_CLEAN:
    return "clean";
  case EINK_REASON_PAGE:
    return "page";
  case EINK_REASON_REQUEST:
    return "request";
  default:
    return "unknown";
  }
}

/* SPDX-License-Identifier: MIT */
#include "epd_display.h"

#include <rtthread.h>
#include <string.h>

#include "bf0_hal.h"
#include "epd_blit.h"
#include "epd_page.h"
#include "epd_panel.h"
#include "epd_stream.h"
#include "epd_tone.h"
#include "epd_transition.h"
#include "mem_section.h"
#include "rtconfig.h"

#ifndef POCKET_PIXEL_FORMAT_GRAY8_CLASS
#error "This PocketJS has no Gray8Class render target; see targets/sifli-sf32lb57-epd-gyd7n6/README.md"
#endif

/* PocketJS hands rows of images to the display from the version that has this
 * flag on. */
#if defined(POCKET_DISPLAY_GRAY_BLIT) && defined(EPD_EPIC_BLIT)
#define BLIT POCKET_DISPLAY_GRAY_BLIT
#else
#define BLIT 0u
#endif

_Static_assert(EPD_TONE_AREA == POCKET_PIXEL_CLASS_TONE &&
                   EPD_TONE_EDGE == POCKET_PIXEL_CLASS_EDGE &&
                   EPD_TONE_DARK_INK == POCKET_PIXEL_CLASS_DARK_INK &&
                   EPD_TONE_LIGHT_INK == POCKET_PIXEL_CLASS_LIGHT_INK,
               "pixel classes");
_Static_assert(EPD_TONE_INK_GRAY == EPD_PAGE_INK_GRAY && EPD_TONE_AREA_GRAY == EPD_PAGE_AREA_GRAY &&
                   EPD_TONE_DITHER == EPD_PAGE_DITHER,
               "block flags");
_Static_assert(EPD_DISPLAY_WIDTH == EPD_HEIGHT && EPD_DISPLAY_HEIGHT == EPD_WIDTH &&
                   EPD_DISPLAY_STRIP_ROWS == EPD_BLOCK && EPD_TONE_SIDE == EPD_BLOCK &&
                   EPD_PAGE_SIDE == EPD_BLOCK &&
                   EPD_PAGE_WIDTH == EPD_DISPLAY_WIDTH && EPD_PAGE_HEIGHT == EPD_DISPLAY_HEIGHT,
               "the screen is the panel turned by 90 degrees");

/* A block converges when it has not changed for this long. */
#define STILL_MS 1000u
/* A full refresh clears ghosting after this many screens of changed pixels,
 * when the screen has been still for REFRESH_STILL_MS. */
#define REFRESH_SCREENS 12u
#define REFRESH_STILL_MS 5000u
/* Rails stay up between changes: powering up delays a change by 53 ms. */
#define KEEP_ALIVE_MS 3000u
#define PANEL_CELSIUS 22

#define STRIPS EPD_BLOCK_COLUMNS /* of the screen, top to bottom */
#define COLUMNS EPD_BLOCK_ROWS   /* blocks across a strip, left to right */
#define MAX_RECTS 4u

/* Column c of the screen's blocks is gate block row 21 - c. */
static inline unsigned gate_block(unsigned column) { return COLUMNS - 1u - column; }
/* The last column is narrower. */
static inline unsigned block_width(unsigned column) {
  const unsigned x = column * EPD_BLOCK;
  return EPD_DISPLAY_WIDTH - x < EPD_BLOCK ? EPD_DISPLAY_WIDTH - x : EPD_BLOCK;
}

static uint8_t strip[EPD_DISPLAY_STRIP_BYTES] __attribute__((aligned(4)));
static pocket_rect strip_region;
static pocket_surface strip_surface;

static uint32_t wants[STRIPS];    /* bit c: the block is not at its gray */
static uint32_t selected[STRIPS]; /* blocks of the open convergence batch */
static uint32_t blank[STRIPS];    /* bit c: the block is white paper and at rest there */
static rt_tick_t changed[STRIPS][COLUMNS];
static rt_tick_t last_change;
/* Keep the levels of repainted blocks until the last strip has arrived.
 * Ordinary black and white animation does not touch this buffer. */
L2_NON_RET_BSS_SECT(epd_levels,
                    ALIGN(32) static uint8_t levels[STRIPS][COLUMNS][EPD_BLOCK * EPD_BLOCK]);
/* 208 KB: what the application drew. */
L2_NON_RET_BSS_SECT(epd_page, static epd_page drawn);
static uint32_t moved[STRIPS];   /* bit c: the block moved and is not sent yet */
static uint32_t scrolling[STRIPS]; /* vertical move including the newly exposed strip */
static uint32_t repaint[STRIPS]; /* bit c: the application has to draw it again */
static uint32_t painted[STRIPS]; /* bit c: received a strip for this block */
/* At fixed screen coordinates, before the page is scrolled or repainted. */
L2_NON_RET_BSS_SECT(epd_solid,
                    ALIGN(32) static uint32_t previous_solid[STRIPS][COLUMNS][EPD_BLOCK]);
static uint32_t pending[STRIPS];
static uint32_t kept[STRIPS]; /* only these blocks have a nonempty previous_solid mask */
static rt_tick_t scroll_interval, last_scroll;
static bool scroll, paced, light_scroll_text;
static bool converging;
static uint64_t refreshed_at, next_token;
static epd_display_stats stats;

/* ---- Strips ----------------------------------------------------------------- */

static int32_t descriptor(void *context, pocket_display_descriptor *out) {
  (void)context;
  if (out == NULL || out->struct_size < sizeof(*out))
    return POCKET_STATUS_INVALID;
  *out = (pocket_display_descriptor){
      .struct_size = sizeof(*out),
      .role = POCKET_DISPLAY_ROLE_PRIMARY,
      .width = EPD_DISPLAY_WIDTH,
      .height = EPD_DISPLAY_HEIGHT,
      .pixel_format = POCKET_PIXEL_FORMAT_GRAY8_CLASS,
      .stride_bytes = EPD_DISPLAY_WIDTH * 2u,
      .target_kind = POCKET_TARGET_CPU_VISIBLE,
      .flags = POCKET_DISPLAY_FRAME_STORAGE | POCKET_DISPLAY_PARTIAL_REFRESH |
               POCKET_DISPLAY_RETAINED_MOVE | BLIT,
      /* Damage covers whole blocks: the streaming core writes them. */
      .refresh_width = EPD_BLOCK,
      .refresh_height = EPD_BLOCK,
      .window_x_alignment = EPD_BLOCK,
      .window_y_alignment = EPD_BLOCK,
      .vsync_source = POCKET_VSYNC_NONE};
  return POCKET_STATUS_OK;
}

static int32_t identity(void *context, pocket_buffer_identity *out) {
  (void)context;
  if (out == NULL || out->struct_size < sizeof(*out))
    return POCKET_STATUS_INVALID;
  *out = (pocket_buffer_identity){.struct_size = sizeof(*out), .buffer = 1, .generation = 1};
  return POCKET_STATUS_OK;
}

static int32_t acquire(void *context, const pocket_rect *region, pocket_target *out) {
  (void)context;
  if (region == NULL || region->struct_size < sizeof(*region) || out == NULL ||
      out->struct_size < sizeof(*out) || region->x != 0u || region->width != EPD_DISPLAY_WIDTH ||
      region->height == 0u || region->height > EPD_DISPLAY_STRIP_ROWS ||
      region->y % EPD_BLOCK != 0u || region->y >= EPD_DISPLAY_HEIGHT)
    return POCKET_STATUS_INVALID;
  strip_region = (pocket_rect){.struct_size = sizeof(strip_region),
                               .x = 0,
                               .y = region->y,
                               .width = region->width,
                               .height = region->height};
  strip_surface = (pocket_surface){.struct_size = sizeof(strip_surface),
                                   .pixels = strip,
                                   .byte_length = region->height * EPD_DISPLAY_WIDTH * 2u,
                                   .region = &strip_region,
                                   .stride_bytes = EPD_DISPLAY_WIDTH * 2u,
                                   .pixel_format = POCKET_PIXEL_FORMAT_GRAY8_CLASS};
  *out = (pocket_target){.struct_size = sizeof(*out),
                         .kind = POCKET_TARGET_CPU_VISIBLE,
                         .region = &strip_region,
                         .pixel_format = POCKET_PIXEL_FORMAT_GRAY8_CLASS,
                         .surface = &strip_surface};
  return POCKET_STATUS_OK;
}

#if BLIT
/* The rasterizer asks where it is about to draw an image as it is. */
static int32_t blit(void *context, const pocket_gray_blit *b) {
  (void)context;
  if (b == NULL || b->struct_size < sizeof(*b))
    return POCKET_STATUS_INVALID;
  /* The rows lie in the strip. */
  const uintptr_t at = (uintptr_t)b->pixels - (uintptr_t)strip;
  if (b->width == 0u || b->height == 0u || b->pixel_format != POCKET_PIXEL_FORMAT_GRAY8_CLASS ||
      at >= sizeof(strip) || b->stride_bytes / 2u < b->width ||
      b->height > EPD_DISPLAY_STRIP_ROWS ||
      (b->height - 1u) * b->stride_bytes + 2u * (size_t)b->width > sizeof(strip) - at ||
      (b->format != POCKET_TEX_FORMAT_GRAY8 && b->format != POCKET_TEX_FORMAT_INDEXED8) ||
      (b->format == POCKET_TEX_FORMAT_INDEXED8) != (b->palette != NULL))
    return POCKET_STATUS_INVALID;
  const epd_blit_rows rows = {.pixels = b->pixels,
                              .stride = b->stride_bytes,
                              .width = b->width,
                              .height = b->height,
                              .texels = b->texels,
                              .texel_bytes = b->texel_byte_length,
                              .texel_width = b->texel_width,
                              .x = b->x,
                              .y = b->y,
                              .palette = b->palette,
                              .revision = b->revision};
  return epd_blit_draw(&rows) ? POCKET_STATUS_OK : POCKET_STATUS_UNSUPPORTED;
}
#endif

/* Is all of the block white area? Most of what is redrawn around moving text. */
static bool white_area(const uint8_t *pixels, unsigned width) {
  const uint32_t white = 0x00ff00ffu | (uint32_t)EPD_TONE_AREA * 0x01000100u;
  for (unsigned y = 0; y < EPD_BLOCK; ++y, pixels += EPD_DISPLAY_WIDTH * 2u) {
    const uint32_t *pairs = (const uint32_t *)(const void *)pixels;
    uint32_t all = white, any = white;
    for (const uint32_t *const end = pairs + width / 2u; pairs != end; pairs += 2) {
      const uint32_t first = pairs[0], second = pairs[1];
      all &= first & second;
      any |= first | second;
    }
    if (all != any)
      return false;
  }
  return true;
}

static uint32_t fast[EPD_BLOCK], solid[EPD_BLOCK]; /* of one block: the rails, the area colors */

static void write_block(unsigned row, unsigned column) {
  const unsigned x = column * EPD_BLOCK;
  const unsigned width = block_width(column);
  const uint8_t *const pixels = strip + 2u * x;
  const uint32_t bit = 1u << column;
  ++stats.blocks;
  const bool white = white_area(pixels, width);
  if (white) {
    epd_page_put_white(row, column);
    if ((blank[row] & bit) != 0u) {
      painted[row] &= ~bit;
      return;
    }
  } else {
    const unsigned about = epd_tone_rails(pixels, EPD_DISPLAY_WIDTH * 2u, width, fast, solid);
    epd_page_put(row, column, fast, solid, about);
  }
  painted[row] |= bit;
  if ((converging && (selected[row] & bit) != 0u) || epd_stream_has_gray(row, gate_block(column))) {
    uint8_t *const gray = levels[row][column];
    if (white)
      memset(gray, 15, EPD_BLOCK * EPD_BLOCK);
    else
      epd_tone_levels(pixels, EPD_DISPLAY_WIDTH * 2u, width, gray);
  }
}

/* ---- Content that moved -------------------------------------------------------- */

/* The runtime asks before it draws, when content has only moved: a list that is
 * scrolled. */
static int32_t move_pixels(void *context, const pocket_rect *destination, int32_t dx, int32_t dy) {
  (void)context;
  const pocket_rect *const r = destination;
  if (r == NULL || r->struct_size < sizeof(*r) || r->width == 0u || r->height == 0u ||
      r->width > EPD_DISPLAY_WIDTH || r->x > EPD_DISPLAY_WIDTH - r->width ||
      r->height > EPD_DISPLAY_HEIGHT || r->y > EPD_DISPLAY_HEIGHT - r->height ||
      (int64_t)r->x - dx < 0 || (int64_t)r->x + r->width - dx > (int64_t)EPD_DISPLAY_WIDTH ||
      (int64_t)r->y - dy < 0 || (int64_t)r->y + r->height - dy > (int64_t)EPD_DISPLAY_HEIGHT)
    return POCKET_STATUS_INVALID;
  const epd_page_rect to = {
      .x0 = r->x, .y0 = r->y, .x1 = r->x + r->width, .y1 = r->y + r->height};
  if (!epd_page_movable(&to, dx, dy))
    return POCKET_STATUS_UNSUPPORTED;
  const uint32_t started = HAL_DBG_DWT_GetCycles();
  epd_page_move(&to, dx, dy, moved);
  scroll |= dy != 0 && dx == 0;
  /* The page has no grays. A pixel that moved goes to its rail and converges
   * later, but one beside the destination keeps its gray: draw it again. */
  const unsigned left = to.x0 / EPD_BLOCK, right = (to.x1 - 1u) / EPD_BLOCK;
  if (light_scroll_text && dy != 0 && dx == 0) {
    /* The runtime repaints the exposed strip and sometimes the boundaries.
     * Keep those strokes on the same timing as the ones copied by the move. */
    const unsigned top = dy > 0 ? to.y0 - dy : to.y0;
    const unsigned bottom = dy < 0 ? to.y1 - dy : to.y1;
    const uint32_t columns = (2u << right) - (1u << left);
    for (unsigned row = top / EPD_BLOCK; row * EPD_BLOCK < bottom; ++row)
      scrolling[row] |= columns;
  }
  for (unsigned row = to.y0 / EPD_BLOCK; row * EPD_BLOCK < to.y1; ++row)
    for (unsigned column = left; column <= right; ++column) {
      const unsigned x = column * EPD_BLOCK, y = row * EPD_BLOCK;
      const bool whole = to.x0 <= x && to.x1 >= x + block_width(column) && to.y0 <= y &&
                         to.y1 >= y + EPD_BLOCK;
      if (!whole && epd_stream_has_gray(row, gate_block(column)))
        repaint[row] |= 1u << column;
    }
  stats.move_cycles += HAL_DBG_DWT_GetCycles() - started;
  ++stats.moves;
  return POCKET_STATUS_OK;
}

/* No change in the next presentation confirms the white pixels too. */
static void finish_erasures(unsigned row, uint32_t blocks) {
  for (; blocks != 0u; blocks &= blocks - 1u) {
    const unsigned column = (unsigned)__builtin_ctz(blocks);
    /* Only deferred erasures still differ from the retained page. */
    epd_page_get(row, column, fast, NULL);
    epd_stream_send(row, gate_block(column), fast, fast);
    pending[row] &= ~(1u << column);
    changed[row][column] = last_change = rt_tick_get();
  }
}

static void send_block(unsigned row, unsigned column) {
  const unsigned gate = gate_block(column);
  const uint32_t bit = 1u << column;
  const bool shifted = (moved[row] & bit) != 0u;
  const bool converge = converging && (selected[row] & bit) != 0u && !shifted;
  const unsigned about = epd_page_get(row, column, fast, solid);
  const uint8_t *gray = NULL;
  if (shifted) {
    /* Moved pixels go directly to the rails, including old grays. */
    ++stats.moved;
  } else if (converge || epd_stream_has_gray(row, gate)) {
    gray = levels[row][column];
  }

  uint32_t *const keep = previous_solid[row][column];
  unsigned result = epd_stream_write_pending(row, gate, fast, gray, converge, 0,
                                             (kept[row] & bit) != 0u ? keep : NULL,
                                             (scrolling[row] & bit) != 0u ? solid : NULL);
  /* A scrolling glyph on paper never needs this PSRAM load or store. */
  uint32_t any = 0;
  for (unsigned i = 0; i < block_width(column); ++i) {
    solid[i] = epd_keep_black(fast[i], solid[i]);
    any |= solid[i];
  }
  if (any != 0u) {
    memcpy(keep, solid, block_width(column) * sizeof(*keep));
    kept[row] |= bit;
  } else {
    kept[row] &= ~bit;
  }
  if ((result & EPD_PENDING_WHITE) != 0u)
    pending[row] |= bit;
  else
    pending[row] &= ~bit;
  if (gray == NULL && (about & (EPD_PAGE_INK_GRAY | EPD_PAGE_AREA_GRAY)) != 0u)
    result |= EPD_WANTS_GRAY;
  /* A new gray can have the same fast rail as the old color. It still needs
   * a full still interval before a gray waveform is allowed to start. */
  if ((result & (EPD_WROTE | EPD_PENDING_WHITE)) != 0u ||
      ((result & EPD_WANTS_GRAY) != 0u && (wants[row] & bit) == 0u))
    changed[row][column] = last_change = rt_tick_get();
  if ((result & EPD_WANTS_GRAY) != 0u)
    wants[row] |= bit;
  else
    wants[row] &= ~bit;
  if (about == EPD_PAGE_WHITE && (wants[row] & bit) == 0u)
    blank[row] |= bit;
  else
    blank[row] &= ~bit;
}

/* Only pace retained vertical moves. Wait after drawing, before the first
 * write, with the panel thread free to keep scanning. Never catch up a late
 * update by shortening the next one. */
static void pace_scroll(void) {
  if (!scroll || scroll_interval == 0u)
    return;
  const rt_tick_t elapsed = rt_tick_get() - last_scroll;
  if (paced && elapsed < scroll_interval)
    rt_thread_delay(scroll_interval - elapsed);
  last_scroll = rt_tick_get();
  paced = true;
}

static void send_frame(void) {
  pace_scroll();
  scroll = false;
  const uint32_t started = HAL_DBG_DWT_GetCycles();
  epd_stream_update_begin();
  for (unsigned row = 0; row < STRIPS; ++row) {
    const uint32_t updates = painted[row] | moved[row];
    finish_erasures(row, pending[row] & ~updates);
    for (uint32_t left = updates; left != 0u; left &= left - 1u)
      send_block(row, (unsigned)__builtin_ctz(left));
    painted[row] = moved[row] = scrolling[row] = 0;
  }
  epd_stream_update_end();
  stats.write_cycles += HAL_DBG_DWT_GetCycles() - started;
}

static int32_t flush(void *context, const pocket_rect *regions, size_t count, uint64_t *token) {
  (void)context;
  if (regions == NULL || token == NULL)
    return POCKET_STATUS_INVALID;
  const unsigned row = strip_region.y / EPD_BLOCK;
  uint32_t blocks = 0;
  const pocket_rect *r = regions;
  for (size_t i = 0; i < count; ++i) {
    if (r->struct_size < sizeof(*r) || r->width == 0u || r->width > EPD_DISPLAY_WIDTH ||
        r->x > EPD_DISPLAY_WIDTH - r->width || r->x % EPD_BLOCK != 0u ||
        r->y != strip_region.y || r->height != strip_region.height)
      return POCKET_STATUS_INVALID;
    for (uint32_t x = r->x; x < r->x + r->width; x += EPD_BLOCK)
      blocks |= 1u << (x / EPD_BLOCK);
    r = (const pocket_rect *)(const void *)((const uint8_t *)r + r->struct_size);
  }
  const uint32_t started = HAL_DBG_DWT_GetCycles();
  moved[row] &= ~blocks;
  repaint[row] &= ~blocks;
  for (unsigned column = 0; column < COLUMNS; ++column)
    if ((blocks >> column & 1u) != 0u)
      write_block(row, column);
  stats.tone_cycles += HAL_DBG_DWT_GetCycles() - started;
  ++stats.flushes;
  *token = ++next_token;
  return POCKET_STATUS_OK;
}

/* The page and levels own every pixel when flush returns. */
static int32_t wait(void *context, uint64_t token) {
  (void)context;
  return token == next_token ? POCKET_STATUS_OK : POCKET_STATUS_INVALID;
}

/* ---- Convergence ------------------------------------------------------------- */

/* Select the blocks that have come to rest on a rail and are not at their gray. */
static bool select_still(void) {
  if (converging || epd_panel_status() != EPD_PANEL_READY || !epd_stream_converge_idle())
    return false;
  const rt_tick_t now = rt_tick_get(), still = rt_tick_from_millisecond(STILL_MS);
  bool any = false;
  for (unsigned row = 0; row < STRIPS; ++row) {
    selected[row] = 0;
    for (uint32_t left = wants[row] & ~(moved[row] | pending[row]); left != 0u; left &= left - 1u) {
      const unsigned column = (unsigned)__builtin_ctz(left);
      if (now - changed[row][column] < still || epd_stream_block_busy(row, gate_block(column)))
        continue;
      selected[row] |= 1u << column;
      any = true;
    }
  }
  return any && epd_page_still(wants, selected) && epd_stream_converge_open();
}

/* The runtime asks once per present, before it draws: repaint the blocks that
 * converge now and those that a move could not finish. */
static int32_t host_damage(void *context, pocket_rect *out, size_t capacity, size_t *count) {
  (void)context;
  if (out == NULL || count == NULL)
    return POCKET_STATUS_INVALID;
  *count = 0;
  if (capacity == 0u)
    return POCKET_STATUS_OK;
  converging = select_still() || converging;
  uint32_t blocks[STRIPS], any = 0;
  for (unsigned row = 0; row < STRIPS; ++row)
    any |= blocks[row] = repaint[row] | (converging ? selected[row] : 0u);
  if (any == 0u)
    return POCKET_STATUS_OK;
  epd_page_box boxes[MAX_RECTS];
  const unsigned boxed =
      epd_page_cover(blocks, boxes, capacity < MAX_RECTS ? (unsigned)capacity : MAX_RECTS);
  for (unsigned i = 0; i < boxed; ++i) {
    const uint32_t right = boxes[i].right * EPD_BLOCK;
    const uint32_t x = boxes[i].left * EPD_BLOCK;
    out[i] = (pocket_rect){.struct_size = sizeof(out[i]),
                           .x = x,
                           .y = boxes[i].top * EPD_BLOCK,
                           .width = (right < EPD_DISPLAY_WIDTH ? right : EPD_DISPLAY_WIDTH) - x,
                           .height = (boxes[i].end - boxes[i].top) * EPD_BLOCK};
  }
  *count = boxed;
  return POCKET_STATUS_OK;
}

/* ---- API ------------------------------------------------------------------------ */

bool epd_display_init(void) {
  const epd_panel_config config = {
      .fallback_vcom_mv = EPD_VCOM_MV, .celsius = PANEL_CELSIUS, .keep_alive_ms = KEEP_ALIVE_MS};
  epd_tone_init();
  epd_page_init(&drawn);
  memset(kept, 0, sizeof(kept));
  memset(pending, 0, sizeof(pending));
#if BLIT
  if (!epd_blit_init())
    rt_kprintf("[epd] the 2D engine does not draw as the rasterizer: the CPU draws images\n");
#endif
  return epd_panel_start(&config);
}

bool epd_display_ready(void) {
  const epd_panel_state state = epd_panel_status();
  /* Changes made during a fault are driven when the panel recovers. */
  return state == EPD_PANEL_READY || state == EPD_PANEL_FAULT;
}

void epd_display_scroll_interval(uint32_t ms, bool light_text) {
  scroll_interval = rt_tick_from_millisecond(ms);
  light_scroll_text = light_text;
  paced = false;
}

static uint32_t waiting(void) {
  uint32_t total = 0;
  for (unsigned row = 0; row < STRIPS; ++row)
    total += (uint32_t)__builtin_popcount(wants[row]);
  return total;
}

void epd_display_presented(void) {
  send_frame();
  if (converging) {
    uint32_t frames;
    const uint8_t(*const drive)[EPD_CONVERGE_CODES] = epd_panel_converge_drive(&frames);
    epd_stream_converge_run(drive, frames);
    converging = false;
    ++stats.batches;
  }
  if (rt_tick_get() - last_change < rt_tick_from_millisecond(REFRESH_STILL_MS))
    return;
  epd_stream_stats stream;
  epd_stream_stats_get(&stream);
  if (stream.changed - refreshed_at >= (uint64_t)REFRESH_SCREENS * EPD_PIXELS && waiting() == 0u)
    epd_display_refresh();
}

void epd_display_refresh(void) {
  if (epd_panel_status() != EPD_PANEL_READY)
    return;
  /* The whole-panel waveform takes a snapshot of the rails. */
  epd_stream_update_begin();
  for (unsigned row = 0; row < STRIPS; ++row)
    finish_erasures(row, pending[row]);
  epd_stream_update_end();
  epd_stream_stats stream;
  epd_stream_stats_get(&stream);
  refreshed_at = stream.changed;
  epd_panel_refresh();
}

bool epd_display_set_vcom(uint32_t mv) { return epd_panel_set_vcom(mv); }

void epd_display_stats_get(epd_display_stats *out) {
  *out = stats;
  out->waiting = waiting();
}

static const pocket_display_output_v1 DISPLAY = {.struct_size = sizeof(DISPLAY),
                                                 .descriptor = descriptor,
                                                 .acquire = acquire,
                                                 .flush = flush,
                                                 .wait = wait,
                                                 .frame_identity = identity,
                                                 .move_pixels = move_pixels,
                                                 .host_damage = host_damage,
#if BLIT
                                                 .blit = blit,
#endif
};

const pocket_display_output_v1 *epd_display_vtable(void) { return &DISPLAY; }

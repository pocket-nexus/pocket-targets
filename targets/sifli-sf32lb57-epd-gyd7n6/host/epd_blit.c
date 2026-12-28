/* SPDX-License-Identifier: MIT */
#include "epd_blit.h"

#include <string.h>

#include "epd_blit_port.h"

/* Textures the engine can read: written out of the data cache once per
 * revision. */
#define TEXTURES 16u
/* The engine is left alone after this many runs that did not end. */
#define FAULTS 3u

/* The palette the engine holds. */
static struct {
  const uint8_t *palette; /* NULL: a texel is its gray */
  uint64_t revision;
  bool loaded;
} table;
static uint32_t colors[256];
/* The last palette with an alpha between 0 and 255, which the rasterizer blends. */
static struct {
  const uint8_t *palette;
  uint64_t revision;
} blended;
static struct {
  const uint8_t *texels;
  size_t bytes;
} cleaned[TEXTURES];
static uint64_t cleaned_revision;
static unsigned cleaned_count, cleaned_next;
static bool off;
static epd_blit_stats stats;

/* The color the engine writes as the word whose low byte is `gray` and whose
 * high byte is 0, the class of an area color: 5 bits of red, 6 of green and 5
 * of blue, each the high bits of its 8. */
static inline uint32_t color_of(uint32_t gray) {
  return 0xff000000u | (gray >> 5) << 10 | (gray & 31u) << 3;
}

/* Write the palette to the engine if the engine does not hold it. False: the
 * palette blends. */
static bool load(const uint8_t *palette, uint64_t revision) {
  if (palette == NULL)
    revision = 0;
  if (table.loaded && table.palette == palette && table.revision == revision)
    return true;
  for (unsigned i = 0; i < 256u; ++i) {
    const unsigned alpha = palette == NULL ? 255u : palette[4u * i + 3u];
    if (alpha == 255u) {
      colors[i] = color_of(palette == NULL ? i : palette[4u * i]);
    } else if (alpha == 0u) {
      colors[i] = 0; /* the pixel below, which is the target's */
    } else {
      blended.palette = palette;
      blended.revision = revision;
      return false;
    }
  }
  epd_blit_port_table(colors);
  ++stats.tables;
  table.palette = palette;
  table.revision = revision;
  table.loaded = true;
  return true;
}

/* The CPU wrote the texture, and some of it may be in the data cache alone. */
static void clean(const uint8_t *texels, size_t bytes, uint64_t revision) {
  if (revision != cleaned_revision) {
    cleaned_revision = revision;
    cleaned_count = cleaned_next = 0;
  }
  for (unsigned i = 0; i < cleaned_count; ++i)
    if (cleaned[i].texels == texels && cleaned[i].bytes >= bytes)
      return;
  epd_blit_port_clean(texels, bytes);
  ++stats.cleans;
  unsigned at = cleaned_count;
  if (at < TEXTURES) {
    ++cleaned_count;
  } else {
    at = cleaned_next;
    cleaned_next = (cleaned_next + 1u) % TEXTURES;
  }
  cleaned[at].texels = texels;
  cleaned[at].bytes = bytes;
}

static bool usable(const epd_blit_rows *r) {
  if (off || r->width == 0u || r->height == 0u ||
      (uint64_t)r->width * r->height < EPD_BLIT_MIN_PIXELS)
    return false;
  /* Pixels are 16-bit words of the engine, and rows are within a layer's reach. */
  if (((uintptr_t)r->pixels & 1u) != 0u || (r->stride & 1u) != 0u ||
      r->stride > EPD_BLIT_STRIDE || r->stride / 2u < r->width ||
      r->texel_width > EPD_BLIT_STRIDE || !epd_blit_port_direct(r->pixels))
    return false;
  if (r->x > r->texel_width || r->width > r->texel_width - r->x ||
      ((uint64_t)r->y + r->height - 1u) * r->texel_width + r->x + r->width > r->texel_bytes)
    return false;
  return r->palette == NULL || r->palette != blended.palette || r->revision != blended.revision;
}

/* Parts of at most EPD_BLIT_SIDE that differ by at most one. */
static inline uint32_t parts_of(uint32_t length) {
  return (length + EPD_BLIT_SIDE - 1u) / EPD_BLIT_SIDE;
}
static inline uint32_t part_start(uint32_t length, uint32_t parts, uint32_t part) {
  return (uint32_t)((uint64_t)length * part / parts);
}

static bool draw(const epd_blit_rows *r) {
  if (!epd_blit_port_open())
    table.loaded = false;
  bool drawn = load(r->palette, r->revision);
  if (drawn) {
    clean(r->texels, r->texel_bytes, r->revision);
    const uint32_t across = parts_of(r->width), down = parts_of(r->height);
    for (uint32_t row = 0; drawn && row < down; ++row)
      for (uint32_t column = 0; column < across; ++column) {
        const uint32_t x = part_start(r->width, across, column);
        const uint32_t y = part_start(r->height, down, row);
        const epd_blit_job job = {
            .texels = r->texels + (size_t)(r->y + y) * r->texel_width + r->x + x,
            .texel_stride = r->texel_width,
            .pixels = r->pixels + (size_t)y * r->stride + 2u * (size_t)x,
            .stride = (uint32_t)r->stride,
            .width = part_start(r->width, across, column + 1u) - x,
            .height = part_start(r->height, down, row + 1u) - y};
        ++stats.jobs;
        if (!epd_blit_port_run(&job)) {
          /* The rasterizer draws the rows: what the engine wrote of them is
           * written again. */
          table.loaded = false;
          if (++stats.faults >= FAULTS)
            off = true;
          drawn = false;
          break;
        }
      }
  }
  epd_blit_port_close();
  return drawn;
}

bool epd_blit_draw(const epd_blit_rows *rows) {
  if (!usable(rows)) {
    ++stats.declined;
    return false;
  }
  const uint32_t started = epd_blit_port_cycles();
  if (!draw(rows)) {
    ++stats.declined;
    return false;
  }
  ++stats.drawn;
  stats.pixels += rows->width * rows->height;
  stats.cycles += epd_blit_port_cycles() - started;
  return true;
}

/* ---- The engine against the rasterizer ---------------------------------------- */

#define CHECK_WIDTH 37u
#define CHECK_HEIGHT 7u
#define CHECK_STRIDE (2u * (CHECK_WIDTH + 3u))
_Static_assert(CHECK_WIDTH * CHECK_HEIGHT > 256u && CHECK_WIDTH * CHECK_HEIGHT >= EPD_BLIT_MIN_PIXELS,
               "every index is drawn");

/* What the rasterizer writes. */
static void reference(uint8_t *pixels, const uint8_t *texels, const uint8_t *palette) {
  for (unsigned y = 0; y < CHECK_HEIGHT; ++y)
    for (unsigned x = 0; x < CHECK_WIDTH; ++x) {
      const unsigned texel = texels[y * (CHECK_WIDTH + 1u) + x];
      if (palette == NULL || palette[4u * texel + 3u] == 255u) {
        pixels[y * CHECK_STRIDE + 2u * x] = palette == NULL ? (uint8_t)texel : palette[4u * texel];
        pixels[y * CHECK_STRIDE + 2u * x + 1u] = 0;
      }
    }
}

/* The engine draws every index as the rasterizer does, with a palette that
 * leaves pixels and without one, from an odd address and to rows with a gap.
 * A chip whose engine differs keeps the rasterizer's loop. */
static bool check(void) {
  /* A row begins one texel in: at an odd address. */
  uint8_t texels[(CHECK_WIDTH + 1u) * CHECK_HEIGHT] __attribute__((aligned(4)));
  uint8_t palette[1024];
  /* Words: the engine writes 16 bits. */
  uint16_t pixels[CHECK_STRIDE / 2u * CHECK_HEIGHT], expected[CHECK_STRIDE / 2u * CHECK_HEIGHT];
  for (unsigned i = 0; i < sizeof(texels); ++i)
    texels[i] = (uint8_t)(i * 131u + 7u);
  for (unsigned i = 0; i < 256u; ++i) {
    const uint8_t gray = (uint8_t)(i * 59u + 3u);
    memset(palette + 4u * i, gray, 3);
    palette[4u * i + 3u] = (i % 3u) == 0u ? 0u : 255u;
  }
  for (unsigned pass = 0; pass < 2u; ++pass) {
    const uint8_t *const entries = pass == 0u ? NULL : palette;
    for (unsigned i = 0; i < CHECK_STRIDE / 2u * CHECK_HEIGHT; ++i)
      pixels[i] = expected[i] = (uint16_t)(i * 40503u + 0x1234u);
    reference((uint8_t *)expected, texels + 1, entries);
    const epd_blit_rows rows = {.pixels = (uint8_t *)pixels,
                                .stride = CHECK_STRIDE,
                                .width = CHECK_WIDTH,
                                .height = CHECK_HEIGHT,
                                .texels = texels,
                                .texel_bytes = sizeof(texels),
                                .texel_width = CHECK_WIDTH + 1u,
                                .x = 1,
                                .y = 0,
                                .palette = entries,
                                .revision = 0};
    if (!usable(&rows) || !draw(&rows) || memcmp(pixels, expected, sizeof(pixels)) != 0)
      return false;
  }
  return true;
}

bool epd_blit_init(void) {
  memset(&stats, 0, sizeof(stats));
  memset(&blended, 0, sizeof(blended));
  off = false;
  const bool same = check();
  /* The buffers of the check are gone. */
  table.loaded = false;
  cleaned_count = cleaned_next = 0;
  memset(&stats, 0, sizeof(stats));
  off = !same;
  return same;
}

void epd_blit_stats_get(epd_blit_stats *out) { *out = stats; }

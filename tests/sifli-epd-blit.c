/* Host test of targets/sifli-sf32lb57-epd-gyd7n6/host/epd_blit.c: every byte of
 * random rows against what the rasterizer writes, with a model of the 2D
 * engine that has one palette, a limit on the side of a run, and a view of
 * cached memory that is as old as the last write out of the data cache. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "epd_blit.h"
#include "epd_blit_port.h"

#define FAIL(...)                                                                                  \
  do {                                                                                             \
    printf(__VA_ARGS__);                                                                           \
    printf("\n");                                                                                  \
    exit(1);                                                                                       \
  } while (0)

/* ---- The engine ---------------------------------------------------------------- */

/* Cached memory: what the CPU reads, and what the engine does. */
#define CACHED (1u << 20)
static uint8_t cached[CACHED], bus[CACHED];

static uint32_t engine_table[256];
static bool engine_on, engine_set;
static bool engine_rounds; /* a chip whose colors lose their low bits in another way */
static unsigned stall_in;  /* the run that does not end, counted down; 0: none */
static unsigned runs, loads, cleans, opens;

static bool in_cache(const uint8_t *data) { return data >= cached && data < cached + CACHED; }

static void engine_reset(void) {
  engine_set = false;
  for (unsigned i = 0; i < 256u; ++i)
    engine_table[i] = 0x80badbadu;
}

bool epd_blit_port_open(void) {
  if (engine_on)
    FAIL("the engine is turned on twice");
  engine_on = true;
  ++opens;
  const bool held = engine_set;
  engine_set = true;
  return held;
}

void epd_blit_port_close(void) {
  if (!engine_on)
    FAIL("the engine is turned off twice");
  engine_on = false;
}

void epd_blit_port_table(const uint32_t *colors) {
  if (!engine_on)
    FAIL("a palette for an engine that is off");
  memcpy(engine_table, colors, sizeof(engine_table));
  ++loads;
}

void epd_blit_port_clean(const uint8_t *data, size_t size) {
  ++cleans;
  if (in_cache(data))
    memcpy(bus + (data - cached), data, size);
}

bool epd_blit_port_direct(const uint8_t *data) { return !in_cache(data); }

uint32_t epd_blit_port_cycles(void) { return runs * 1000u; }

static unsigned texel_at(const uint8_t *at) { return in_cache(at) ? bus[at - cached] : *at; }

bool epd_blit_port_run(const epd_blit_job *job) {
  if (!engine_on)
    FAIL("a run of an engine that is off");
  if (job->width == 0u || job->height == 0u || job->width > EPD_BLIT_SIDE ||
      job->height > EPD_BLIT_SIDE || job->texel_stride > EPD_BLIT_STRIDE ||
      job->stride > EPD_BLIT_STRIDE || job->stride < 2u * job->width ||
      ((uintptr_t)job->pixels & 1u) != 0u || (job->stride & 1u) != 0u || in_cache(job->pixels))
    FAIL("a run the engine cannot do: %u x %u", (unsigned)job->width, (unsigned)job->height);
  ++runs;
  /* A run that does not end has written some of its rows. */
  const bool stalls = stall_in != 0u && --stall_in == 0u;
  const uint32_t rows = stalls ? job->height / 2u : job->height;
  for (uint32_t y = 0; y < rows; ++y)
    for (uint32_t x = 0; x < job->width; ++x) {
      const uint32_t color = engine_table[texel_at(job->texels + y * job->texel_stride + x)];
      uint8_t *const to = job->pixels + y * job->stride + 2u * x;
      const uint32_t alpha = color >> 24;
      uint32_t word;
      if (alpha == 255u) {
        const uint32_t red = color >> 16 & 255u, green = color >> 8 & 255u, blue = color & 255u;
        word = (red >> 3) << 11 | (green >> 2) << 5 | blue >> 3;
        if (engine_rounds && (blue & 7u) == 0u && blue < 248u && (blue & 8u) != 0u)
          word += 1u;
      } else if (alpha == 0u) {
        continue; /* the layer below: the pixel itself */
      } else {
        FAIL("a color that the engine blends");
      }
      to[0] = (uint8_t)word;
      to[1] = (uint8_t)(word >> 8);
    }
  if (stalls) {
    engine_reset();
    return false;
  }
  return true;
}

/* ---- The rasterizer ------------------------------------------------------------ */

/* GrayTarget<true>::draw_gray of PocketJS. Returns false where it blends. */
static bool raster(const epd_blit_rows *r) {
  for (uint32_t y = 0; y < r->height; ++y)
    for (uint32_t x = 0; x < r->width; ++x) {
      const unsigned texel = r->texels[(size_t)(r->y + y) * r->texel_width + r->x + x];
      uint8_t *const to = r->pixels + (size_t)y * r->stride + 2u * x;
      const unsigned alpha = r->palette == NULL ? 255u : r->palette[4u * texel + 3u];
      if (alpha == 255u) {
        to[0] = r->palette == NULL ? (uint8_t)texel : r->palette[4u * texel];
        to[1] = 0;
      } else if (alpha != 0u) {
        return false;
      }
    }
  return true;
}

/* ---- Scenarios ------------------------------------------------------------------ */

#define PIXELS (64u * 1024u)
/* Not cached, and at an even address. */
static uint16_t target_words[PIXELS + 64u], expected_words[PIXELS + 64u];
static uint8_t *const target = (uint8_t *)target_words, *const expected = (uint8_t *)expected_words;
static uint8_t palettes[8][1024];

enum { OPAQUE, KEYED, BLENDED };

static void fill_palette(uint8_t *palette, unsigned kind) {
  for (unsigned i = 0; i < 256u; ++i) {
    memset(palette + 4u * i, rand() & 255, 3);
    palette[4u * i + 3u] = kind == OPAQUE || rand() % 3 != 0 ? 255u : 0u;
  }
  /* Every kind is what it is called, whatever the dice. */
  palette[4u * 7u + 3u] = kind == OPAQUE ? 255u : 0u;
  if (kind == BLENDED)
    palette[4u * (unsigned)(rand() & 255) + 3u] = (uint8_t)(1 + rand() % 254);
}

static void scramble(void) {
  for (unsigned i = 0; i < PIXELS + 64u; ++i)
    target_words[i] = expected_words[i] = (uint16_t)rand();
}

/* Draw the rows and compare every byte of the target, those beside the rows
 * included. `drawn`: what the call has to return. */
static void draw(epd_blit_rows rows, bool drawn, const char *what) {
  scramble();
  epd_blit_rows same = rows;
  same.pixels = expected + (rows.pixels - target);
  const bool can = raster(&same);
  if (drawn && !can)
    FAIL("%s: the scenario blends", what);
  const bool did = epd_blit_draw(&rows);
  if (did != drawn)
    FAIL("%s: %s", what, did ? "drawn" : "declined");
  if (!did) /* Nothing is written that the rasterizer does not write again. */
    raster(&rows);
  if (memcmp(target_words, expected_words, sizeof(target_words)) != 0) {
    for (unsigned i = 0; i < sizeof(target_words); ++i)
      if (target[i] != expected[i])
        FAIL("%s: byte %u is %u and not %u (%u x %u at %u, %u)", what, i, target[i], expected[i],
             (unsigned)rows.width, (unsigned)rows.height, (unsigned)rows.x, (unsigned)rows.y);
  }
  if (engine_on)
    FAIL("%s: the engine is left on", what);
}

static epd_blit_rows rows_of(const uint8_t *texels, uint32_t texel_width, uint32_t texel_height,
                             uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                             const uint8_t *palette, uint64_t revision) {
  return (epd_blit_rows){.pixels = target + 32,
                         .stride = 2u * width + 2u * (unsigned)(rand() % 9),
                         .width = width,
                         .height = height,
                         .texels = texels,
                         .texel_bytes = (size_t)texel_width * texel_height,
                         .texel_width = texel_width,
                         .x = x,
                         .y = y,
                         .palette = palette,
                         .revision = revision};
}

static void fill(uint8_t *texels, size_t bytes) {
  for (size_t i = 0; i < bytes; ++i)
    texels[i] = (uint8_t)rand();
}

int main(void) {
  srand(1);
  engine_reset();

  /* An engine that writes other bytes is not used. */
  engine_rounds = true;
  if (epd_blit_init())
    FAIL("an engine that rounds passes the check");
  fill(cached, 4096);
  runs = 0;
  draw(rows_of(cached, 64, 64, 0, 0, 64, 64, NULL, 1), false, "an engine that rounds");
  if (runs != 0u)
    FAIL("an engine that failed its check runs");
  engine_rounds = false;
  /* One that does not end its first run is not used either. */
  stall_in = 1;
  if (epd_blit_init())
    FAIL("an engine that stalls passes the check");
  stall_in = 0;
  if (!epd_blit_init())
    FAIL("the engine does not pass the check");
  epd_blit_stats stats;
  epd_blit_stats_get(&stats);
  if (stats.drawn != 0u || stats.jobs != 0u || stats.faults != 0u)
    FAIL("the check is counted");

  /* Random rows of random textures, with and without a palette. */
  uint64_t revision = 1;
  for (unsigned round = 0; round < 4000u; ++round) {
    const uint32_t texel_width = 1u + (unsigned)rand() % (round % 16u == 0u ? 2000u : 300u);
    const uint32_t texel_height = 1u + (unsigned)rand() % (round % 64u == 1u ? 700u : 40u);
    if ((uint64_t)texel_width * texel_height > PIXELS)
      continue;
    const uint32_t width = 1u + (unsigned)rand() % texel_width;
    const uint32_t height = 1u + (unsigned)rand() % texel_height;
    const uint32_t x = (unsigned)rand() % (texel_width - width + 1u);
    const uint32_t y = (unsigned)rand() % (texel_height - height + 1u);
    uint8_t *const texels = cached + (unsigned)rand() % 4096u;
    /* The texture changes: the application has a new revision. */
    ++revision;
    fill(texels, (size_t)texel_width * texel_height);
    const unsigned kind = (unsigned)rand() % 4u;
    uint8_t *const palette = kind == 3u ? NULL : palettes[rand() % 8];
    if (palette != NULL)
      fill_palette(palette, kind);
    epd_blit_rows rows = rows_of(texels, texel_width, texel_height, x, y, width, height, palette,
                                 revision);
    if (((size_t)height - 1u) * rows.stride + 2u * width + 64u > sizeof(target_words))
      continue;
    const bool large = (uint64_t)width * height >= EPD_BLIT_MIN_PIXELS;
    draw(rows, large && kind != BLENDED, "random rows");
  }
  epd_blit_stats_get(&stats);
  if (stats.drawn < 1000u || stats.declined < 500u || stats.jobs <= stats.drawn)
    FAIL("the rounds drew %u, declined %u and ran %u", (unsigned)stats.drawn,
         (unsigned)stats.declined, (unsigned)stats.jobs);

  /* A texture is written out of the cache once for a revision, and a palette
   * is written to the engine once while it is the one that is drawn. */
  ++revision;
  fill(cached, 3u * 4096u);
  fill_palette(palettes[0], KEYED);
  fill_palette(palettes[1], OPAQUE);
  cleans = loads = 0;
  for (unsigned round = 0; round < 60u; ++round) {
    const uint8_t *const texels = cached + (round % 3u) * 4096u;
    const uint8_t *const palette = round < 20u ? palettes[0] : round < 40u ? palettes[1] : NULL;
    draw(rows_of(texels, 64, 64, round % 7u, round % 5u, 50, 32, palette, revision), true,
         "one palette after another");
  }
  if (cleans != 3u || loads != 3u)
    FAIL("three textures and three palettes took %u cleans and %u tables", cleans, loads);
  /* The engine holds one palette: those that alternate are written each time. */
  loads = 0;
  for (unsigned round = 0; round < 30u; ++round)
    draw(rows_of(cached, 64, 64, 0, 0, 64, 32, round % 3u == 2u ? NULL : palettes[round % 3u],
                 revision),
         true, "palettes in turn");
  if (loads != 30u)
    FAIL("thirty changes of the palette took %u tables", loads);
  /* More textures than are remembered are still read as they are. */
  ++revision;
  fill(cached, 40u * 1024u);
  for (unsigned round = 0; round < 200u; ++round)
    draw(rows_of(cached + (unsigned)(rand() % 40) * 1024u, 32, 32, 0, 0, 32, 32, NULL, revision),
         true, "many textures");
  /* The same address holds other bytes in the next revision. */
  for (unsigned round = 0; round < 20u; ++round) {
    ++revision;
    fill(cached, 4096);
    fill_palette(palettes[0], round % 2u == 0u ? KEYED : OPAQUE);
    draw(rows_of(cached, 64, 64, 0, 0, 64, 64, palettes[0], revision), true, "a new revision");
  }

  /* The engine lost its palettes between two calls: the chip slept. */
  for (unsigned round = 0; round < 10u; ++round) {
    engine_reset();
    draw(rows_of(cached, 64, 64, 1, 1, 60, 60, round % 2u == 0u ? palettes[0] : NULL, revision),
         true, "after a reset");
  }

  /* What the engine cannot take is left to the rasterizer, with no run. */
  runs = 0;
  epd_blit_rows rows = rows_of(cached, 64, 64, 0, 0, 64, 3, NULL, revision);
  draw(rows, false, "few pixels");
  rows = rows_of(cached, 64, 64, 0, 0, 64, 64, NULL, revision);
  rows.pixels = target + 33;
  draw(rows, false, "an odd address");
  rows = rows_of(cached, 64, 64, 0, 0, 64, 64, NULL, revision);
  rows.texel_bytes = 64u * 64u - 1u;
  draw(rows, false, "rows beyond the texture");
  rows = rows_of(cached, 64, 64, 1, 0, 64, 64, NULL, revision);
  draw(rows, false, "columns beyond the texture");
  fill_palette(palettes[2], BLENDED);
  rows = rows_of(cached, 64, 64, 0, 0, 64, 64, palettes[2], revision);
  draw(rows, false, "a palette that blends");
  loads = 0;
  draw(rows, false, "a palette that blends, again");
  if (runs != 0u || loads != 0u)
    FAIL("declined rows ran the engine %u times and wrote %u tables", runs, loads);
  {
    /* The target is in cached memory: the CPU would read old bytes. */
    static uint8_t texels[64u * 64u];
    fill(texels, sizeof(texels));
    const epd_blit_rows into = {.pixels = cached + 8192,
                                .stride = 128,
                                .width = 64,
                                .height = 64,
                                .texels = texels,
                                .texel_bytes = sizeof(texels),
                                .texel_width = 64,
                                .palette = NULL,
                                .revision = revision};
    if (epd_blit_draw(&into) || runs != 0u)
      FAIL("a cached target is drawn");
  }

  /* A run that does not end: the rasterizer draws the rows, and the engine is
   * left alone after the third. */
  epd_blit_stats_get(&stats);
  const uint32_t before = stats.faults;
  for (unsigned fault = 0; fault < 3u; ++fault) {
    stall_in = 1u + fault;
    draw(rows_of(cached, 2000, 20, 3, 0, 1900, 20, palettes[0], revision), false, "a stalled run");
    draw(rows_of(cached, 64, 64, 0, 0, 64, 64, palettes[0], revision), fault < 2u,
         "after a stalled run");
  }
  epd_blit_stats_get(&stats);
  if (stats.faults != before + 3u)
    FAIL("three stalled runs are counted as %u", (unsigned)(stats.faults - before));
  runs = 0;
  draw(rows_of(cached, 64, 64, 0, 0, 64, 64, NULL, revision), false, "an engine that is left alone");
  if (runs != 0u)
    FAIL("an engine that is left alone runs");
  printf("done\n");
  return 0;
}

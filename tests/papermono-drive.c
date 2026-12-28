/* SPDX-License-Identifier: MIT */
/* Runs the Paper Mono's drive engine against a model of the SSD1677: two RAM
 * planes that change places after every activation, one waveform per activation,
 * and a panel that adds up the frames every pixel was driven. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "epd_drive.h"

#define WIDTH (DRIVE_COLUMNS * DRIVE_SIDE)
#define HEIGHT (DRIVE_ROWS * DRIVE_SIDE)
#define STRIDE (HEIGHT / 8u)

static uint8_t ram[2][WIDTH * STRIDE]; /* [role]: 0 is written by 0x24, 1 by 0x26 */
static unsigned swapped;
static int8_t net[WIDTH * HEIGHT];
static uint8_t tone[WIDTH * HEIGHT]; /* taken off deep black for the gray it shows, or 0 */
static drive_block blocks[DRIVE_ROWS * DRIVE_COLUMNS];
static drive d;
static uint32_t now;
static unsigned scans, zeroes, long_pulses, short_pulses, gray_scans, shakes, frames_scanned;
static uint64_t words_sent;
static int8_t highest;

static unsigned next_random(void) {
  static uint32_t x = 2463534242u;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return x >> 4;
}

/* ---- The panel --------------------------------------------------------------- */

static void activate(const uint8_t lut[DRIVE_LUT_BYTES], bool grays) {
  int change[4] = {0}, least[4] = {0}, most[4] = {0};
  unsigned total = 0, last_frames = 0;
  unsigned last_codes = 0;
  for (unsigned group = 0; group < 10; ++group) {
    const uint8_t *const timing = lut + 50 + 5 * group;
    /* A frame of rate code 8 takes 4.92 ms, of 6 4/3 of that and of 2 four times that. */
    const unsigned rate = lut[100 + group / 2] >> (group % 2 ? 0 : 4) & 15u;
    assert(rate == 8 || rate == 6 || rate == 2);
    const int unit = rate == 8 ? 3 : rate == 6 ? 4 : 12;
    for (unsigned at = 0; at < 4u * (timing[4] + 1u); ++at) {
      const unsigned phase = at % 4;
      if (timing[phase] == 0)
        continue;
      last_codes = 0;
      for (unsigned code = 0; code < 4; ++code) {
        const unsigned level = lut[10 * code + group] >> (6 - 2 * phase) & 3u;
        assert(level != 3); /* VSH2 is not part of the balance */
        change[code] += unit * (level == 1 ? timing[phase] : level == 2 ? -timing[phase] : 0);
        least[code] = change[code] < least[code] ? change[code] : least[code];
        most[code] = change[code] > most[code] ? change[code] : most[code];
        last_codes |= level;
      }
      last_frames = timing[phase];
      total += timing[phase];
    }
    for (unsigned i = 0; i < 5; ++i)
      assert(lut[40 + group] == 0); /* VCOM stays */
  }
  assert(last_codes == 0 && last_frames == 1); /* the drive voltage leaves the pixels */
  assert(change[0] == 0);
  for (unsigned x = 0; x < WIDTH; ++x)
    for (unsigned y = 0; y < HEIGHT; ++y) {
      const unsigned at = x * STRIDE + y / 8, bit = 7 - y % 8;
      const unsigned code = (ram[swapped][at] >> bit & 1u) | (ram[swapped ^ 1][at] >> bit & 1u) << 1;
      int8_t *const pixel = &net[x * HEIGHT + y];
      /* Also on the way through the waveform. */
      assert(*pixel + least[code] >= 0 && *pixel + most[code] <= (int)DRIVE_LIMIT);
      if (change[code] != 0) {
        /* A gray is reached from black in one way. */
        uint8_t *const off = &tone[x * HEIGHT + y];
        assert(!grays || *pixel + *off >= (int)DRIVE_DEEP);
        *off = grays ? (uint8_t)(*off - change[code]) : 0;
      }
      *pixel = (int8_t)(*pixel + change[code]);
      if (*pixel > highest)
        highest = *pixel;
    }
  swapped ^= 1;
  ++scans;
  frames_scanned += total;
}

/* The bit order of a block's words. */
static unsigned bit_of(unsigned y) { return (y % 32) ^ 7; }

static unsigned charge_of(unsigned x, unsigned y) {
  const drive_block *const b = &blocks[y / 32 * DRIVE_COLUMNS + x / 32];
  unsigned charge = 0;
  for (unsigned p = 0; p < DRIVE_BITS; ++p)
    charge |= (b->charge[p][x % 32] >> bit_of(y) & 1u) << p;
  return charge;
}

typedef void (*interrupt_fn)(void);

/* One scan. Calls `during` between columns, as the application may run there. */
static bool step(interrupt_fn during) {
  static uint32_t bw[DRIVE_SIDE * DRIVE_ROWS], red[DRIVE_SIDE * DRIVE_ROWS];
  drive_scan scan;
  drive_next(&d, now, &scan);
  if (scan.kind == DRIVE_NONE)
    return false;
  bool any = false;
  for (unsigned c = 0; c < DRIVE_COLUMNS; ++c) {
    const unsigned n = scan.end[c] - scan.first[c];
    if (n == 0)
      continue;
    memset(bw, 0xa5, sizeof(bw));
    memset(red, 0xa5, sizeof(red));
    any |= drive_column(&d, &scan, c, bw, red);
    for (unsigned j = 0; j < DRIVE_SIDE; ++j) {
      const unsigned at = (c * DRIVE_SIDE + j) * STRIDE + scan.first[c] * 4u;
      memcpy(&ram[swapped][at], &bw[j * n], n * 4u);
      memcpy(&ram[swapped ^ 1][at], &red[j * n], n * 4u);
    }
    words_sent += 2u * n * DRIVE_SIDE;
    if (during)
      during();
  }
  if (scan.kind == DRIVE_ZERO) {
    assert(!any);
    ++zeroes;
  }
  if (scan.kind == DRIVE_SHAKE) {
    /* From black everywhere. */
    assert(!any);
    for (unsigned i = 0; i < sizeof(net); ++i)
      assert(net[i] >= (int)DRIVE_BLACK);
    uint8_t lut[DRIVE_LUT_BYTES];
    drive_waveform(&scan, lut);
    activate(lut, false);
    now += 1000u;
    ++shakes;
  }
  if (any) {
    uint8_t lut[DRIVE_LUT_BYTES];
    drive_waveform(&scan, lut);
    activate(lut, scan.kind == DRIVE_GRAYS || scan.kind == DRIVE_GRAYS_2);
    now += 5u * scan.frames + 8u;
    if (scan.kind == DRIVE_GRAYS || scan.kind == DRIVE_GRAYS_2)
      ++gray_scans;
    else if (scan.frames == DRIVE_LONG)
      ++long_pulses;
    else
      ++short_pulses;
  }
  return true;
}

static void check_model(void) {
  for (unsigned x = 0; x < WIDTH; ++x)
    for (unsigned y = 0; y < HEIGHT; ++y)
      assert((unsigned)net[x * HEIGHT + y] == charge_of(x, y));
}

/* ---- The application ---------------------------------------------------------- */

/* The ink when still, 0 to 15, and 16 for black while moving. */
#define MOVES_BLACK 16
#define BLACK (15 | MOVES_BLACK)
static uint8_t screen[WIDTH * HEIGHT];

static void put_block(unsigned row, unsigned column) {
  drive_content content = {0};
  for (unsigned j = 0; j < 32; ++j)
    for (unsigned i = 0; i < 32; ++i) {
      const unsigned v = screen[(column * 32 + j) * HEIGHT + row * 32 + i];
      const uint32_t bit = 1u << bit_of(i);
      if (v & MOVES_BLACK)
        content.black[j] |= bit;
      for (unsigned p = 0; p < 4; ++p)
        if (v >> p & 1)
          content.tone[p][j] |= bit;
      content.grays |= (v & 15) != 0 && (v & 15) != 15;
    }
  drive_put(&d, row, column, &content);
}

static void put_all(void) {
  for (unsigned row = 0; row < DRIVE_ROWS; ++row)
    for (unsigned column = 0; column < DRIVE_COLUMNS; ++column)
      put_block(row, column);
}

static unsigned taken_off(unsigned ink) {
  const uint8_t *const code = drive_grays[ink].code;
  return drive_gray_charge[0][code[0]] + drive_gray_charge[1][code[1]];
}

/* The screen with its grays, or while it moves. */
static void check_screen(bool developed) {
  for (unsigned x = 0; x < WIDTH; ++x)
    for (unsigned y = 0; y < HEIGHT; ++y) {
      const unsigned v = screen[x * HEIGHT + y], ink = v & 15;
      const unsigned charge = (unsigned)net[x * HEIGHT + y], off = tone[x * HEIGHT + y];
      const bool black = (v & MOVES_BLACK) != 0;
      if (ink != 0 && ink != 15) {
        assert(off == taken_off(ink) || (!developed && (black ? charge >= DRIVE_BLACK : charge < DRIVE_FRAME)));
      } else {
        assert(off == 0); /* a gray it had is gone */
        assert(black ? charge >= (developed ? DRIVE_DEEP : DRIVE_BLACK) : charge < DRIVE_FRAME);
      }
    }
}

/* Scan until nothing is left, and let time pass until all is developed. */
static void rest(void) {
  for (unsigned i = 0; i < 1000; ++i) {
    while (step(NULL))
      ;
    const uint32_t wait = drive_idle_ms(&d, now);
    if (wait == UINT32_MAX || wait > DRIVE_STILL_MS)
      return;
    now += wait;
  }
  assert(!"the screen does not come to rest");
}

static void reset(void) {
  memset(ram, 0, sizeof(ram));
  memset(net, 0, sizeof(net));
  memset(tone, 0, sizeof(tone));
  memset(blocks, 0, sizeof(blocks));
  memset(screen, 0, sizeof(screen));
  drive_init(&d, blocks);
  now = 0xfffff000u; /* the clock wraps during the test */
  scans = zeroes = long_pulses = short_pulses = gray_scans = shakes = frames_scanned = 0;
  words_sent = 0;
  highest = 0;
}

static void fill(unsigned x0, unsigned y0, unsigned w, unsigned h, uint8_t v) {
  for (unsigned x = x0; x < x0 + w; ++x)
    memset(&screen[x * HEIGHT + y0], v, h);
}

/* ---- Scenarios -------------------------------------------------------------------- */

static void test_clear(void) {
  /* From any state: no net current, and white for the whole way from black. */
  uint8_t lut[DRIVE_LUT_BYTES];
  drive_waveform_clear(lut);
  for (unsigned code = 0; code < 4; ++code) {
    int sum = 0, last = 0;
    for (unsigned phase = 0; phase < 4; ++phase) {
      const unsigned level = lut[10 * code] >> (6 - 2 * phase) & 3u;
      if (level == 0)
        continue;
      last = level == 1 ? lut[50 + phase] : -(int)lut[50 + phase];
      sum += last;
    }
    assert(sum == 0 && last <= -(int)DRIVE_DEEP_FRAMES);
    assert((lut[10 * code] & 0x0f) == 0 && lut[52] == 1 && lut[53] == 0); /* ends at 0 V */
  }

  /* The shake has the turns of M5GFX's "quality" waveform, white first, the same
   * for all codes. */
  drive_waveform_shake(lut);
  for (unsigned code = 0; code < 4; ++code)
    assert(lut[10 * code] == 0x99 && lut[10 * code + 1] == 0);
  for (unsigned phase = 0; phase < 4; ++phase)
    assert(lut[50 + phase] == 5);
  assert((lut[54] + 1) * 4 * 5 == 60 && lut[55] == 1 && lut[100] == 0x22);
}

/* `w` for a frame of 6.56 ms towards white, `W` for one of 4.92 ms. */
static void check_code(const uint8_t lut[DRIVE_LUT_BYTES], unsigned code, const char *expected) {
  char text[64];
  unsigned n = 0;
  for (unsigned group = 0; group < 10; ++group)
    for (unsigned phase = 0; phase < 4; ++phase)
      for (unsigned i = 0; i < lut[50 + 5 * group + phase]; ++i) {
        assert(n + 1 < sizeof(text));
        const char level = "-BWb"[lut[10 * code + group] >> (6 - 2 * phase) & 3u];
        text[n++] = level == 'W' && group == 0 ? 'w' : level;
      }
  text[n] = 0;
  assert(strcmp(text, expected) == 0);
}

static void test_grays(void) {
  uint8_t lut[DRIVE_LUT_BYTES];
  drive_waveform(&(drive_scan){.kind = DRIVE_GRAYS}, lut);
  assert(lut[100] == 0x68);
  check_code(lut, 0, "---------");
  check_code(lut, 1, "-wWW-----");
  check_code(lut, 2, "--WWWW---");
  check_code(lut, 3, "wwWWWWWW-");
  drive_waveform(&(drive_scan){.kind = DRIVE_GRAYS_2}, lut);
  assert(lut[100] == 0x68);
  check_code(lut, 0, "----");
  check_code(lut, 1, "w---");
  check_code(lut, 2, "wW--");
  check_code(lut, 3, "wWW-");
  /* A darker ink has been driven less, and one with more of the second scan, which
   * does more than the first, by a frame at least. The grays of a 2-bit picture take
   * one scan. */
  unsigned last = DRIVE_DEEP, last_second = DRIVE_DEEP;
  for (unsigned ink = 1; ink < 15; ++ink) {
    const unsigned off = taken_off(ink);
    assert(off < last && off > 0);
    assert((drive_grays[ink].code[1] == 0) == (ink == M5_PAPERMONO_EPD_LIGHT || ink == M5_PAPERMONO_EPD_DARK || ink == 12));
    const unsigned second = drive_gray_charge[1][drive_grays[ink].code[1]];
    assert(second <= last_second || off + DRIVE_FRAME <= last);
    last = off;
    last_second = second;
  }
}

/* Only pixels that have a gray differ between moving and still. */
static uint8_t valid(unsigned v) {
  return (uint8_t)((v & 15) == 0 ? 0 : (v & 15) == 15 ? BLACK : v);
}

static void test_page(void) {
  reset();
  for (unsigned x = 0; x < WIDTH; ++x)
    for (unsigned y = 0; y < HEIGHT; ++y)
      screen[x * HEIGHT + y] = valid(x * 32 / WIDTH);
  put_all();
  assert(step(NULL));
  assert(long_pulses == 1); /* a large area */
  while (gray_scans < 2) {
    if (!step(NULL)) {
      check_screen(false);
      now += 1;
    }
  }
  check_screen(true);
  /* To black, and then the white pixels that have a gray to deep black. */
  assert(long_pulses == (DRIVE_BLACK_FRAMES + DRIVE_DEEP_FRAMES) / DRIVE_LONG && gray_scans == 2);
  rest();
  check_screen(true);
  check_model();
  /* At rest the RAM is zero: the next change writes only its own blocks. */
  for (unsigned i = 0; i < sizeof(ram[0]); ++i)
    assert(ram[0][i] == 0 && ram[1][i] == 0);
  /* The same page again drives nothing. */
  const unsigned before = scans;
  put_all();
  rest();
  assert(scans == before);
}

/* A gray that does not change is not driven when its block changes. */
static void test_gray_stays(void) {
  reset();
  fill(0, 0, 32, 32, M5_PAPERMONO_EPD_DARK);
  put_all();
  rest();
  check_screen(true);
  assert(gray_scans == 1); /* a tone of a 2-bit picture */
  fill(0, 0, 8, 8, BLACK);
  put_all();
  static int8_t before[sizeof(net)];
  memcpy(before, net, sizeof(net));
  for (unsigned still = 0; still < 2; ++still, now += DRIVE_STILL_MS)
    while (step(NULL)) {
      for (unsigned x = 8; x < 32; ++x)
        assert(memcmp(&before[x * HEIGHT], &net[x * HEIGHT], 32) == 0);
    }
  check_screen(true); /* the new black is deep, and the grays beside it have stayed */
  /* From one gray to another through black. */
  assert(drive_grays[13].code[0] == 0);
  fill(16, 16, 8, 8, 13);
  put_all();
  rest();
  check_screen(true);
  assert(gray_scans == 2); /* the first scan leaves this one alone */
  /* And back to white, from an odd charge. */
  fill(0, 0, WIDTH, HEIGHT, 0);
  put_all();
  rest();
  check_screen(true);
}

/* From the darkest gray to black and back, over and over: the charge has little room
 * for that, and the gray has to go away every time. */
static void test_dark_gray(void) {
  reset();
  for (unsigned turn = 0; turn < 24; ++turn) {
    fill(0, 0, 64, 64, turn % 2 ? BLACK : 14 | MOVES_BLACK);
    fill(64, 0, 64, 64, turn % 2 ? BLACK : 12);
    fill(128, 0, 64, 64, 12 + turn % 3);
    put_all();
    /* Black is there before the block settles. */
    while (step(NULL))
      ;
    check_screen(false);
    now += DRIVE_STILL_MS;
    rest();
    check_screen(true);
  }
  check_model();
}

/* A square crosses the screen; white and black change places behind it. */
static void test_moving(void) {
  reset();
  for (unsigned frame = 0; frame < 240; ++frame) {
    fill(0, 0, WIDTH, HEIGHT, 0);
    fill(frame % (WIDTH - 64), (frame * 3) % (HEIGHT - 64), 64, 64, BLACK);
    put_all();
    assert(step(NULL));
  }
  assert(long_pulses == 0 && short_pulses == 240);
  rest();
  check_screen(true);
  check_model();
}

/* New content before the old one is reached: pixels turn around at once. */
static void test_turning(void) {
  reset();
  for (unsigned turn = 0; turn < 40; ++turn) {
    fill(0, 0, WIDTH, HEIGHT, turn % 2 ? 0 : BLACK);
    put_all();
    const int before = net[0];
    assert(step(NULL));
    assert(turn % 2 ? net[0] < before : net[0] > before);
  }
  rest();
  check_screen(true);
}

static void scribble(void) {
  const unsigned count = next_random() % 6;
  for (unsigned i = 0; i < count; ++i) {
    const unsigned w = 1 + next_random() % 90, h = 1 + next_random() % 200;
    fill(next_random() % (WIDTH - w), next_random() % (HEIGHT - h), w, h,
         valid(next_random() % 32));
  }
  for (unsigned i = 0; i < 40; ++i)
    put_block(next_random() % DRIVE_ROWS, next_random() % DRIVE_COLUMNS);
}

/* Anything at any time, also while the engine reads the blocks. */
static void test_random(void) {
  reset();
  for (unsigned round = 0; round < 60; ++round) {
    for (unsigned i = next_random() % 30; i > 0; --i) {
      if (next_random() % 3 == 0)
        scribble();
      if (next_random() % 40 == 0)
        drive_clean(&d);
      if (!step(next_random() % 2 ? scribble : NULL))
        now += next_random() % 400;
    }
    check_model();
    if (round % 6 == 0) {
      put_all();
      rest();
      check_screen(true);
      check_model();
    }
  }
}

static void test_cleaning(void) {
  reset();
  fill(40, 40, 100, 100, BLACK);
  fill(100, 100, 100, 100, 3);
  put_all();
  rest();
  drive_clean(&d);
  bool black = false, white = false;
  while (step(NULL)) {
    bool all_black = true, all_white = true;
    for (unsigned i = 0; i < sizeof(net); ++i) {
      all_black &= net[i] >= (int)DRIVE_BLACK;
      all_white &= net[i] < (int)DRIVE_FRAME;
    }
    black |= all_black;
    white |= black && all_white;
  }
  assert(black && white && shakes == 1);
  check_screen(true); /* with its grays, without waiting for them */

  /* Blank for the measuring chart, and back with its grays at once. */
  drive_blank(&d, true, now);
  while (step(NULL))
    ;
  for (unsigned i = 0; i < sizeof(net); ++i)
    assert(net[i] < (int)DRIVE_FRAME);
  drive_blank(&d, false, now);
  while (step(NULL))
    ;
  check_screen(true);

  /* The controller has failed: the panel is cleared and the content drawn again. */
  memset(net, 0, sizeof(net));
  memset(tone, 0, sizeof(tone));
  memset(ram, 0, sizeof(ram));
  swapped = 0;
  drive_restart(&d);
  rest();
  check_screen(true);
  check_model();

  /* A block that has changed often is cleaned when it is still, alone. */
  for (unsigned i = 0; i < DRIVE_CLEAN_CHANGES; ++i) {
    fill(0, 0, 32, 32, i % 2 ? 0 : BLACK);
    put_all();
    rest();
  }
  const unsigned before = scans;
  const uint32_t wait = drive_idle_ms(&d, now);
  assert(wait > DRIVE_STILL_MS && wait <= DRIVE_CLEAN_STILL_MS);
  now += wait - 1u;
  assert(!step(NULL));
  now += 1;
  static int8_t others[sizeof(net)];
  memcpy(others, net, sizeof(net));
  while (step(NULL))
    assert(memcmp(&others[32 * HEIGHT], &net[32 * HEIGHT], sizeof(net) - 32 * HEIGHT) == 0);
  assert(scans > before && shakes == 1); /* no shake beside content that may move */
  assert(drive_idle_ms(&d, now) == UINT32_MAX);
  check_screen(true);
}

/* Grays develop beside content that never rests. */
static void test_animation_beside_grays(void) {
  reset();
  fill(0, 0, 200, 200, 1);
  fill(200, 0, 100, 200, 11 | MOVES_BLACK);
  put_all();
  for (unsigned frame = 0; frame < 320; ++frame) {
    /* From an odd charge, which a long pulse does not bring to white. */
    if (frame == 160)
      fill(0, 0, 200, 200, 2);
    fill(0, 400, WIDTH, 400, frame % 4 < 2 ? BLACK : 0);
    put_all();
    step(NULL);
  }
  for (unsigned x = 0; x < 300; ++x)
    for (unsigned y = 0; y < 200; ++y)
      assert(tone[x * HEIGHT + y] == taken_off(x < 200 ? 2 : 11));
  rest();
  check_screen(true);
}

/* What moves is scanned with short pulses only, although a label beside it changes
 * and has black to deepen and grays to develop, and where it was before is worn. */
static void test_motion_beside_label(void) {
  reset();
  const uint32_t start = now;
  unsigned labels = 0, frame = 0;
  for (; now - start < 10000u; ++frame) {
    if ((now - start) / 500u == labels) {
      ++labels;
      fill(0, 0, 64, 32, 0);
      fill(labels % 4 * 8, 4, 16, 16, BLACK);
      fill(labels % 4 * 8 + 16, 4, 2, 16, M5_PAPERMONO_EPD_DARK);
    }
    if (now - start < 1500u)
      fill(320, 0, 32, 32, frame % 2 ? BLACK : 0);
    else
      fill(320, 0, 32, 32, 0);
    fill(192, 400, 64, 128, 0);
    fill(192, 400 + frame * 5 % 64, 64, 64, BLACK);
    put_all();
    assert(step(NULL));
    for (unsigned row = 0; row < DRIVE_ROWS; ++row)
      assert(d.cleaning[row] == 0);
  }
  assert(d.changes[0][10] >= DRIVE_CLEAN_CHANGES);
  assert(labels == 20 && long_pulses == 0 && gray_scans == 0);
  /* Two labels that stay, one a second after the other, hold it up once. */
  const uint32_t stays = now;
  for (; now - stays < 6000u; ++frame) {
    if (now - stays >= 1000u)
      fill(64, 0, 16, 16, M5_PAPERMONO_EPD_LIGHT);
    fill(192, 400 + frame * 5 % 64, 64, 64, BLACK);
    fill(192, 400 + (frame * 5 + 64) % 128, 64, 1, 0);
    put_all();
    assert(step(NULL));
    if (now - stays < DRIVE_STILL_BESIDE_MS - 500u)
      assert(long_pulses == 0 && gray_scans == 0);
  }
  assert(gray_scans == 1 && long_pulses <= DRIVE_DEEP_FRAMES / DRIVE_LONG + 1u);
  /* When all is still, the usual time passes. */
  fill(0, 0, 64, 32, M5_PAPERMONO_EPD_DARK);
  put_all();
  const uint32_t still = now;
  rest();
  assert(gray_scans == 2 && now - still < 1500u);
  check_screen(true);
  now += DRIVE_CLEAN_STILL_MS;
  rest();
  assert(d.changes[0][10] == 0);
  check_screen(true);
  check_model();
}

int main(void) {
  test_clear();
  test_grays();
  test_page();
  test_gray_stays();
  test_dark_gray();
  test_moving();
  test_turning();
  test_cleaning();
  test_animation_beside_grays();
  test_motion_beside_label();
  test_random();
  printf("random: %u scans (%u long, %u short, %u gray, %u shakes), %u zeroings, %u frames, "
         "charge <= %d\n",
         scans, long_pulses, short_pulses, gray_scans, shakes, zeroes, frames_scanned, highest);
  return 0;
}

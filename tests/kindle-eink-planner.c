/* SPDX-License-Identifier: MIT */
/* Drives kits/kindle/runtime/src/eink_planner.c with a simulated hwtcon_v2
 * panel and a virtual clock. The panel model holds what was measured on a
 * Kindle Paperwhite 5: PARTIAL updates drive changed pixels only, FULL updates
 * drive every pixel, and updates overlap in time as long as they drive
 * different pixels. Usage: kindle-eink-planner <scenario> */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eink_planner.h"

#define W 1236u
#define H 1648u
#define FRAME_US 50000ull
#define SUBMIT_US 24000ull
#define MAX_JOBS 64u

typedef struct {
  bool active;
  uint32_t marker;
  uint64_t done_us;
} job;

static eink_planner *planner;
static uint64_t now_us;
static uint8_t canvas[W * H];   /* what the app draws */
static uint8_t level[W * H];    /* gray level the panel driver holds */
static uint32_t owner[W * H];   /* marker of the update driving the pixel */
static uint8_t residue[W * H];  /* updates that returned the pixel to white */
static uint32_t driven[W * H];  /* how often the pixel was driven */
static job jobs[MAX_JOBS];
static uint32_t next_marker;
static uint32_t lose_marker;
static uint32_t fail_sends;

static uint32_t updates, fulls, flashes, partials, by_waveform[8], by_reason[8];
static uint64_t full_area;
static eink_update last_update;
static bool dark, verbose, synced;

static void fail(const char *format, ...) {
  va_list args;
  va_start(args, format);
  fprintf(stderr, "t=%llums: ", (unsigned long long)(now_us / 1000ull));
  vfprintf(stderr, format, args);
  fputc('\n', stderr);
  va_end(args);
  exit(1);
}

#define CHECK(condition) \
  do { \
    if (!(condition)) fail("%s:%d: %s", __FILE__, __LINE__, #condition); \
  } while (0)

static uint64_t duration(pocket_eink_waveform wf) {
  switch (wf) {
  case POCKET_EINK_WAVEFORM_A2:
    return 120000ull;
  case POCKET_EINK_WAVEFORM_DU:
    return 214000ull;
  case POCKET_EINK_WAVEFORM_GC16:
  case POCKET_EINK_WAVEFORM_GCK16:
    return 367000ull;
  default:
    return 300000ull;
  }
}

static bool in_flight(uint32_t marker) {
  for (uint32_t i = 0u; marker != 0u && i < MAX_JOBS; ++i) {
    if (jobs[i].active && jobs[i].marker == marker) return true;
  }
  return false;
}

static void panel_send(const eink_update *u) {
  const uint8_t *shown = eink_planner_shown(planner);
  CHECK(u->w > 1u && u->h > 1u && u->x + u->w <= W && u->y + u->h <= H);
  if (fail_sends > 0u) {
    --fail_sends;
    synced = false;
    eink_planner_sent(planner, 0u, now_us);
    return;
  }
  const uint32_t marker = ++next_marker;
  const bool fast =
      u->waveform == POCKET_EINK_WAVEFORM_A2 || u->waveform == POCKET_EINK_WAVEFORM_DU;
  uint32_t changed = 0u;
  for (uint32_t y = u->y; y < u->y + u->h; ++y) {
    for (uint32_t x = u->x; x < u->x + u->w; ++x) {
      const size_t i = (size_t)y * W + x;
      const uint8_t next = shown[i];
      changed += next != level[i] ? 1u : 0u;
      if (!u->full && next == level[i]) continue;
      if (in_flight(owner[i])) fail("%s drives (%u,%u) which is in flight",
                                    eink_reason_name(u->reason), x, y);
      if (fast) CHECK(next == 0u || next == 255u);
      if (u->waveform == POCKET_EINK_WAVEFORM_A2) CHECK(level[i] == 0u || level[i] == 255u);
      if (u->full) {
        residue[i] = 0u;
      } else if (dark ? next < level[i] && next <= 17u : next > level[i] && next >= 238u) {
        residue[i] = (uint8_t)(residue[i] < 255u ? residue[i] + 1u : 255u);
      }
      level[i] = next;
      owner[i] = marker;
      ++driven[i];
    }
  }
  /* The planner does not know what the panel showed before its first update. */
  CHECK(changed == u->changed_pixels || !synced);
  synced = true;
  uint32_t slot = 0u;
  while (slot < MAX_JOBS && jobs[slot].active) ++slot;
  CHECK(slot < MAX_JOBS);
  jobs[slot] = (job){marker != lose_marker, marker, now_us + duration(u->waveform)};
  ++updates;
  ++by_waveform[u->waveform];
  ++by_reason[u->reason];
  if (u->full) {
    ++fulls;
    full_area += (uint64_t)u->w * u->h;
    flashes += u->waveform == POCKET_EINK_WAVEFORM_GC16 ||
                       u->waveform == POCKET_EINK_WAVEFORM_GCK16
                   ? 1u
                   : 0u;
  } else {
    ++partials;
  }
  last_update = *u;
  if (verbose) {
    printf("  %7llu ms %-7s %-6u %s %4ux%-4u +%u+%u changed=%u\n",
           (unsigned long long)(now_us / 1000ull), eink_reason_name(u->reason),
           (unsigned)u->waveform, u->full ? "full   " : "partial", u->w, u->h, u->x, u->y,
           changed);
  }
  eink_planner_sent(planner, marker, now_us);
}

/* Run the refresh thread's loop until `until`. */
static void run(uint64_t until) {
  uint64_t busy_until = now_us;
  while (now_us < until) {
    uint64_t next = until;
    for (uint32_t i = 0u; i < MAX_JOBS; ++i) {
      if (jobs[i].active && jobs[i].done_us <= now_us) {
        jobs[i].active = false;
        CHECK(eink_planner_completed(planner, jobs[i].marker, now_us) > 0u);
      }
      if (jobs[i].active && jobs[i].done_us < next) next = jobs[i].done_us;
    }
    if (now_us >= busy_until) {
      eink_update u;
      uint64_t wake = 0u;
      if (eink_planner_next(planner, now_us, &u, &wake)) {
        panel_send(&u);
        busy_until = now_us + SUBMIT_US;
        continue;
      }
      if (wake <= now_us) fail("next() asked to wake in the past");
      if (wake < next) next = wake;
    } else if (busy_until < next) {
      next = busy_until;
    }
    now_us = next > now_us ? next : now_us + 1u;
  }
}

static void present(void) { eink_planner_write(planner, 0u, 0u, W, H, canvas, W, now_us); }
static void frame(void) {
  present();
  run(now_us + FRAME_US);
}
static void idle(uint64_t ms) { run(now_us + ms * 1000ull); }

static void fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t v) {
  for (uint32_t row = y; row < y + h && row < H; ++row) memset(canvas + (size_t)row * W + x, v, w);
}

/* A 6 px wide diagonal with gray edges, from t0 to t1. */
static void diagonal(uint32_t t0, uint32_t t1) {
  for (uint32_t t = t0; t < t1; ++t) {
    uint8_t *row = canvas + (size_t)(200u + t) * W + 200u + t;
    row[0] = 120u;
    memset(row + 1, 0, 6u);
    row[7] = 120u;
  }
}

/* Gray panels and thin black lines, standing in for UI. */
static void page(uint32_t seed) {
  memset(canvas, 255, sizeof(canvas));
  fill(100u, 100u, 1000u, 700u, 204u);
  for (uint32_t y = 120u + seed * 3u; y < 1600u; y += 24u) fill(120u, y, 900u, 3u + seed % 2u, 0u);
}

static void reset_counters(void) {
  updates = fulls = flashes = partials = 0u;
  full_area = 0u;
  memset(by_waveform, 0, sizeof(by_waveform));
  memset(by_reason, 0, sizeof(by_reason));
  memset(driven, 0, sizeof(driven));
}

static uint32_t residue_total(void) {
  uint32_t n = 0u;
  for (size_t i = 0u; i < W * H; ++i) n += residue[i] > 0u ? 1u : 0u;
  return n;
}

static void check_settled(void) {
  CHECK(!eink_planner_in_flight(planner));
  CHECK(memcmp(canvas, level, sizeof(canvas)) == 0);
}

static void start(uint32_t seed) {
  now_us = 1000000ull;
  reset_counters();
  synced = false;
  memset(level, 0x55, sizeof(level));
  planner = eink_planner_create(W, H);
  CHECK(planner != NULL);
  page(seed);
  present();
  eink_planner_request(planner, POCKET_EINK_WAVEFORM_GC16);
  idle(1000u);
  CHECK(updates == 1u && flashes == 1u);
  check_settled();
  reset_counters();
}

/* A stroke over gray UI drives its own pixels and nothing else. */
static void scenario_stroke(void) {
  start(0u);
  static uint8_t before[W * H];
  memcpy(before, canvas, sizeof(before));
  for (uint32_t t = 0u; t < 900u; t += 45u) {
    diagonal(t, t + 45u);
    frame();
  }
  const uint32_t while_drawing = updates;
  CHECK(while_drawing <= 24u);
  CHECK(by_waveform[POCKET_EINK_WAVEFORM_DU] >= 16u);
  idle(5000u);
  check_settled();
  uint32_t outside = 0u, repeated = 0u;
  for (size_t i = 0u; i < W * H; ++i) {
    if (canvas[i] == before[i]) {
      outside += driven[i];
    } else if (canvas[i] == 0u && driven[i] > 1u) {
      ++repeated;
    }
  }
  printf("updates=%u full=%u outside=%u repeated=%u\n", updates, fulls, outside, repeated);
  CHECK(outside == 0u && repeated == 0u && fulls == 0u);
}

/* Erasing leaves ghosting; the clean covers those tiles only. */
static void scenario_erase(void) {
  start(0u);
  static uint8_t before[W * H];
  memcpy(before, canvas, sizeof(before));
  for (uint32_t t = 0u; t < 900u; t += 45u) {
    diagonal(t, t + 45u);
    frame();
  }
  idle(2000u);
  reset_counters();
  for (uint32_t t = 0u; t < 900u; t += 45u) {
    for (uint32_t y = 200u + t; y < 245u + t; ++y) {
      memcpy(canvas + (size_t)y * W + 200u + t, before + (size_t)y * W + 200u + t, 60u);
    }
    frame();
  }
  idle(1200u);
  printf("full=%u area=%.1f%% residue=%u\n", fulls, 100.0 * (double)full_area / (W * H),
         residue_total());
  CHECK(fulls >= 1u && fulls <= EINK_MAX_FULL && flashes == 0u);
  CHECK(full_area * 100u < (uint64_t)W * H * 10u);
  CHECK(residue_total() == 0u);
  check_settled();
}

/* A page change is one FULL update; every sixth one flashes. */
static void scenario_pages(void) {
  start(0u);
  for (uint32_t n = 1u; n <= 12u; ++n) {
    page(n);
    present();
    idle(1500u);
    CHECK(updates == n && fulls == n && last_update.reason == EINK_REASON_PAGE);
    CHECK(flashes == n / 6u);
    CHECK((last_update.waveform == POCKET_EINK_WAVEFORM_GC16) == (n % 6u == 0u));
    CHECK(residue_total() == 0u);
    check_settled();
  }
  printf("pages=%u flashes=%u\n", updates, flashes);
}

/* A page change that starts at a pressed button is still a page change. */
static void scenario_navigate(void) {
  start(0u);
  fill(400u, 1520u, 432u, 128u, 220u); /* pressed */
  present();
  idle(100u);
  fill(400u, 1520u, 432u, 128u, 0u); /* selected, page follows */
  page(3u);
  fill(400u, 1520u, 432u, 128u, 0u);
  frame();
  fill(200u, 200u, 800u, 500u, 120u); /* a native canvas one frame later */
  frame();
  idle(1500u);
  printf("fast=%u pages=%u full=%u\n",
         by_waveform[POCKET_EINK_WAVEFORM_A2] + by_waveform[POCKET_EINK_WAVEFORM_DU],
         by_reason[EINK_REASON_PAGE], fulls);
  CHECK(by_reason[EINK_REASON_PAGE] >= 1u && by_reason[EINK_REASON_MOTION] == 0u);
  idle(4000u);
  check_settled();
}

/* A button press: grays get GL16, black/white gets DU, both PARTIAL. */
static void scenario_button(void) {
  start(0u);
  fill(400u, 900u, 200u, 3u, 90u);
  present();
  idle(100u);
  CHECK(updates == 1u && !last_update.full);
  CHECK(last_update.waveform == POCKET_EINK_WAVEFORM_GL16);
  CHECK(last_update.x == 400u && last_update.w == 208u);
  idle(1000u);
  fill(1100u, 1500u, 64u, 64u, 0u);
  present();
  idle(100u);
  CHECK(updates == 2u && last_update.waveform == POCKET_EINK_WAVEFORM_DU);
  idle(1000u);
  /* Clearing it leaves light ghosting, cleaned once the button rests. */
  fill(1100u, 1500u, 64u, 64u, 255u);
  present();
  idle(5000u);
  printf("updates=%u full=%u\n", updates, fulls);
  CHECK(residue_total() == 0u && flashes == 0u);
  check_settled();
}

/* Pixels that flip every frame use A2 and never queue behind each other. */
static void scenario_animation(void) {
  start(0u);
  const uint64_t begin = now_us;
  for (uint32_t n = 0u; n < 400u; ++n) {
    fill(300u, 1200u, 256u, 256u, 255u);
    fill(300u + (n * 16u) % 224u, 1200u + (n * 16u) % 224u, 32u, 32u, 0u);
    frame();
  }
  const uint32_t seconds = (uint32_t)((now_us - begin) / 1000000ull);
  uint32_t peak = 0u;
  for (size_t i = 0u; i < W * H; ++i) peak = residue[i] > peak ? residue[i] : peak;
  printf("seconds=%u updates=%u a2=%u full=%u peak=%u\n", seconds, updates,
         by_waveform[POCKET_EINK_WAVEFORM_A2], fulls, peak);
  CHECK(by_waveform[POCKET_EINK_WAVEFORM_A2] * 2u > updates);
  CHECK(by_reason[EINK_REASON_CLEAN] >= 1u && peak <= 60u);
  idle(8000u);
  CHECK(residue_total() == 0u);
  check_settled();
}

/* Gray content that changes three times a second keeps its grays and is still
 * cleaned although it never rests. */
static void scenario_life(void) {
  start(0u);
  uint32_t rng = 1u;
  for (uint32_t step = 0u; step < 240u; ++step) {
    for (uint32_t n = 0u; n < 200u; ++n) {
      rng = rng * 1664525u + 1013904223u;
      static const uint8_t shades[] = {10u, 112u, 158u, 198u, 228u, 255u, 255u, 255u};
      fill(112u + ((rng >> 8) % 40u) * 16u, 912u + ((rng >> 16) % 30u) * 16u, 15u, 15u,
           shades[(rng >> 28) & 7u]);
    }
    present();
    idle(333u);
  }
  printf("updates=%u gl16=%u fast=%u cleans=%u flashes=%u\n", updates,
         by_waveform[POCKET_EINK_WAVEFORM_GL16],
         by_waveform[POCKET_EINK_WAVEFORM_A2] + by_waveform[POCKET_EINK_WAVEFORM_DU],
         by_reason[EINK_REASON_CLEAN], flashes);
  CHECK(by_waveform[POCKET_EINK_WAVEFORM_GL16] > 200u);
  CHECK(by_reason[EINK_REASON_CLEAN] >= 1u);
  idle(8000u);
  CHECK(residue_total() == 0u);
  check_settled();
}

/* A small ghost next to content that never rests is cleaned anyway. */
static void scenario_neighbor(void) {
  start(0u);
  fill(1120u, 1000u, 48u, 48u, 0u);
  present();
  idle(1000u);
  fill(1120u, 1000u, 48u, 48u, 255u);
  for (uint32_t n = 0u; n < 240u; ++n) {
    fill(1168u, 1000u, 32u, 48u, n % 2u ? 90u : 120u);
    frame();
  }
  uint32_t left = 0u;
  for (uint32_t y = 1000u; y < 1048u; ++y) {
    for (uint32_t x = 1120u; x < 1168u; ++x) left += residue[y * W + x];
  }
  printf("left=%u\n", left);
  CHECK(left == 0u);
}

/* Random drawing converges on the wanted image without ghosting. */
static void scenario_random(void) {
  for (uint32_t seed = 1u; seed <= 6u; ++seed) {
    memset(residue, 0, sizeof(residue));
    memset(jobs, 0, sizeof(jobs));
    memset(owner, 0, sizeof(owner));
    start(seed);
    uint32_t rng = seed * 7919u;
    for (uint32_t n = 0u; n < 120u; ++n) {
      rng = rng * 1664525u + 1013904223u;
      const uint32_t w = 4u + (rng >> 20) % (n % 17u == 0u ? 1100u : 120u);
      const uint32_t h = 4u + (rng >> 12) % (n % 17u == 0u ? 1500u : 120u);
      fill((rng >> 4) % (W - w), (rng >> 7) % (H - h), w, h, (uint8_t)(((rng >> 24) & 15u) * 17u));
      present();
      idle(n % 5u == 0u ? 400u : 50u);
    }
    idle(12000u);
    CHECK(residue_total() == 0u);
    check_settled();
    const uint32_t settled = updates;
    idle(60000u);
    CHECK(updates == settled);
    eink_planner_destroy(planner);
  }
  planner = NULL;
  puts("converged");
}

/* Lost markers and failed sends delay content but do not lose it. */
static void scenario_faults(void) {
  start(0u);
  lose_marker = next_marker + 1u;
  fill(200u, 1000u, 64u, 64u, 0u);
  present();
  idle(100u);
  fill(200u, 1000u, 64u, 64u, 255u);
  present();
  idle(6000u);
  check_settled();
  fail_sends = 3u;
  fill(200u, 1000u, 64u, 64u, 0u);
  present();
  idle(2000u);
  CHECK(fail_sends == 0u && last_update.full);
  check_settled();
  puts("recovered");
}

static void scenario_modes(void) {
  start(0u);
  eink_planner_set_mode(planner, POCKET_EINK_WAVEFORM_DU);
  fill(200u, 1000u, 100u, 100u, 90u);
  present();
  idle(4000u);
  CHECK(updates == 1u && level[1050u * W + 250u] == 0u);
  eink_planner_set_mode(planner, POCKET_EINK_WAVEFORM_AUTO);
  idle(1000u);
  check_settled();
  reset_counters();
  eink_planner_set_mode(planner, POCKET_EINK_WAVEFORM_GC16);
  fill(200u, 1000u, 100u, 100u, 200u);
  fill(900u, 200u, 100u, 100u, 30u);
  present();
  idle(1000u);
  CHECK(updates == 2u && flashes == 2u && full_area < 40000u);
  check_settled();
  eink_planner_set_mode(planner, POCKET_EINK_WAVEFORM_AUTO);
  /* Dark mode swaps in the waveforms made for a black background. */
  dark = true;
  eink_planner_set_inverted(planner, true);
  for (size_t i = 0u; i < W * H; ++i) canvas[i] = (uint8_t)(255u - canvas[i]);
  present();
  eink_planner_request_swipe(planner, POCKET_EINK_SWIPE_LEFT);
  eink_planner_request(planner, POCKET_EINK_WAVEFORM_GC16);
  idle(1000u);
  CHECK(last_update.waveform == POCKET_EINK_WAVEFORM_GCK16);
  CHECK(last_update.swipe == POCKET_EINK_SWIPE_LEFT);
  fill(1100u, 1500u, 64u, 64u, 255u);
  present();
  idle(1000u);
  fill(1100u, 1500u, 64u, 64u, 0u);
  present();
  idle(5000u);
  CHECK(last_update.waveform == POCKET_EINK_WAVEFORM_GLKW16 && residue_total() == 0u);
  check_settled();
  puts("ok");
}

int main(int argc, char **argv) {
  static const struct {
    const char *name;
    void (*run)(void);
  } scenarios[] = {
      {"stroke", scenario_stroke},       {"erase", scenario_erase},
      {"pages", scenario_pages},         {"button", scenario_button},
      {"navigate", scenario_navigate},
      {"animation", scenario_animation}, {"life", scenario_life},
      {"neighbor", scenario_neighbor},   {"random", scenario_random},
      {"faults", scenario_faults},       {"modes", scenario_modes},
  };
  verbose = argc > 2 && strcmp(argv[2], "-v") == 0;
  for (size_t i = 0u; argc > 1 && i < sizeof(scenarios) / sizeof(scenarios[0]); ++i) {
    if (strcmp(argv[1], scenarios[i].name) == 0) {
      scenarios[i].run();
      eink_planner_destroy(planner);
      return 0;
    }
  }
  fprintf(stderr, "usage: %s <scenario> [-v]\n", argv[0]);
  return 2;
}

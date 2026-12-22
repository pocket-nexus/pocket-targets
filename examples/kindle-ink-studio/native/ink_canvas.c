/* SPDX-License-Identifier: MIT */
/* Native 512x512 high-contrast pixel engine for Kindle KPW5 "Ink Atelier".
 *
 * Renders three E-Ink-tailored interactive visual modes into a single persistent
 * 512x512 RGBA8 texture updated incrementally via `pocket_runtime_update_texture`:
 *   0. Ink Life (64x64 Conway's Game of Life with wet-ink grayscale trails and
 *      direct touch cell painting)
 *   1. Desk Clock Dial (crisp Swiss/Braun minimalist clock & Pomodoro ring)
 *   2. E-Ink Lab Specimens (16-level calibrated ramp, shaded sphere, 300 PPI
 *      line-pair grating, wave halftone, moire patterns) */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ink_canvas.h"
#include "kindle_kpw5_host.h"

#define CANVAS_W 512
#define CANVAS_H 512
#define LIFE_N 64
#define LIFE_CELL (CANVAS_W / LIFE_N) /* 8px */

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef enum {
  SCENE_LIFE = 0,
  SCENE_CLOCK = 1,
  SCENE_LAB = 2,
} canvas_scene;

/* Primary texture pixels (512x512 RGBA8) + scratch buffer for partial updates. */
static uint8_t g_pixels[CANVAS_W * CANVAS_H * 4];
static uint8_t g_dirty_scratch[CANVAS_W * CANVAS_H * 4];

static int32_t g_tex_handle = -1;
static bool g_dirty = false;
static int32_t g_dx0 = CANVAS_W, g_dy0 = CANVAS_H, g_dx1 = 0, g_dy1 = 0;

/* Current scene & logical screen rectangle (in 618x824 logical pixels). */
static canvas_scene g_scene = SCENE_LIFE;
static float g_rect_x = 53.0f;
static float g_rect_y = 60.0f;
static float g_rect_w = 512.0f;
static float g_rect_h = 512.0f;
static uint32_t g_rng = 0x5A17C0DEu;

/* Game of Life state */
static uint8_t g_life_cur[LIFE_N * LIFE_N];
static uint8_t g_life_next[LIFE_N * LIFE_N];
static uint8_t g_life_trail[LIFE_N * LIFE_N]; /* 0..4 wet ink persistence */
static bool g_life_running = true;
static bool g_life_trails = true;
static uint32_t g_life_gen = 0u;
static uint32_t g_life_pop = 0u;
static uint32_t g_life_speed_hz = 3u;
static uint64_t g_life_last_step_us = 0u;

/* Desk Clock / Pomodoro dial state */
static int32_t g_clock_hour = 10;
static int32_t g_clock_min = 10;
static int32_t g_clock_sec = 0;
static float g_pomo_progress = 0.0f; /* 0..1 */
static int32_t g_pomo_active = 0;

/* Lab specimen index */
static int32_t g_lab_specimen = 0;

static inline uint32_t xorshift32(void) {
  uint32_t x = g_rng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

static inline void mark_dirty(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > CANVAS_W) x1 = CANVAS_W;
  if (y1 > CANVAS_H) y1 = CANVAS_H;
  if (x0 >= x1 || y0 >= y1) return;
  if (!g_dirty) {
    g_dx0 = x0;
    g_dy0 = y0;
    g_dx1 = x1;
    g_dy1 = y1;
    g_dirty = true;
  } else {
    if (x0 < g_dx0) g_dx0 = x0;
    if (y0 < g_dy0) g_dy0 = y0;
    if (x1 > g_dx1) g_dx1 = x1;
    if (y1 > g_dy1) g_dy1 = y1;
  }
}

static inline void set_px_gray(int32_t x, int32_t y, uint8_t gray) {
  if (x < 0 || x >= CANVAS_W || y < 0 || y >= CANVAS_H) return;
  uint8_t *p = g_pixels + ((size_t)y * CANVAS_W + (size_t)x) * 4u;
  p[0] = gray;
  p[1] = gray;
  p[2] = gray;
  p[3] = 255u;
}

static inline void blend_px_gray(int32_t x, int32_t y, uint8_t gray, float alpha) {
  if (x < 0 || x >= CANVAS_W || y < 0 || y >= CANVAS_H) return;
  if (alpha <= 0.0f) return;
  uint8_t *p = g_pixels + ((size_t)y * CANVAS_W + (size_t)x) * 4u;
  if (alpha >= 1.0f) {
    p[0] = gray;
    p[1] = gray;
    p[2] = gray;
    p[3] = 255u;
    return;
  }
  float cur = (float)p[0];
  int32_t out = (int32_t)(cur + ((float)gray - cur) * alpha + 0.5f);
  if (out < 0) out = 0;
  if (out > 255) out = 255;
  p[0] = (uint8_t)out;
  p[1] = (uint8_t)out;
  p[2] = (uint8_t)out;
  p[3] = 255u;
}

/* ---- Conway's Game of Life with Wet-Ink Trails ---- */

static void life_render_cell(int32_t gx, int32_t gy) {
  int32_t idx = gy * LIFE_N + gx;
  uint8_t alive = g_life_cur[idx];
  uint8_t trail = g_life_trails ? g_life_trail[idx] : 0u;

  uint8_t fill = 252u;
  if (alive) {
    fill = 10u;
  } else if (trail == 4u) {
    fill = 112u;
  } else if (trail == 3u) {
    fill = 158u;
  } else if (trail == 2u) {
    fill = 198u;
  } else if (trail == 1u) {
    fill = 228u;
  }

  int32_t px0 = gx * LIFE_CELL;
  int32_t py0 = gy * LIFE_CELL;
  for (int32_t dy = 0; dy < LIFE_CELL; ++dy) {
    for (int32_t dx = 0; dx < LIFE_CELL; ++dx) {
      uint8_t c = (dx == 0 || dy == 0) ? 236u : fill;
      /* Rounded organic ink corners for live cells */
      if (alive && ((dx == 1 && dy == 1) || (dx == 7 && dy == 1) || (dx == 1 && dy == 7) ||
                    (dx == 7 && dy == 7))) {
        c = 84u;
      }
      set_px_gray(px0 + dx, py0 + dy, c);
    }
  }
  mark_dirty(px0, py0, px0 + LIFE_CELL, py0 + LIFE_CELL);
}

static void life_render_all(void) {
  for (int32_t gy = 0; gy < LIFE_N; ++gy) {
    for (int32_t gx = 0; gx < LIFE_N; ++gx) {
      life_render_cell(gx, gy);
    }
  }
}

static void life_set(int32_t x, int32_t y) {
  if (x >= 0 && x < LIFE_N && y >= 0 && y < LIFE_N) {
    g_life_cur[y * LIFE_N + x] = 1u;
    g_life_trail[y * LIFE_N + x] = 4u;
  }
}

static void life_recount(void) {
  uint32_t pop = 0u;
  for (int32_t i = 0; i < LIFE_N * LIFE_N; ++i) {
    pop += g_life_cur[i];
  }
  g_life_pop = pop;
}

static void life_load_preset(int32_t preset) {
  memset(g_life_cur, 0, sizeof(g_life_cur));
  memset(g_life_trail, 0, sizeof(g_life_trail));
  g_life_gen = 0u;

  if (preset == 0) {
    /* Gosper Glider Gun */
    static const int8_t gun[][2] = {
        {1, 5},  {1, 6},  {2, 5},  {2, 6},  {11, 5}, {11, 6}, {11, 7}, {12, 4}, {12, 8},
        {13, 3}, {13, 9}, {14, 3}, {14, 9}, {15, 6}, {16, 4}, {16, 8}, {17, 5}, {17, 6},
        {17, 7}, {18, 6}, {21, 3}, {21, 4}, {21, 5}, {22, 3}, {22, 4}, {22, 5}, {23, 2},
        {23, 6}, {25, 1}, {25, 2}, {25, 6}, {25, 7}, {35, 3}, {35, 4}, {36, 3}, {36, 4},
    };
    for (size_t i = 0u; i < sizeof(gun) / sizeof(gun[0]); ++i) {
      life_set(gun[i][0] + 10, gun[i][1] + 14);
    }
  } else if (preset == 1) {
    /* Pulsar (period-3 symmetrical oscillator) */
    static const int8_t quad[][2] = {
        {2, 1}, {3, 1}, {4, 1}, {1, 2}, {1, 3}, {1, 4}, {6, 2},
        {6, 3}, {6, 4}, {2, 6}, {3, 6}, {4, 6},
    };
    for (size_t i = 0u; i < sizeof(quad) / sizeof(quad[0]); ++i) {
      int32_t dx = quad[i][0];
      int32_t dy = quad[i][1];
      life_set(32 + dx, 32 + dy);
      life_set(32 - dx, 32 + dy);
      life_set(32 + dx, 32 - dy);
      life_set(32 - dx, 32 - dy);
    }
  } else if (preset == 2) {
    /* Acorn (methuselah — blooms for 5206 generations from 7 cells!) */
    static const int8_t acorn[][2] = {{0, 2}, {1, 0}, {1, 2}, {3, 1}, {4, 2}, {5, 2}, {6, 2}};
    for (size_t i = 0u; i < sizeof(acorn) / sizeof(acorn[0]); ++i) {
      life_set(28 + acorn[i][0], 30 + acorn[i][1]);
    }
  } else if (preset == 3) {
    /* Random soup in center */
    for (int32_t y = 14; y < LIFE_N - 14; ++y) {
      for (int32_t x = 14; x < LIFE_N - 14; ++x) {
        if ((xorshift32() % 100u) < 28u) {
          life_set(x, y);
        }
      }
    }
  }

  life_recount();
  if (g_scene == SCENE_LIFE) {
    life_render_all();
  }
}

static void life_step(void) {
  uint32_t pop = 0u;
  for (int32_t y = 0; y < LIFE_N; ++y) {
    for (int32_t x = 0; x < LIFE_N; ++x) {
      int32_t nb = 0;
      for (int32_t oy = -1; oy <= 1; ++oy) {
        int32_t ny = (y + oy + LIFE_N) % LIFE_N;
        for (int32_t ox = -1; ox <= 1; ++ox) {
          if (ox == 0 && oy == 0) continue;
          int32_t nx = (x + ox + LIFE_N) % LIFE_N;
          nb += g_life_cur[ny * LIFE_N + nx];
        }
      }
      int32_t idx = y * LIFE_N + x;
      uint8_t cur = g_life_cur[idx];
      uint8_t nxt = (cur ? (nb == 2 || nb == 3) : (nb == 3)) ? 1u : 0u;
      g_life_next[idx] = nxt;
      pop += nxt;
    }
  }

  for (int32_t y = 0; y < LIFE_N; ++y) {
    for (int32_t x = 0; x < LIFE_N; ++x) {
      int32_t idx = y * LIFE_N + x;
      uint8_t old_alive = g_life_cur[idx];
      uint8_t new_alive = g_life_next[idx];
      uint8_t old_trail = g_life_trail[idx];
      uint8_t new_trail = old_trail;
      if (new_alive) {
        new_trail = 4u;
      } else if (old_trail > 0u) {
        new_trail = (uint8_t)(old_trail - 1u);
      }
      g_life_cur[idx] = new_alive;
      g_life_trail[idx] = new_trail;
      if (old_alive != new_alive || (g_life_trails && old_trail != new_trail)) {
        life_render_cell(x, y);
      }
    }
  }
  ++g_life_gen;
  g_life_pop = pop;
}

/* ---- Minimalist Braun / Swiss Desk Clock & Pomodoro Dial ---- */

static void draw_thick_line(float x0, float y0, float x1, float y1, float half_w, uint8_t gray) {
  int32_t minx = (int32_t)floorf(fminf(x0, x1) - half_w - 2.0f);
  int32_t maxx = (int32_t)ceilf(fmaxf(x0, x1) + half_w + 2.0f);
  int32_t miny = (int32_t)floorf(fminf(y0, y1) - half_w - 2.0f);
  int32_t maxy = (int32_t)ceilf(fmaxf(y0, y1) + half_w + 2.0f);
  float vx = x1 - x0;
  float vy = y1 - y0;
  float len2 = vx * vx + vy * vy;
  if (len2 < 0.0001f) return;

  for (int32_t y = miny; y <= maxy; ++y) {
    for (int32_t x = minx; x <= maxx; ++x) {
      float t = (((float)x - x0) * vx + ((float)y - y0) * vy) / len2;
      if (t < 0.0f) t = 0.0f;
      if (t > 1.0f) t = 1.0f;
      float px = x0 + vx * t;
      float py = y0 + vy * t;
      float d = hypotf((float)x - px, (float)y - py);
      if (d <= half_w + 0.8f) {
        float a = d <= half_w ? 1.0f : (half_w + 0.8f - d) / 0.8f;
        blend_px_gray(x, y, gray, a);
      }
    }
  }
}

static void render_clock_dial(void) {
  /* Pure white paper face */
  for (int32_t i = 0; i < CANVAS_W * CANVAS_H; ++i) {
    g_pixels[i * 4 + 0] = 255u;
    g_pixels[i * 4 + 1] = 255u;
    g_pixels[i * 4 + 2] = 255u;
    g_pixels[i * 4 + 3] = 255u;
  }

  const float cx = 256.0f;
  const float cy = 256.0f;
  const float outer_r = 224.0f;
  const float pomo_r = 238.0f;

  /* Outer Pomodoro progress ring & crisp dial circle */
  for (int32_t y = 0; y < CANVAS_H; ++y) {
    for (int32_t x = 0; x < CANVAS_W; ++x) {
      float dx = (float)x - cx;
      float dy = (float)y - cy;
      float r = hypotf(dx, dy);
      if (fabsf(r - outer_r) <= 1.8f) {
        set_px_gray(x, y, 20u);
      } else if (fabsf(r - (outer_r - 12.0f)) <= 0.6f) {
        set_px_gray(x, y, 195u);
      }
      if (g_pomo_progress > 0.001f && fabsf(r - pomo_r) <= 4.5f) {
        float ang = atan2f(dx, -dy);
        if (ang < 0.0f) ang += (float)(2.0 * M_PI);
        float frac = ang / (float)(2.0 * M_PI);
        if (frac <= g_pomo_progress) {
          set_px_gray(x, y, g_pomo_active ? 16u : 120u);
        } else {
          set_px_gray(x, y, 224u);
        }
      }
    }
  }

  /* 60 minute ticks + 12 bold Braun hour indices */
  for (int32_t i = 0; i < 60; ++i) {
    float a = (float)i * (float)(2.0 * M_PI / 60.0) - (float)(M_PI / 2.0);
    float ca = cosf(a);
    float sa = sinf(a);
    bool is_hour = (i % 5) == 0;
    bool is_quarter = (i % 15) == 0;
    float r_in = is_quarter ? (outer_r - 36.0f) : (is_hour ? (outer_r - 28.0f) : (outer_r - 16.0f));
    float r_out = outer_r - 6.0f;
    float hw = is_quarter ? 3.5f : (is_hour ? 2.2f : 0.9f);
    uint8_t col = is_hour ? 12u : 112u;
    draw_thick_line(cx + ca * r_in, cy + sa * r_in, cx + ca * r_out, cy + sa * r_out, hw, col);
  }

  /* Hour hand */
  float h_ang = (((float)(g_clock_hour % 12) + (float)g_clock_min / 60.0f) / 12.0f) *
                    (float)(2.0 * M_PI) -
                (float)(M_PI / 2.0);
  draw_thick_line(cx - cosf(h_ang) * 24.0f, cy - sinf(h_ang) * 24.0f, cx + cosf(h_ang) * 124.0f,
                  cy + sinf(h_ang) * 124.0f, 5.5f, 12u);

  /* Minute hand */
  float m_ang = (((float)g_clock_min + (float)g_clock_sec / 60.0f) / 60.0f) * (float)(2.0 * M_PI) -
                (float)(M_PI / 2.0);
  draw_thick_line(cx - cosf(m_ang) * 32.0f, cy - sinf(m_ang) * 32.0f, cx + cosf(m_ang) * 176.0f,
                  cy + sinf(m_ang) * 176.0f, 3.6f, 24u);

  /* Crisp center pivot cap */
  for (int32_t y = (int32_t)cy - 12; y <= (int32_t)cy + 12; ++y) {
    for (int32_t x = (int32_t)cx - 12; x <= (int32_t)cx + 12; ++x) {
      float d = hypotf((float)x - cx, (float)y - cy);
      if (d <= 9.5f) {
        set_px_gray(x, y, d <= 3.5f ? 255u : 12u);
      }
    }
  }

  mark_dirty(0, 0, CANVAS_W, CANVAS_H);
}

/* ---- E-Ink Waveform & Dithering Lab Specimens ---- */

static void render_lab_specimen(void) {
  if (g_lab_specimen == 0) {
    /* Specimen 0: 16-step Carta ramp + continuous gradient + shaded 3D sphere + 300 PPI line pairs */
    for (int32_t y = 0; y < CANVAS_H; ++y) {
      for (int32_t x = 0; x < CANVAS_W; ++x) {
        uint8_t g = 255u;
        if (y < 96) {
          /* 16 discrete E-Ink gray steps */
          int32_t step = x / 32;
          g = (uint8_t)(step * 17);
        } else if (y < 148) {
          /* Continuous 0..255 gradient to expose dithering banding vs Bayer/Atkinson */
          g = (uint8_t)((x * 255) / (CANVAS_W - 1));
        } else if (y < 156) {
          g = 24u;
        } else if (y < 392) {
          if (x < 256) {
            /* Smoothly lit 3D sphere on soft vignette backdrop */
            float cx = 128.0f, cy = 274.0f, r = 96.0f;
            float dx = ((float)x - cx) / r;
            float dy = ((float)y - cy) / r;
            float d2 = dx * dx + dy * dy;
            if (d2 <= 1.0f) {
              float nz = sqrtf(1.0f - d2);
              float ndl = fmaxf(0.0f, -dx * 0.52f - dy * 0.58f + nz * 0.63f);
              float spec = powf(ndl, 10.0f) * 90.0f;
              float v = 18.0f + ndl * 210.0f + spec;
              g = (uint8_t)(v > 255.0f ? 255.0f : v);
            } else {
              float bg = 242.0f - hypotf((float)x - cx, (float)y - cy) * 0.35f;
              g = (uint8_t)(bg < 170.0f ? 170.0f : bg);
            }
          } else {
            /* Woodblock wave / mountain silhouette gradients */
            float fx = (float)(x - 256) / 256.0f;
            float fy = (float)(y - 156) / 236.0f;
            float sky = 252.0f - fy * 120.0f;
            float m1 = 0.42f + 0.14f * sinf(fx * 5.2f + 0.5f) + 0.05f * cosf(fx * 13.0f);
            float m2 = 0.64f + 0.10f * sinf(fx * 7.5f + 2.1f);
            float w1 = 0.80f + 0.05f * sinf(fx * 18.0f);
            if (fy > w1) {
              float stripe = sinf((fy - w1) * 90.0f + sinf(fx * 22.0f) * 2.0f);
              g = stripe > 0.0f ? 32u : 210u;
            } else if (fy > m2) {
              g = (uint8_t)(52.0f + (fy - m2) * 140.0f);
            } else if (fy > m1) {
              g = (uint8_t)(116.0f + (fy - m1) * 180.0f);
            } else {
              /* Rising sun disc */
              float sd = hypotf(fx - 0.68f, fy - 0.25f);
              g = sd < 0.13f ? 255u : (uint8_t)sky;
            }
          }
        } else if (y < 400) {
          g = 24u;
        } else {
          /* Bottom strip: 300 PPI high-frequency line-pair & checkerboard test */
          int32_t band = x / 128;
          if (band == 0) {
            g = (x & 1) ? 0u : 255u;
          } else if (band == 1) {
            g = ((x >> 1) & 1) ? 0u : 255u;
          } else if (band == 2) {
            g = (((x ^ y) & 1) != 0) ? 0u : 255u;
          } else {
            g = (((x + y) % 6) < 2) ? 0u : 255u;
          }
        }
        set_px_gray(x, y, g);
      }
    }
  } else {
    /* Specimen 1: Concentric optical moire & radial halftone starburst */
    const float cx = 256.0f, cy = 256.0f;
    for (int32_t y = 0; y < CANVAS_H; ++y) {
      for (int32_t x = 0; x < CANVAS_W; ++x) {
        float dx = (float)x - cx;
        float dy = (float)y - cy;
        float r = hypotf(dx, dy);
        float a = atan2f(dy, dx);
        float s1 = 0.5f + 0.5f * sinf(r * 0.22f);
        float s2 = 0.5f + 0.5f * cosf(a * 16.0f + r * 0.04f);
        float v = (s1 * 0.55f + s2 * 0.45f) * 255.0f;
        set_px_gray(x, y, (uint8_t)v);
      }
    }
  }
  mark_dirty(0, 0, CANVAS_W, CANVAS_H);
}

/* ---- Bridge helpers & module lifecycle hooks ---- */

static bool req_eq(const pocket_app_request *req, const char *s) {
  size_t len = strlen(s);
  return req->name_length == len && memcmp(req->name, s, len) == 0;
}

static const char *req_word2(const pocket_app_request *req, size_t *out_len) {
  const char *p = req->name + req->name_length;
  const char *end = req->text + req->text_length;
  while (p < end && (*p == ' ' || *p == '\t')) ++p;
  const char *start = p;
  while (p < end && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') ++p;
  *out_len = (size_t)(p - start);
  return start;
}

static bool word_eq(const char *w, size_t len, const char *s) {
  return len == strlen(s) && memcmp(w, s, len) == 0;
}

void ink_canvas_init(void) {
  g_tex_handle = -1;
  g_scene = SCENE_LIFE;
  life_load_preset(0);
}

void ink_canvas_on_app_start(pocket_app *app) {
  (void)app;
  (void)pocket_bridge_set_number("canvasHandle", -1.0);
  (void)pocket_bridge_set_number("lifeGen", (double)g_life_gen);
  (void)pocket_bridge_set_number("lifePop", (double)g_life_pop);
}

void ink_canvas_before_frame(void *context) {
  (void)context;
  const kindle_kpw5_input_state *inp = kindle_kpw5_host_input();
  const float inv_scale = 0.5f; /* 1236x1648 @2x -> 618x824 logical */

  if (g_scene == SCENE_LIFE && inp != NULL && inp->count > 0u) {
    float lx = (float)inp->points[0].x * inv_scale;
    float ly = (float)inp->points[0].y * inv_scale;
    bool inside = (lx >= g_rect_x && lx < g_rect_x + g_rect_w && ly >= g_rect_y &&
                   ly < g_rect_y + g_rect_h);
    if (inside) {
      float cx = ((lx - g_rect_x) / g_rect_w) * (float)CANVAS_W;
      float cy = ((ly - g_rect_y) / g_rect_h) * (float)CANVAS_H;
      int32_t gx = (int32_t)(cx / (float)LIFE_CELL);
      int32_t gy = (int32_t)(cy / (float)LIFE_CELL);
      for (int32_t oy = 0; oy <= 1; ++oy) {
        for (int32_t ox = 0; ox <= 1; ++ox) {
          int32_t tx = gx + ox;
          int32_t ty = gy + oy;
          if (tx >= 0 && tx < LIFE_N && ty >= 0 && ty < LIFE_N &&
              g_life_cur[ty * LIFE_N + tx] == 0u) {
            g_life_cur[ty * LIFE_N + tx] = 1u;
            g_life_trail[ty * LIFE_N + tx] = 4u;
            life_render_cell(tx, ty);
            ++g_life_pop;
          }
        }
      }
      (void)pocket_bridge_set_number("lifePop", (double)g_life_pop);
    }
  }

  /* Step Game of Life on its E-Ink-friendly cadence (1..6 Hz) when active. */
  if (g_scene == SCENE_LIFE && g_life_running && g_life_speed_hz > 0u) {
    uint64_t now = pocket_kindle_now_us();
    uint64_t interval = 1000000ull / (uint64_t)g_life_speed_hz;
    if (g_life_last_step_us == 0u || (now - g_life_last_step_us) >= interval) {
      g_life_last_step_us = now;
      life_step();
      (void)pocket_bridge_set_number("lifeGen", (double)g_life_gen);
      (void)pocket_bridge_set_number("lifePop", (double)g_life_pop);
    }
  }
}

int32_t ink_canvas_before_present(void *context, pocket_runtime *runtime) {
  (void)context;
  if (runtime == NULL) {
    return POCKET_STATUS_OK;
  }
  if (g_tex_handle < 0) {
    g_tex_handle =
        pocket_kindle_upload_texture_rgba(runtime, "ink-canvas", g_pixels, CANVAS_W, CANVAS_H);
    if (g_tex_handle >= 0) {
      (void)pocket_bridge_set_number("canvasHandle", (double)g_tex_handle);
      g_dirty = false;
    }
    return POCKET_STATUS_OK;
  }

  if (g_dirty && g_dx1 > g_dx0 && g_dy1 > g_dy0) {
    uint32_t x = (uint32_t)g_dx0;
    uint32_t y = (uint32_t)g_dy0;
    uint32_t w = (uint32_t)(g_dx1 - g_dx0);
    uint32_t h = (uint32_t)(g_dy1 - g_dy0);

    /* Pack dirty rectangle rows tightly for pocket_runtime_update_texture. */
    if (x == 0u && w == CANVAS_W) {
      (void)pocket_kindle_update_texture_rgba(runtime, g_tex_handle, 0u, y, w, h,
                                              g_pixels + (size_t)y * CANVAS_W * 4u);
    } else {
      for (uint32_t row = 0u; row < h; ++row) {
        memcpy(g_dirty_scratch + (size_t)row * w * 4u,
               g_pixels + ((size_t)(y + row) * CANVAS_W + x) * 4u, (size_t)w * 4u);
      }
      (void)pocket_kindle_update_texture_rgba(runtime, g_tex_handle, x, y, w, h, g_dirty_scratch);
    }
    g_dirty = false;
    g_dx0 = CANVAS_W;
    g_dy0 = CANVAS_H;
    g_dx1 = 0;
    g_dy1 = 0;
  }
  return POCKET_STATUS_OK;
}

void ink_canvas_on_request(void *context, const pocket_app_request *request) {
  (void)context;
  if (request == NULL) {
    return;
  }
  if (req_eq(request, "canvas.rect") && request->argc >= 4u) {
    g_rect_x = (float)request->args[0];
    g_rect_y = (float)request->args[1];
    g_rect_w = (float)request->args[2];
    g_rect_h = (float)request->args[3];
    return;
  }
  if (req_eq(request, "canvas.scene")) {
    size_t len = 0u;
    const char *arg = req_word2(request, &len);
    canvas_scene next = g_scene;
    if (word_eq(arg, len, "life")) next = SCENE_LIFE;
    else if (word_eq(arg, len, "clock")) next = SCENE_CLOCK;
    else if (word_eq(arg, len, "lab")) next = SCENE_LAB;

    g_scene = next;
    if (g_scene == SCENE_LIFE) {
      life_render_all();
    } else if (g_scene == SCENE_CLOCK) {
      render_clock_dial();
    } else if (g_scene == SCENE_LAB) {
      render_lab_specimen();
    }
    return;
  }
  if (req_eq(request, "life.play") && request->argc >= 1u) {
    g_life_running = (request->args[0] != 0.0);
    return;
  }
  if (req_eq(request, "life.step")) {
    g_life_running = false;
    life_step();
    (void)pocket_bridge_set_number("lifeGen", (double)g_life_gen);
    (void)pocket_bridge_set_number("lifePop", (double)g_life_pop);
    return;
  }
  if (req_eq(request, "life.speed") && request->argc >= 1u) {
    int32_t hz = (int32_t)request->args[0];
    if (hz < 1) hz = 1;
    if (hz > 8) hz = 8;
    g_life_speed_hz = (uint32_t)hz;
    return;
  }
  if (req_eq(request, "life.trails") && request->argc >= 1u) {
    g_life_trails = (request->args[0] != 0.0);
    if (g_scene == SCENE_LIFE) life_render_all();
    return;
  }
  if (req_eq(request, "life.preset") && request->argc >= 1u) {
    life_load_preset((int32_t)request->args[0]);
    (void)pocket_bridge_set_number("lifeGen", (double)g_life_gen);
    (void)pocket_bridge_set_number("lifePop", (double)g_life_pop);
    return;
  }
  if (req_eq(request, "life.clear")) {
    memset(g_life_cur, 0, sizeof(g_life_cur));
    memset(g_life_trail, 0, sizeof(g_life_trail));
    g_life_gen = 0u;
    g_life_pop = 0u;
    if (g_scene == SCENE_LIFE) life_render_all();
    (void)pocket_bridge_set_number("lifeGen", 0.0);
    (void)pocket_bridge_set_number("lifePop", 0.0);
    return;
  }
  if (req_eq(request, "clock.update") && request->argc >= 5u) {
    int32_t nh = (int32_t)request->args[0];
    int32_t nm = (int32_t)request->args[1];
    int32_t ns = (int32_t)request->args[2];
    float np = (float)request->args[3];
    int32_t na = (int32_t)request->args[4];
    bool changed = (nh != g_clock_hour || nm != g_clock_min ||
                    fabsf(np - g_pomo_progress) > 0.005f || na != g_pomo_active);
    g_clock_hour = nh;
    g_clock_min = nm;
    g_clock_sec = ns;
    g_pomo_progress = np;
    g_pomo_active = na;
    if (g_scene == SCENE_CLOCK && changed) {
      render_clock_dial();
    }
    return;
  }
  if (req_eq(request, "lab.specimen") && request->argc >= 1u) {
    g_lab_specimen = (int32_t)request->args[0];
    if (g_scene == SCENE_LAB) {
      render_lab_specimen();
    }
    return;
  }
}

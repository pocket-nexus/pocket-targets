/* SPDX-License-Identifier: MIT */
/* PocketJS display output for the E0470A03 panel: 684x1216 portrait pixels in
 * Gray8Class. New black and text erasure start at once. The next presentation
 * confirms area erasures. Still blocks converge to their 16-level grays.
 *
 *   epd_display_init();
 *   for (;;) {
 *     pocket_runtime_advance(runtime);
 *     if (epd_display_ready()) {
 *       pocket_runtime_present(runtime);
 *       epd_display_presented();
 *     } else {
 *       pocket_runtime_skip_presentation(runtime);
 *     }
 *   }
 *
 * All calls belong on the thread that runs the runtime. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pocket_drivers.h"

#define EPD_DISPLAY_WIDTH 684u
#define EPD_DISPLAY_HEIGHT 1216u
/* Rows of a strip, and pocket_runtime_config.frame_buffer_budget for them. */
#define EPD_DISPLAY_STRIP_ROWS 32u
#define EPD_DISPLAY_STRIP_BYTES (EPD_DISPLAY_WIDTH * 2u * EPD_DISPLAY_STRIP_ROWS)

typedef struct {
  uint32_t flushes;      /* strips */
  uint32_t blocks;       /* 32x32 blocks converted */
  uint32_t tone_cycles;  /* DWT cycles in the conversion, wrapping */
  uint32_t write_cycles; /* and in the streaming core */
  uint32_t moves;        /* frames that moved content */
  uint32_t moved;        /* blocks sent after a move, without being drawn */
  uint32_t move_cycles;  /* and the cycles for them outside the streaming core */
  uint32_t waiting;      /* blocks that are not at their gray */
  uint32_t batches;      /* convergence batches */
} epd_display_stats;

/* Starts the panel, which clears itself to white in about 0.5 s. */
bool epd_display_init(void);
/* False while the panel clears itself or runs a full refresh. */
bool epd_display_ready(void);
/* Minimum spacing and lighter moving strokes for vertical moves. Both off by default. */
void epd_display_scroll_interval(uint32_t ms, bool light_text);
/* Call even for a presentation with no damage to confirm pending erasures.
 * Commits the strips and moves, starts any prepared convergence and requests
 * a full refresh when ghosting has built up and the screen is still. */
void epd_display_presented(void);
/* Drive every pixel through the panel's full waveform, about 0.6 s, as soon as
 * the running changes end. */
void epd_display_refresh(void);
/* Try another VCOM than the board's calibration until the next start: 1200 to
 * 2800 mV below ground, in steps of 10. It holds from the first drive after the running changes; what is
 * on the screen keeps its look until epd_display_refresh. False when the value
 * is out of range. */
bool epd_display_set_vcom(uint32_t mv);
void epd_display_stats_get(epd_display_stats *out);

const pocket_display_output_v1 *epd_display_vtable(void);

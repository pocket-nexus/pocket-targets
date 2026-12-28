/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * What every pixel of the panel gets in the next scan. No hardware access.
 *
 * The SSD1677 scans one waveform per activation, and two RAM bits per pixel
 * select one of four source voltage sequences of it. Each activation here is
 * a pulse of a few frames: a pixel is pushed towards black, pushed towards
 * white, pushed towards white for half the pulse, or left alone. Pixels change
 * direction between pulses, so new content does not wait for old content.
 *
 * A pixel's state is one number, its charge: the time it was driven towards black
 * minus the time it was driven towards white. White is less than one frame, black
 * is DRIVE_BLACK or more, and a gray is deep black less what its two scans take
 * off. The two source voltages are equal in size, so the
 * charge is also the direct current the pixel has taken, which therefore stays
 * within DRIVE_LIMIT for any content. Every pulse ends with a frame at 0 V, which
 * takes the drive voltage off the pixels until the next pulse.
 */
#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "m5_papermono/epd_block.h"

/* Blocks of 32 x 32 pixels. Columns are 32 gate lines each and rows 32 source
 * lines, which are the screen's columns and rows in portrait orientation. A
 * block's word j is its gate line j. */
#define DRIVE_SIDE M5_PAPERMONO_EPD_SIDE
#define DRIVE_COLUMNS M5_PAPERMONO_EPD_COLUMNS
#define DRIVE_ROWS M5_PAPERMONO_EPD_ROWS

/* Charges count thirds of a 4.92 ms frame, the shortest the controller has. A
 * frame of rate code 6 takes 6.56 ms, 4 thirds. */
#define DRIVE_FRAME 3u
#define DRIVE_SLOW_FRAME 4u
/* The ink looks dark after about 10 frames and goes on getting darker: M5GFX's
 * "text" and "fast" waveforms take 28 at the same voltage, and with 12 this
 * panel's black is a grainy gray. */
#define DRIVE_BLACK_FRAMES 28u
#define DRIVE_BLACK (DRIVE_BLACK_FRAMES * DRIVE_FRAME)
/* Black from short pulses is speckled. A block that is still gets the rest in long
 * ones, and its grays start from there. */
#define DRIVE_DEEP_FRAMES 36u
#define DRIVE_DEEP (DRIVE_DEEP_FRAMES * DRIVE_FRAME)
#define DRIVE_LIMIT (DRIVE_DEEP - 1u + DRIVE_LONG * DRIVE_FRAME)
#define DRIVE_BITS 7u  /* of a charge */
#define DRIVE_LONG 4u  /* frames of a pulse that drives a large area */
#define DRIVE_SHORT 2u /* and of one that drives a small area */

/* A gray is made in two scans towards white, from deep black. Each has three
 * lengths and leaves the pixel alone with code 0: 15 combinations. From white, a
 * gray takes a few frames towards black, and the ink of neighboring pixels follows
 * those by different amounts: it is speckled. Ink that comes from black has all
 * been moved before. */
#define DRIVE_INKS M5_PAPERMONO_EPD_TONES
typedef struct {
  uint8_t code[2]; /* in the first and in the second scan */
} drive_gray;
extern const drive_gray drive_grays[DRIVE_INKS]; /* [0] and [15] are not grays */
/* Charge that code 0 to 3 of a scan takes off. */
extern const uint8_t drive_gray_charge[2][4];

/* A block's black deepens and its grays develop when it has not changed for this long. */
#define DRIVE_STILL_MS 300u
/* Or for this long while other blocks change: that takes long pulses and scans that
 * last 50 ms, for all of the screen, and what moves elsewhere is held up by them. */
#define DRIVE_STILL_BESIDE_MS 3000u
/* A block that has changed this often is cleaned of ghosting once it has not
 * changed for this long, and with it those that changed half as often. */
#define DRIVE_CLEAN_CHANGES 24u
#define DRIVE_CLEAN_STILL_MS 5000u
/* Or for this long while other blocks change: they are held up, too, and what moves
 * may soon come back to the block. */
#define DRIVE_CLEAN_BESIDE_MS 30000u

typedef m5_papermono_epd_block drive_content;

typedef struct {
  drive_content content; /* the application writes it */
  uint32_t had_grays;    /* 0: the planes after `charge` are zero */
  uint32_t charge[DRIVE_BITS][DRIVE_SIDE]; /* bit planes, lowest first */
  uint32_t shown[4][DRIVE_SIDE]; /* the gray the pixel shows, as in the content, or 0 */
  uint32_t half[DRIVE_SIDE];     /* it still misses the second scan */
  /* The pixel left a gray and has not been white or deep black since, so its charge
   * does not say how black it is: it is black when it is deep black. */
  uint32_t left_gray[DRIVE_SIDE];
  /* It left one so dark that its charge has no room for the way back. It goes to
   * white first. */
  uint32_t via_white[DRIVE_SIDE];
} drive_block;

typedef enum {
  DRIVE_NONE,
  DRIVE_ZERO,  /* write the RAM and scan nothing: the next scan writes less */
  DRIVE_PULSE, /* towards the rails */
  DRIVE_GRAYS, /* from black to the grays, the first scan */
  DRIVE_GRAYS_2, /* and the second, for the grays that need it */
  DRIVE_SHAKE, /* every pixel is black: loosen the ink. Nothing to write */
} drive_kind;

typedef struct {
  drive_kind kind;
  uint8_t frames; /* DRIVE_PULSE: DRIVE_LONG or DRIVE_SHORT */
  /* The blocks to write, per column: rows first to end - 1; none when equal. */
  uint8_t first[DRIVE_COLUMNS], end[DRIVE_COLUMNS];
} drive_scan;

typedef struct {
  drive_block *blocks; /* DRIVE_ROWS * DRIVE_COLUMNS, row by row, zeroed */

  /* Bit c of word r is the block in row r and column c. */
  _Atomic uint32_t changed[DRIVE_ROWS]; /* new content, set by the application */
  _Atomic bool clean_all;               /* asked for by the application */

  uint32_t moving[DRIVE_ROWS];   /* may have pixels to drive */
  uint32_t written[DRIVE_ROWS];  /* the controller's RAM is not all zero */
  uint32_t unsettled[DRIVE_ROWS]; /* has grays to develop or black to deepen */
  uint32_t settling[DRIVE_ROWS]; /* goes to deep black where it has black or grays */
  uint32_t half[DRIVE_ROWS];     /* waits for the second scan of its grays */
  uint32_t cleaning[DRIVE_ROWS]; /* goes to black, then to white, then back */
  bool cleaning_black;
  bool shake; /* all of the screen is cleaned, and shaken when it is black */
  bool blank; /* every block goes to white, whatever its content */
  bool coarse; /* the last pulse left pixels that a long pulse drives */
  bool fine;   /* and one held up by pixels that only a short pulse drives */
  uint32_t last_change; /* of any block */
  uint32_t changed_at[DRIVE_ROWS][DRIVE_COLUMNS];
  uint8_t changes[DRIVE_ROWS][DRIVE_COLUMNS]; /* since the last cleaning */
} drive;

/* The panel is white and `blocks` are zeroed. */
void drive_init(drive *d, drive_block *blocks);

/* The panel has been cleared again: white, and the RAM zero. */
void drive_restart(drive *d);
/* While set, all of the screen is white, and its charges become zero. */
void drive_blank(drive *d, bool blank, uint32_t now_ms);

/* From the application's task: `content` for a block. False when the block
 * has it already. */
bool drive_put(drive *d, unsigned row, unsigned column, const drive_content *content);
/* From any task: clean the whole screen, with a shake. */
void drive_clean(drive *d);

/* From the engine's task. `drive_next` selects the next scan; then
 * `drive_column` is called for every column with first < end, in any order.
 * It writes the two RAM planes of the column's blocks, 32 gate lines of
 * end - first words each, and returns whether a pixel is driven. */
void drive_next(drive *d, uint32_t now_ms, drive_scan *scan);
bool drive_column(drive *d, const drive_scan *scan, unsigned column, uint32_t *bw, uint32_t *red);
/* Milliseconds until drive_next has something to do without new content;
 * UINT32_MAX when only new content can cause it. */
uint32_t drive_idle_ms(const drive *d, uint32_t now_ms);

/* The 105 bytes of command 0x32 for a scan, for the voltages of `clear` too. */
#define DRIVE_LUT_BYTES 105u
void drive_waveform(const drive_scan *scan, uint8_t lut[DRIVE_LUT_BYTES]);
/* The same for all four codes, whatever the RAM has: every pixel to black and to
 * white, with no net direct current. Ends in white from any state. */
void drive_waveform_clear(uint8_t lut[DRIVE_LUT_BYTES]);
/* Also for all four codes: white and black in quick turns, with no net direct
 * current. Ink that has rested follows a voltage better after it. */
void drive_waveform_shake(uint8_t lut[DRIVE_LUT_BYTES]);
/* One pulse whose codes 1, 2 and 3 push `frames[0..2]` frames, none less than the
 * one before, towards black or white; for measuring what the panel shows then. */
void drive_waveform_steps(const uint8_t frames[3], bool white, uint8_t lut[DRIVE_LUT_BYTES]);

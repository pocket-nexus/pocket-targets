/* SPDX-License-Identifier: MIT */
#pragma once

#include "epd_drive.h"

/* One bit per pixel, in the same order and polarity as drive_content.black.
 * Only the RAM transfer inverts it to the controller's white = 1. */
typedef struct {
  uint32_t black[DRIVE_ROWS][DRIVE_COLUMNS][DRIVE_SIDE];
} diff_image;

typedef struct {
  /* One application writer. Publish a frame only after its last strip. */
  diff_image drawing;
  uint32_t dirty[DRIVE_ROWS];

  /* Shared under the submit lock. Several commits can replace one another
   * while the panel is busy. */
  diff_image latest;
  bool pending;

  /* Panel task only. front is the last successful activation. */
  diff_image pair[2];
  unsigned front;
} diff_drive;

enum { DIFF_FRAMES = 20 };
extern const uint8_t diff_lut[DRIVE_LUT_BYTES];
extern const uint8_t diff_clear_lut[DRIVE_LUT_BYTES];

/* Start with a zeroed diff_drive and a white panel. */
void diff_put(diff_drive *d, unsigned row, unsigned column, const drive_content *block);
/* Serialize these three calls. The lock is never held during SPI or BUSY. */
bool diff_commit(diff_drive *d);
bool diff_prepare(diff_drive *d);
void diff_restart(diff_drive *d);

/* The panel task can read this pair until it completes the scan. */
bool diff_blank(diff_drive *d);
void diff_chart(diff_drive *d);
void diff_column(const diff_drive *d, unsigned column, uint32_t *bw, uint32_t *red);
void diff_complete(diff_drive *d);

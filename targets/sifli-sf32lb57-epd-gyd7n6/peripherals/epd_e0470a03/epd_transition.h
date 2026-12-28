/* SPDX-License-Identifier: MIT */
#pragma once

#include "epd_stream.h"

static inline uint32_t epd_phase(uint32_t value) {
  while (value >= EPD_RING)
    value -= EPD_RING;
  return value;
}

/* A set rail bit is white. Keep only black areas from the last drawing.
 * A position vacated by text is usually white area in the new drawing. */
static inline uint32_t epd_keep_black(uint32_t rails, uint32_t area) {
  return ~rails & area;
}

/* Leave a departing solid pixel's tag alone for one presentation. Never
 * extend a gray drive or an erasure that was already deferred. */
static inline uint32_t epd_defer_white(uint32_t old, uint32_t next, uint32_t keep,
                                       uint32_t grays) {
  return next & ~old & keep & ~grays;
}

/* Exclusive ends on the scan clock. New black always starts at first. */
typedef struct {
  uint32_t black, white, from_black;
} epd_transition;

static inline epd_transition epd_transition_tags(const epd_stream_wave *wave, uint32_t first) {
  return (epd_transition){
      .black = epd_phase(first + wave->black),
      .white = EPD_TAG_WHITE + epd_phase(first + wave->white),
      .from_black = EPD_TAG_WHITE + epd_phase(first + wave->white + wave->pre)};
}

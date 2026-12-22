/* SPDX-License-Identifier: MIT */
/* E-Ink refresh planner: decides which rectangle to refresh, when, and with
 * which waveform. It performs no I/O, starts no thread and reads no clock, so
 * a host test can drive it with a simulated panel.
 *
 * Panel behavior it relies on (measured on hwtcon_v2, Kindle Paperwhite 5):
 *   - A PARTIAL update drives the pixels whose gray level changed since the
 *     last update and leaves every other pixel in its rectangle untouched. The
 *     rectangle of a PARTIAL update may therefore be a loose bounding box.
 *   - A FULL update drives every pixel in its rectangle. It is the only way to
 *     remove ghosting from pixels whose gray level did not change.
 *   - Updates run concurrently unless they drive the same pixels. A PARTIAL
 *     update that drives a pixel already in flight is queued by the kernel; a
 *     FULL update over pixels in flight does not drive those pixels.
 *
 * Policy in AUTO mode, per group of adjacent changed 16x16 tiles:
 *   content  Black/white content uses DU; content with grays uses GL16. Both
 *            are PARTIAL.
 *   motion   A group that keeps changing at intervals below EINK_MOTION_US is
 *            drawn as a black/white preview: A2 where black/white pixels keep
 *            flipping, DU otherwise. Unchanged gray pixels keep their gray.
 *   settle   Preview pixels get their gray level (GL16 PARTIAL) once the
 *            content around them has been unchanged for EINK_QUIET_US, or after
 *            EINK_SETTLE_MAX_US next to content that keeps changing.
 *   clean    A FULL update of the tiles that carry ghosting, EINK_QUIET_US
 *            after motion and EINK_IDLE_US after other changes. Ghosting next to
 *            or inside content that keeps changing is cleaned when it is
 *            EINK_GHOST_MAX_US old.
 *   page     A frame that changes at least EINK_PAGE_PERCENT of the screen is
 *            one FULL update.
 *   flash    FULL updates use GLR16 (REAGL). Where a quarter of the rectangle
 *            has had EINK_FLASH_EVERY - 1 of them, the next one is GC16. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pocket_kindle/eink.h"

#define EINK_TILE 16u

#define EINK_MOTION_US 280000ull
#define EINK_QUIET_US 500000ull
#define EINK_SETTLE_MAX_US 1000000ull
#define EINK_IDLE_US 3000000ull
#define EINK_GHOST_MAX_US 10000000ull
/* A marker that never completes is dropped after this time. */
#define EINK_FLIGHT_TIMEOUT_US 1500000ull
#define EINK_PAGE_PERCENT 30u
#define EINK_FLASH_EVERY 6u

#define EINK_MAX_FLIGHT 24u
#define EINK_MAX_FULL 8u

typedef enum {
  EINK_REASON_CONTENT = 0,
  EINK_REASON_MOTION,
  EINK_REASON_SETTLE,
  EINK_REASON_CLEAN,
  EINK_REASON_PAGE,
  EINK_REASON_REQUEST,
} eink_reason;

typedef struct {
  uint32_t x, y, w, h;
  pocket_eink_waveform waveform;
  bool full;
  pocket_eink_swipe swipe;
  eink_reason reason;
  /* Pixels whose gray level this update changes. */
  uint32_t changed_pixels;
} eink_update;

typedef struct eink_planner eink_planner;

eink_planner *eink_planner_create(uint32_t width, uint32_t height);
void eink_planner_destroy(eink_planner *p);

void eink_planner_set_mode(eink_planner *p, pocket_eink_waveform mode);
void eink_planner_set_inverted(eink_planner *p, bool inverted);

/* Replace the wanted gray levels of a rectangle. */
void eink_planner_write(eink_planner *p, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        const uint8_t *src, size_t src_stride, uint64_t now_us);

/* Queue a FULL update of the whole screen with this waveform. */
void eink_planner_request(eink_planner *p, pocket_eink_waveform waveform);
/* Attach a hardware swipe to the next content, page or requested update. */
void eink_planner_request_swipe(eink_planner *p, pocket_eink_swipe swipe);

/* Choose the next update. On true, the caller copies the update's rectangle
 * from eink_planner_shown() to the framebuffer, sends it, reports the marker
 * with eink_planner_sent(), waits until the kernel has read the framebuffer and
 * calls eink_planner_next() again. On false, nothing is due before *wake_us
 * (UINT64_MAX: until the next write, request or completion). */
bool eink_planner_next(eink_planner *p, uint64_t now_us, eink_update *out, uint64_t *wake_us);

/* Gray levels as sent to the panel; stride is the panel width. */
const uint8_t *eink_planner_shown(const eink_planner *p);

/* Report the marker of the update returned last. Marker 0 reports that sending
 * failed: the rectangle is queued again as a FULL update. */
void eink_planner_sent(eink_planner *p, uint32_t marker, uint64_t now_us);

/* Report a completed marker. Returns the time since it was sent, or 0 if the
 * marker is not one of this planner's updates. */
uint64_t eink_planner_completed(eink_planner *p, uint32_t marker, uint64_t now_us);

bool eink_planner_in_flight(const eink_planner *p);

const char *eink_reason_name(eink_reason reason);

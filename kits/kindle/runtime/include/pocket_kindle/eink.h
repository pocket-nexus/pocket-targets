/* SPDX-License-Identifier: MIT */
/* E-Ink vocabulary shared by the display adapter, the refresh planner and the
 * board host. No PocketJS dependency. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* EPDC waveform. As a display mode, AUTO lets the refresh planner choose per
 * update; any other value is used for every content update. */
typedef enum {
  POCKET_EINK_WAVEFORM_AUTO = 0,
  POCKET_EINK_WAVEFORM_A2 = 1,
  POCKET_EINK_WAVEFORM_DU = 2,
  POCKET_EINK_WAVEFORM_GLR16 = 3,
  POCKET_EINK_WAVEFORM_GC16 = 4,
  POCKET_EINK_WAVEFORM_GCK16 = 5,
  POCKET_EINK_WAVEFORM_GLKW16 = 6,
  POCKET_EINK_WAVEFORM_GL16 = 7,
} pocket_eink_waveform;

/* RGBA8 -> Y8 E-Ink dithering algorithm. */
typedef enum {
  POCKET_EINK_DITHER_NONE = 0,
  POCKET_EINK_DITHER_BAYER4 = 1,
  POCKET_EINK_DITHER_ATKINSON = 2,
} pocket_eink_dither;

/* Optional hardware swipe transition (MTK hwtcon). */
typedef enum {
  POCKET_EINK_SWIPE_NONE = 0,
  POCKET_EINK_SWIPE_DOWN = 1,
  POCKET_EINK_SWIPE_UP = 2,
  POCKET_EINK_SWIPE_LEFT = 3,
  POCKET_EINK_SWIPE_RIGHT = 4,
} pocket_eink_swipe;

#ifdef __cplusplus
}
#endif

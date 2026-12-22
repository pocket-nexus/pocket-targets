/* SPDX-License-Identifier: MIT */
/* Standalone Linux BSP for Amazon Kindle Paperwhite 5 (11th Gen, MT8110 Bellatrix/Malbec).
 *
 * Zero PocketJS dependency: wraps `/dev/fb0` (`hwtcon_v2` MTK EPDC),
 * `pt_mt` Type-B multi-touch evdev, `bd71828-pwrkey`, `fp9966` dual-tone
 * frontlight, `bd71827_bat` power supply, and `eink_hall` lid sensor. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KINDLE_KPW5_PANEL_WIDTH 1236u
#define KINDLE_KPW5_PANEL_HEIGHT 1648u
#define KINDLE_KPW5_MAX_CONTACTS 10u

/* MTK hwtcon_v2 waveform modes (Kindle Paperwhite 5, Linux 4.9.77-lab126). */
typedef enum {
  KPW5_WF_INIT = 0,
  KPW5_WF_DU = 1,
  KPW5_WF_GC16 = 2,
  KPW5_WF_GL16 = 3,
  KPW5_WF_GLR16 = 4,
  KPW5_WF_GLD16 = 5,
  KPW5_WF_A2 = 6,
  KPW5_WF_DU4 = 7,
  KPW5_WF_GCK16 = 8,
  KPW5_WF_GLKW16 = 9,
  KPW5_WF_AUTO = 257,
} kindle_kpw5_waveform;

/* MTK hwtcon_v2 hardware swipe direction. */
typedef enum {
  KPW5_SWIPE_NONE = -1,
  KPW5_SWIPE_DOWN = 0,
  KPW5_SWIPE_UP = 1,
  KPW5_SWIPE_LEFT = 2,
  KPW5_SWIPE_RIGHT = 3,
} kindle_kpw5_swipe;

typedef struct {
  char waveform_file[100];
  int32_t vcom_mv;
  int32_t temp_c;
  int32_t temp_zone;
} kindle_kpw5_panel_info;

typedef struct {
  uint32_t id;
  int32_t x;        /* 0 .. 1235 */
  int32_t y;        /* 0 .. 1647 */
  int32_t pressure; /* 0 .. 255 */
  int32_t major;    /* 0 .. 255 */
} kindle_kpw5_touch_point;

typedef struct {
  uint32_t count;
  kindle_kpw5_touch_point points[KINDLE_KPW5_MAX_CONTACTS];
  bool power_key_down;
  bool power_key_clicked;
  bool dropped;
} kindle_kpw5_input_state;

typedef struct {
  int32_t capacity_pct;
  bool charging;
  int32_t voltage_mv;
  int32_t current_ma;
  int32_t temp_c;
  int32_t cycles;
  bool lid_closed;
} kindle_kpw5_power_info;

typedef struct kindle_kpw5_bsp kindle_kpw5_bsp;

/* Open `/dev/fb0` and evdev input devices (`pt_mt`, `bd71828-pwrkey`). */
kindle_kpw5_bsp *kindle_kpw5_bsp_open(void);
void kindle_kpw5_bsp_close(kindle_kpw5_bsp *bsp);

/* Display geometry reported by `FBIOGET_VSCREENINFO` / `FBIOGET_FSCREENINFO`. */
uint32_t kindle_kpw5_fb_width(const kindle_kpw5_bsp *bsp);
uint32_t kindle_kpw5_fb_height(const kindle_kpw5_bsp *bsp);
uint32_t kindle_kpw5_fb_stride(const kindle_kpw5_bsp *bsp);

/* Copy an 8-bit grayscale rectangle into the mmap'd framebuffer. */
int32_t kindle_kpw5_fb_blit_y8(kindle_kpw5_bsp *bsp, uint32_t x, uint32_t y, uint32_t w,
                               uint32_t h, const uint8_t *src, size_t src_stride);

/* Submit an `MXCFB_SEND_UPDATE_MTK` refresh on `/dev/fb0`.
 *
 * `full` selects `UPDATE_MODE_FULL`, which drives every pixel of the rectangle.
 * Otherwise only the pixels whose gray level differs from the last update are
 * driven. DU and A2 can only reach black and white: write 0 or 255 for every
 * pixel the update changes. */
int32_t kindle_kpw5_fb_refresh(kindle_kpw5_bsp *bsp, uint32_t x, uint32_t y, uint32_t w,
                               uint32_t h, kindle_kpw5_waveform waveform, bool full,
                               kindle_kpw5_swipe swipe, uint32_t *out_marker);

int32_t kindle_kpw5_fb_wait_submission(kindle_kpw5_bsp *bsp, uint32_t marker);
int32_t kindle_kpw5_fb_wait_complete(kindle_kpw5_bsp *bsp, uint32_t marker);
/* Wait until any update finishes (`MXCFB_WAIT_FOR_ANY_UPDATE_COMPLETE_MTK`).
 * Stores up to 64 finished markers and returns their count, 0 after 2 s without
 * one, or a negative errno. Other processes' markers are reported too. May be
 * called while another thread submits updates. */
int32_t kindle_kpw5_fb_wait_any(kindle_kpw5_bsp *bsp, uint32_t *out_markers, uint32_t capacity);
int32_t kindle_kpw5_panel_info_get(kindle_kpw5_bsp *bsp, kindle_kpw5_panel_info *out);

/* Poll touch and power-key evdev streams non-blockingly. */
void kindle_kpw5_input_poll(kindle_kpw5_bsp *bsp, kindle_kpw5_input_state *out);

/* Frontlight intensity (0..24) and warmth / amber level (0..24). */
int32_t kindle_kpw5_frontlight_get(int32_t *out_intensity, int32_t *out_warmth);
int32_t kindle_kpw5_frontlight_set_intensity(int32_t intensity);
int32_t kindle_kpw5_frontlight_set_warmth(int32_t warmth);

/* Battery and hall lid state from sysfs (`bd71827_bat`, `eink_hall`). */
int32_t kindle_kpw5_power_get(kindle_kpw5_power_info *out);

#ifdef __cplusplus
}
#endif

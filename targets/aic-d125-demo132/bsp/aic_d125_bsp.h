/* SPDX-License-Identifier: MIT */
/* Standalone board support header for ArtInChip D125CxR-DEMO-V1.0 (demo132-nor).
 * No dependency on PocketJS headers; usable from any Luban-Lite RT-Thread app. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AIC_D125_DEMO132_BOARD_NAME     "D125CxR-DEMO-V1.0 (demo132-nor)"
#define AIC_D125_DEMO132_PANEL_DRIVER   "panel-ek79007ad"
#define AIC_D125_DEMO132_PANEL_WIDTH    1024u
#define AIC_D125_DEMO132_PANEL_HEIGHT   600u
#define AIC_D125_DEMO132_PANEL_EN_GPIO  "PE.16"
#define AIC_D125_DEMO132_TOUCH_DEVICE   "gt911"
#define AIC_D125_DEMO132_TOUCH_I2C_BUS  "i2c0"
#define AIC_D125_DEMO132_TOUCH_RST_GPIO "PA.10"
#define AIC_D125_DEMO132_TOUCH_INT_GPIO "PA.11"
#define AIC_D125_DEMO132_TOUCH_POINTS   5u

typedef struct {
  const char *board_name;
  const char *panel_driver;
  uint32_t panel_width;
  uint32_t panel_height;
  const char *touch_device;
  uint32_t touch_points;
} aic_d125_demo132_info_t;

/* Configure board-level logging filter and report board readiness. */
void aic_d125_demo132_bsp_init(void);

/* Fill `out` with static board hardware descriptors. */
void aic_d125_demo132_get_info(aic_d125_demo132_info_t *out);

#ifdef __cplusplus
}
#endif

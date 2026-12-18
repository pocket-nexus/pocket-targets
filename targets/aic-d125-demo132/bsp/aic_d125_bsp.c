/* SPDX-License-Identifier: MIT */
/* Standalone board support unit for ArtInChip D125CxR-DEMO-V1.0 (demo132-nor). */
#include "aic_d125_bsp.h"

#include <rtthread.h>
#ifdef RT_USING_ULOG
#include <ulog.h>
#endif

void aic_d125_demo132_bsp_init(void) {
#ifdef ULOG_USING_FILTER
  ulog_global_filter_lvl_set(ULOG_OUTPUT_LVL);
#endif
}

void aic_d125_demo132_get_info(aic_d125_demo132_info_t *out) {
  if (out == RT_NULL)
    return;
  out->board_name = AIC_D125_DEMO132_BOARD_NAME;
  out->panel_driver = AIC_D125_DEMO132_PANEL_DRIVER;
  out->panel_width = AIC_D125_DEMO132_PANEL_WIDTH;
  out->panel_height = AIC_D125_DEMO132_PANEL_HEIGHT;
  out->touch_device = AIC_D125_DEMO132_TOUCH_DEVICE;
  out->touch_points = AIC_D125_DEMO132_TOUCH_POINTS;
}

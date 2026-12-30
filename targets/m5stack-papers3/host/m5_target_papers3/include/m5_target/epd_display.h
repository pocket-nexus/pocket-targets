/* SPDX-License-Identifier: MIT */
#pragma once

#include "m5_papers3/bsp.h"
#include "pocket_drivers.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct m5_papers3_epd_display m5_papers3_epd_display_t;

typedef struct {
  uint32_t width;
  uint32_t height;
} m5_papers3_epd_display_config_t;

m5_papers3_epd_display_t *
m5_papers3_epd_display_create(const m5_papers3_epd_display_config_t *config);
void m5_papers3_epd_display_destroy(m5_papers3_epd_display_t *display);

const pocket_display_output_v1 *m5_papers3_epd_display_vtable(void);
size_t m5_papers3_epd_display_buffer_bytes(const m5_papers3_epd_display_t *d);

#ifdef __cplusplus
}
#endif

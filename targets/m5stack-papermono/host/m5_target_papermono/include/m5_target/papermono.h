/* SPDX-License-Identifier: MIT */
/* The Paper Mono's e-paper panel as a PocketJS display. */
#pragma once

#include <stddef.h>

#include "m5_papermono/bsp.h"
#include "pocket_drivers.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A strip of 32 rows in Gray8Class. */
#define M5_TARGET_PAPERMONO_STRIP_BYTES                                                            \
  ((size_t)M5_PAPERMONO_WIDTH * M5_PAPERMONO_EPD_SIDE * 2u)

/* After m5_papermono_init. Frames go to the panel's task strip by strip; call
 * m5_papermono_epd_commit after each. The context is not used. */
const pocket_display_output_v1 *m5_target_papermono_display(void);

#ifdef __cplusplus
}
#endif

/* SPDX-License-Identifier: MIT */
#pragma once
#include "pocket/aic.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Accessors for composed native modules on ArtInChip D125CxR-DEMO-V1.0. */
pocket_runtime *aic_d125_demo132_runtime(void);
pocket_aic_display *aic_d125_demo132_display(void);
pocket_aic_ge2d *aic_d125_demo132_ge2d(void);
pocket_aic_guest *aic_d125_demo132_guest(void);

/* Register an additional PocketJS input source during `init` (before boot). */
bool aic_d125_demo132_register_input(const pocket_input_source_v1 *vtable, void *context);

#ifdef __cplusplus
}
#endif

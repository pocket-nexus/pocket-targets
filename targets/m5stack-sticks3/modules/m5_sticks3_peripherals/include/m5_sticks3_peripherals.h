/* SPDX-License-Identifier: MIT */
#pragma once

#include "m5_pocket/bridge.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void m5_sticks3_peripherals_init(void);
void m5_sticks3_peripherals_before_frame(void *context);
void m5_sticks3_peripherals_after_frame(void *context, int32_t status);
void m5_sticks3_peripherals_on_request(void *context,
                                       const m5_pocket_request *request);

#ifdef __cplusplus
}
#endif

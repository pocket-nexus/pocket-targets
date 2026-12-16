/* SPDX-License-Identifier: MIT */
#pragma once

#include "m5_pocket/bridge.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void m5_atoms3_peripherals_init(void);
uint32_t m5_atoms3_peripherals_buttons(void *context);
void m5_atoms3_peripherals_before_frame(void *context);
void m5_atoms3_peripherals_on_request(void *context,
                                      const m5_pocket_request *request);

#ifdef __cplusplus
}
#endif

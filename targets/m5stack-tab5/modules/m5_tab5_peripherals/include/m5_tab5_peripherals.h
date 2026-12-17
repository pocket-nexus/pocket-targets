/* SPDX-License-Identifier: MIT */
#pragma once

#include "pocket_app/bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

void m5_tab5_peripherals_init(void);
void m5_tab5_peripherals_before_frame(void *context);
void m5_tab5_peripherals_on_request(void *context,
                                    const pocket_app_request *request);

#ifdef __cplusplus
}
#endif

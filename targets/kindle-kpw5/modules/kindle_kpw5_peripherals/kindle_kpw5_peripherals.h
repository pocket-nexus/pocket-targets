/* SPDX-License-Identifier: MIT */
/* Composable Kindle Paperwhite 5 peripheral & telemetry bridge module. */
#pragma once

#include "pocket_kindle/app.h"
#include "pocket_kindle/bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

void kindle_kpw5_peripherals_init(void);
void kindle_kpw5_peripherals_before_frame(void *context);
void kindle_kpw5_peripherals_on_request(void *context, const pocket_app_request *request);

#ifdef __cplusplus
}
#endif

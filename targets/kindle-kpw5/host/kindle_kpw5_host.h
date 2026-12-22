/* SPDX-License-Identifier: MIT */
/* Board host handle accessors for composed Kindle Paperwhite 5 native modules. */
#pragma once

#include "kindle_kpw5_bsp.h"
#include "pocket_kindle/app.h"

#ifdef __cplusplus
extern "C" {
#endif

pocket_app *kindle_kpw5_host_app(void);
kindle_kpw5_bsp *kindle_kpw5_host_bsp(void);
pocket_runtime *kindle_kpw5_host_runtime(void);
pocket_kindle_display *kindle_kpw5_host_display(void);
const kindle_kpw5_input_state *kindle_kpw5_host_input(void);

#ifdef __cplusplus
}
#endif

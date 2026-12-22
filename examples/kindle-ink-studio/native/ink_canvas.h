/* SPDX-License-Identifier: MIT */
/* Native 512x512 E-Ink pixel canvas module for Ink Atelier (Kindle KPW5). */
#pragma once

#include <stdint.h>

#include "pocket_kindle/app.h"
#include "pocket_kindle/bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

void ink_canvas_init(void);
void ink_canvas_on_app_start(pocket_app *app);
void ink_canvas_before_frame(void *context);
int32_t ink_canvas_before_present(void *context, pocket_runtime *runtime);
void ink_canvas_on_request(void *context, const pocket_app_request *request);

#ifdef __cplusplus
}
#endif

/* SPDX-License-Identifier: MIT */
/* Device data bridge between a Kindle Linux board host and its PocketJS app.
 * Mirrors kits/esp-idf/components/pocket_app/include/pocket_app/bridge.h so
 * JS apps using `@pocketjs/targets/bridge` (`connectDevice`) work identically. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct JSContext;

#define POCKET_BRIDGE_NAME_MAX 31u
#define POCKET_APP_REQUEST_ARGS_MAX 8u
#define POCKET_KINDLE_TEXTURES_MAX 16u

typedef enum {
  POCKET_BRIDGE_VALUE_NUMBER = 1,
  POCKET_BRIDGE_VALUE_TEXT = 2,
  POCKET_BRIDGE_VALUE_ARRAY = 3,
} pocket_bridge_value_kind;

typedef struct {
  size_t struct_size;
  const char *name;
  size_t name_length;
  uint32_t kind;
  double number;
  const char *text;
  size_t text_length;
  const float *array;
  size_t array_length;
} pocket_bridge_value;

typedef struct pocket_app_request {
  size_t struct_size;
  const char *text;
  size_t text_length;
  const char *name;
  size_t name_length;
  size_t argc;
  double args[POCKET_APP_REQUEST_ARGS_MAX];
} pocket_app_request;

typedef void (*pocket_app_request_fn)(void *context, const pocket_app_request *request);

int32_t pocket_bridge_set_number(const char *name, double value);
int32_t pocket_bridge_set_bool(const char *name, bool value);
int32_t pocket_bridge_set_text(const char *name, const char *text);
int32_t pocket_bridge_set_array(const char *name, const float *values, size_t count);
int32_t pocket_bridge_post_event(const char *name, double value);

bool pocket_bridge_next_value(pocket_bridge_value *out);
bool pocket_bridge_next_event(pocket_bridge_value *out);

void pocket_bridge_set_request_handler(pocket_app_request_fn handler, void *context);
int32_t pocket_bridge_dispatch_request(const char *text, size_t length);

/* Install `globalThis.pocketDevice` on the QuickJS context. */
int32_t pocket_kindle_bridge_install_js(struct JSContext *ctx);
/* Queue a texture name -> handle binding for the next `pocketDevice.textures()` call. */
int32_t pocket_kindle_bridge_bind_texture(const char *name, int32_t handle);

#ifdef __cplusplus
}
#endif

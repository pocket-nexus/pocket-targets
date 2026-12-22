/* SPDX-License-Identifier: MIT */
/* Thread-safe device bridge, QuickJS `globalThis.pocketDevice` namespace,
 * dynamic RGBA texture helpers, and built-in E-Ink / system request dispatch. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pocket_kindle/app.h"
#include "pocket_kindle/bridge.h"
#include "pocket_spec.h"
#include "quickjs.h"

#define BRIDGE_MAX_SLOTS 64u
#define BRIDGE_MAX_EVENTS 64u
#define BRIDGE_TEXT_MAX 4096u
#define BRIDGE_ARRAY_MAX 256u

typedef struct {
  char name[POCKET_BRIDGE_NAME_MAX + 1u];
  uint32_t kind;
  bool dirty;
  double number;
  char *text;
  size_t text_length;
  size_t text_capacity;
  float *array;
  size_t array_length;
  size_t array_capacity;
} bridge_slot;

typedef struct {
  char name[POCKET_BRIDGE_NAME_MAX + 1u];
  double value;
} bridge_event;

typedef struct {
  char *name;
  int32_t handle;
} texture_binding;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static bridge_slot g_slots[BRIDGE_MAX_SLOTS];
static size_t g_slot_count;
static size_t g_next_slot;
static bridge_event g_events[BRIDGE_MAX_EVENTS];
static size_t g_event_head;
static size_t g_event_count;
static pocket_app_request_fn g_request_handler;
static void *g_request_context;
static texture_binding g_textures[POCKET_KINDLE_TEXTURES_MAX];

/* Consumer-side scratch buffers (used on main app thread). */
static char g_taken_name[POCKET_BRIDGE_NAME_MAX + 1u];
static char *g_taken_text;
static size_t g_taken_text_cap;
static float *g_taken_array;
static size_t g_taken_array_cap;

static bool valid_name(const char *name) {
  if (name == NULL || name[0] == '\0') {
    return false;
  }
  return strnlen(name, POCKET_BRIDGE_NAME_MAX + 1u) <= POCKET_BRIDGE_NAME_MAX;
}

static bridge_slot *slot_for(const char *name) {
  for (size_t i = 0u; i < g_slot_count; ++i) {
    if (strcmp(g_slots[i].name, name) == 0) {
      return &g_slots[i];
    }
  }
  if (g_slot_count == BRIDGE_MAX_SLOTS) {
    return NULL;
  }
  bridge_slot *slot = &g_slots[g_slot_count++];
  memset(slot, 0, sizeof(*slot));
  strcpy(slot->name, name);
  return slot;
}

static bool reserve_buf(void **storage, size_t *cap, size_t bytes) {
  if (bytes <= *cap) {
    return true;
  }
  void *grown = realloc(*storage, bytes);
  if (grown == NULL) {
    return false;
  }
  *storage = grown;
  *cap = bytes;
  return true;
}

int32_t pocket_bridge_set_number(const char *name, double value) {
  if (!valid_name(name)) {
    return POCKET_STATUS_INVALID;
  }
  pthread_mutex_lock(&g_lock);
  bridge_slot *slot = slot_for(name);
  if (slot != NULL) {
    if (slot->kind != POCKET_BRIDGE_VALUE_NUMBER || slot->number != value) {
      slot->dirty = true;
    }
    slot->kind = POCKET_BRIDGE_VALUE_NUMBER;
    slot->number = value;
  }
  pthread_mutex_unlock(&g_lock);
  return slot != NULL ? POCKET_STATUS_OK : POCKET_STATUS_FAILED;
}

int32_t pocket_bridge_set_bool(const char *name, bool value) {
  return pocket_bridge_set_number(name, value ? 1.0 : 0.0);
}

int32_t pocket_bridge_set_text(const char *name, const char *text) {
  if (!valid_name(name) || text == NULL) {
    return POCKET_STATUS_INVALID;
  }
  size_t length = strnlen(text, BRIDGE_TEXT_MAX);
  while (length > 0u && length == BRIDGE_TEXT_MAX &&
         (((unsigned char)text[length]) & 0xC0u) == 0x80u) {
    --length;
  }
  int32_t status = POCKET_STATUS_OK;
  pthread_mutex_lock(&g_lock);
  bridge_slot *slot = slot_for(name);
  if (slot == NULL || !reserve_buf((void **)&slot->text, &slot->text_capacity, length + 1u)) {
    status = POCKET_STATUS_FAILED;
  } else {
    if (slot->kind != POCKET_BRIDGE_VALUE_TEXT || slot->text_length != length ||
        memcmp(slot->text, text, length) != 0) {
      slot->dirty = true;
    }
    slot->kind = POCKET_BRIDGE_VALUE_TEXT;
    memcpy(slot->text, text, length);
    slot->text[length] = '\0';
    slot->text_length = length;
  }
  pthread_mutex_unlock(&g_lock);
  return status;
}

int32_t pocket_bridge_set_array(const char *name, const float *values, size_t count) {
  if (!valid_name(name) || (count > 0u && values == NULL)) {
    return POCKET_STATUS_INVALID;
  }
  if (count > BRIDGE_ARRAY_MAX) {
    count = BRIDGE_ARRAY_MAX;
  }
  int32_t status = POCKET_STATUS_OK;
  pthread_mutex_lock(&g_lock);
  bridge_slot *slot = slot_for(name);
  size_t bytes = (count > 0u ? count : 1u) * sizeof(float);
  if (slot == NULL || !reserve_buf((void **)&slot->array, &slot->array_capacity, bytes)) {
    status = POCKET_STATUS_FAILED;
  } else {
    slot->dirty = true;
    slot->kind = POCKET_BRIDGE_VALUE_ARRAY;
    if (count > 0u) {
      memcpy(slot->array, values, count * sizeof(float));
    }
    slot->array_length = count;
  }
  pthread_mutex_unlock(&g_lock);
  return status;
}

int32_t pocket_bridge_post_event(const char *name, double value) {
  if (!valid_name(name)) {
    return POCKET_STATUS_INVALID;
  }
  int32_t status = POCKET_STATUS_OK;
  pthread_mutex_lock(&g_lock);
  if (g_event_count == BRIDGE_MAX_EVENTS) {
    status = POCKET_STATUS_FAILED;
  } else {
    bridge_event *ev = &g_events[(g_event_head + g_event_count) % BRIDGE_MAX_EVENTS];
    strcpy(ev->name, name);
    ev->value = value;
    ++g_event_count;
  }
  pthread_mutex_unlock(&g_lock);
  return status;
}

static void fill_name(pocket_bridge_value *out, const char *name) {
  strcpy(g_taken_name, name);
  out->name = g_taken_name;
  out->name_length = strlen(g_taken_name);
}

bool pocket_bridge_next_value(pocket_bridge_value *out) {
  if (out == NULL || out->struct_size < sizeof(*out)) {
    return false;
  }
  bool found = false;
  pthread_mutex_lock(&g_lock);
  for (size_t scanned = 0u; scanned < g_slot_count && !found; ++scanned) {
    bridge_slot *slot = &g_slots[g_next_slot];
    g_next_slot = (g_next_slot + 1u) % g_slot_count;
    if (!slot->dirty) {
      continue;
    }
    if (slot->kind == POCKET_BRIDGE_VALUE_TEXT &&
        !reserve_buf((void **)&g_taken_text, &g_taken_text_cap, slot->text_length + 1u)) {
      continue;
    }
    if (slot->kind == POCKET_BRIDGE_VALUE_ARRAY &&
        !reserve_buf((void **)&g_taken_array, &g_taken_array_cap,
                     (slot->array_length > 0u ? slot->array_length : 1u) * sizeof(float))) {
      continue;
    }
    slot->dirty = false;
    found = true;
    *out = (pocket_bridge_value){.struct_size = sizeof(*out), .kind = slot->kind};
    fill_name(out, slot->name);
    if (slot->kind == POCKET_BRIDGE_VALUE_TEXT) {
      memcpy(g_taken_text, slot->text, slot->text_length + 1u);
      out->text = g_taken_text;
      out->text_length = slot->text_length;
    } else if (slot->kind == POCKET_BRIDGE_VALUE_ARRAY) {
      if (slot->array_length > 0u) {
        memcpy(g_taken_array, slot->array, slot->array_length * sizeof(float));
      }
      out->array = g_taken_array;
      out->array_length = slot->array_length;
    } else {
      out->number = slot->number;
    }
  }
  pthread_mutex_unlock(&g_lock);
  return found;
}

bool pocket_bridge_next_event(pocket_bridge_value *out) {
  if (out == NULL || out->struct_size < sizeof(*out)) {
    return false;
  }
  bool found = false;
  pthread_mutex_lock(&g_lock);
  if (g_event_count > 0u) {
    const bridge_event *ev = &g_events[g_event_head];
    *out = (pocket_bridge_value){
        .struct_size = sizeof(*out),
        .kind = POCKET_BRIDGE_VALUE_NUMBER,
        .number = ev->value,
    };
    fill_name(out, ev->name);
    g_event_head = (g_event_head + 1u) % BRIDGE_MAX_EVENTS;
    --g_event_count;
    found = true;
  }
  pthread_mutex_unlock(&g_lock);
  return found;
}

void pocket_bridge_set_request_handler(pocket_app_request_fn handler, void *context) {
  pthread_mutex_lock(&g_lock);
  g_request_handler = handler;
  g_request_context = context;
  pthread_mutex_unlock(&g_lock);
}

static bool is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

int32_t pocket_bridge_dispatch_request(const char *text, size_t length) {
  if (text == NULL || length == 0u) {
    return POCKET_STATUS_INVALID;
  }
  pthread_mutex_lock(&g_lock);
  pocket_app_request_fn handler = g_request_handler;
  void *context = g_request_context;
  pthread_mutex_unlock(&g_lock);
  if (handler == NULL) {
    return POCKET_STATUS_FAILED;
  }
  pocket_app_request req;
  memset(&req, 0, sizeof(req));
  req.struct_size = sizeof(req);
  req.text = text;
  req.text_length = length;

  size_t at = 0u;
  while (at < length && is_ws(text[at])) {
    ++at;
  }
  req.name = text + at;
  while (at < length && !is_ws(text[at])) {
    ++at;
  }
  req.name_length = (size_t)((text + at) - req.name);

  char word[32];
  while (at < length && req.argc < POCKET_APP_REQUEST_ARGS_MAX) {
    while (at < length && is_ws(text[at])) {
      ++at;
    }
    size_t start = at;
    while (at < length && !is_ws(text[at])) {
      ++at;
    }
    size_t sz = at - start;
    if (sz == 0u || sz >= sizeof(word)) {
      continue;
    }
    memcpy(word, text + start, sz);
    word[sz] = '\0';
    char *end = NULL;
    double val = strtod(word, &end);
    if (end == word + sz) {
      req.args[req.argc++] = val;
    }
  }
  handler(context, &req);
  return POCKET_STATUS_OK;
}

int32_t pocket_kindle_bridge_bind_texture(const char *name, int32_t handle) {
  if (name == NULL || name[0] == '\0') {
    return POCKET_STATUS_INVALID;
  }
  pthread_mutex_lock(&g_lock);
  int slot = -1;
  for (size_t i = 0u; i < POCKET_KINDLE_TEXTURES_MAX; ++i) {
    if (g_textures[i].name != NULL && strcmp(g_textures[i].name, name) == 0) {
      slot = (int)i;
      break;
    }
    if (g_textures[i].name == NULL && slot < 0) {
      slot = (int)i;
    }
  }
  if (slot < 0) {
    pthread_mutex_unlock(&g_lock);
    return POCKET_STATUS_FAILED;
  }
  if (g_textures[slot].name == NULL) {
    g_textures[slot].name = strdup(name);
    if (g_textures[slot].name == NULL) {
      pthread_mutex_unlock(&g_lock);
      return POCKET_STATUS_FAILED;
    }
  }
  g_textures[slot].handle = handle;
  pthread_mutex_unlock(&g_lock);
  return POCKET_STATUS_OK;
}

static JSValue call_value(JSContext *ctx, JSValueConst cb, const pocket_bridge_value *value) {
  JSValue argv[2];
  argv[0] = JS_NewStringLen(ctx, value->name, value->name_length);
  if (value->kind == POCKET_BRIDGE_VALUE_TEXT) {
    argv[1] = JS_NewStringLen(ctx, value->text, value->text_length);
  } else if (value->kind == POCKET_BRIDGE_VALUE_ARRAY) {
    argv[1] = JS_NewArray(ctx);
    for (size_t i = 0u; i < value->array_length && !JS_IsException(argv[1]); ++i) {
      if (JS_SetPropertyUint32(ctx, argv[1], (uint32_t)i, JS_NewFloat64(ctx, value->array[i])) <
          0) {
        JS_FreeValue(ctx, argv[1]);
        argv[1] = JS_EXCEPTION;
      }
    }
  } else {
    argv[1] = JS_NewFloat64(ctx, value->number);
  }
  JSValue result = JS_EXCEPTION;
  if (!JS_IsException(argv[0]) && !JS_IsException(argv[1])) {
    result = JS_Call(ctx, cb, JS_UNDEFINED, 2, argv);
  }
  JS_FreeValue(ctx, argv[0]);
  JS_FreeValue(ctx, argv[1]);
  return result;
}

static JSValue js_device_sync(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
  (void)this_val;
  JSValueConst fn_num = argc > 0 ? argv[0] : JS_UNDEFINED;
  JSValueConst fn_txt = argc > 1 ? argv[1] : JS_UNDEFINED;
  JSValueConst fn_arr = argc > 2 ? argv[2] : JS_UNDEFINED;
  JSValueConst fn_ev = argc > 3 ? argv[3] : JS_UNDEFINED;
  int32_t calls = 0;
  pocket_bridge_value val = {.struct_size = sizeof(val)};
  while (pocket_bridge_next_value(&val)) {
    JSValueConst cb = val.kind == POCKET_BRIDGE_VALUE_TEXT    ? fn_txt
                      : val.kind == POCKET_BRIDGE_VALUE_ARRAY ? fn_arr
                                                              : fn_num;
    if (!JS_IsFunction(ctx, cb)) {
      continue;
    }
    JSValue res = call_value(ctx, cb, &val);
    if (JS_IsException(res)) {
      return res;
    }
    JS_FreeValue(ctx, res);
    ++calls;
  }
  while (pocket_bridge_next_event(&val)) {
    if (!JS_IsFunction(ctx, fn_ev)) {
      continue;
    }
    JSValue res = call_value(ctx, fn_ev, &val);
    if (JS_IsException(res)) {
      return res;
    }
    JS_FreeValue(ctx, res);
    ++calls;
  }
  return JS_NewInt32(ctx, calls);
}

static JSValue js_device_request(JSContext *ctx, JSValueConst this_val, int argc,
                                 JSValueConst *argv) {
  (void)this_val;
  if (argc < 1 || !JS_IsString(argv[0])) {
    return JS_ThrowTypeError(ctx, "pocketDevice.request expects a string");
  }
  size_t length = 0u;
  const char *text = JS_ToCStringLen(ctx, &length, argv[0]);
  if (text == NULL) {
    return JS_EXCEPTION;
  }
  int32_t st = pocket_bridge_dispatch_request(text, length);
  JS_FreeCString(ctx, text);
  return JS_NewBool(ctx, st == POCKET_STATUS_OK);
}

static JSValue js_device_textures(JSContext *ctx, JSValueConst this_val, int argc,
                                  JSValueConst *argv) {
  (void)this_val;
  if (argc < 1 || !JS_IsFunction(ctx, argv[0])) {
    return JS_ThrowTypeError(ctx, "pocketDevice.textures expects a function");
  }
  int32_t calls = 0;
  for (size_t i = 0u; i < POCKET_KINDLE_TEXTURES_MAX; ++i) {
    char *name = NULL;
    int32_t handle = -1;
    pthread_mutex_lock(&g_lock);
    if (g_textures[i].name != NULL) {
      name = g_textures[i].name;
      handle = g_textures[i].handle;
      g_textures[i].name = NULL;
    }
    pthread_mutex_unlock(&g_lock);
    if (name == NULL) {
      continue;
    }
    JSValue args[2] = {JS_NewString(ctx, name), JS_NewInt32(ctx, handle)};
    free(name);
    JSValue res = JS_IsException(args[0]) ? JS_EXCEPTION
                                          : JS_Call(ctx, argv[0], JS_UNDEFINED, 2, args);
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    if (JS_IsException(res)) {
      return res;
    }
    JS_FreeValue(ctx, res);
    ++calls;
  }
  return JS_NewInt32(ctx, calls);
}

int32_t pocket_kindle_bridge_install_js(JSContext *ctx) {
  if (ctx == NULL) {
    return POCKET_STATUS_INVALID;
  }
  JSValue ns = JS_NewObject(ctx);
  if (JS_IsException(ns)) {
    return POCKET_STATUS_FAILED;
  }
  bool failed =
      JS_SetPropertyStr(ctx, ns, "sync", JS_NewCFunction(ctx, js_device_sync, "sync", 4)) < 0 ||
      JS_SetPropertyStr(ctx, ns, "request",
                        JS_NewCFunction(ctx, js_device_request, "request", 1)) < 0 ||
      JS_SetPropertyStr(ctx, ns, "textures",
                        JS_NewCFunction(ctx, js_device_textures, "textures", 1)) < 0 ||
      JS_SetPropertyStr(ctx, ns, "mode", JS_NewString(ctx, "js")) < 0;
  if (failed) {
    JS_FreeValue(ctx, ns);
    return POCKET_STATUS_FAILED;
  }
  JSValue global = JS_GetGlobalObject(ctx);
  int set = JS_SetPropertyStr(ctx, global, "pocketDevice", ns);
  JS_FreeValue(ctx, global);
  return set < 0 ? POCKET_STATUS_FAILED : POCKET_STATUS_OK;
}

int32_t pocket_kindle_upload_texture_rgba(pocket_runtime *runtime, const char *name,
                                          const uint8_t *rgba, uint32_t width, uint32_t height) {
  if (runtime == NULL || name == NULL || rgba == NULL || width == 0u || height == 0u) {
    return -1;
  }
  size_t len = (size_t)width * (size_t)height * 4u;
  pocket_op_arg args[4] = {
      {.struct_size = sizeof(pocket_op_arg),
       .tag = POCKET_ARG_BYTES,
       .bytes = rgba,
       .byte_length = len},
      {.struct_size = sizeof(pocket_op_arg), .tag = POCKET_ARG_INTEGER, .integer = (int64_t)width},
      {.struct_size = sizeof(pocket_op_arg),
       .tag = POCKET_ARG_INTEGER,
       .integer = (int64_t)height},
      {.struct_size = sizeof(pocket_op_arg),
       .tag = POCKET_ARG_INTEGER,
       .integer = (int64_t)POCKET_TEX_FORMAT_RGBA8},
  };
  pocket_result result = {.struct_size = sizeof(result)};
  if (pocket_runtime_op(runtime, POCKET_OP_uploadTexture, args, sizeof(args), &result) !=
      POCKET_STATUS_OK) {
    return -1;
  }
  int32_t handle = (int32_t)result.integer;
  if (handle >= 0) {
    (void)pocket_kindle_bridge_bind_texture(name, handle);
  }
  return handle;
}

int32_t pocket_kindle_update_texture_rgba(pocket_runtime *runtime, int32_t handle, uint32_t x,
                                          uint32_t y, uint32_t width, uint32_t height,
                                          const uint8_t *rgba) {
  if (runtime == NULL || handle < 0 || rgba == NULL || width == 0u || height == 0u) {
    return POCKET_STATUS_INVALID;
  }
  return pocket_runtime_update_texture(runtime, handle, x, y, width, height, rgba,
                                       (size_t)width * (size_t)height * 4u);
}

static bool req_name_eq(const pocket_app_request *req, const char *s) {
  size_t len = strlen(s);
  return req->name_length == len && memcmp(req->name, s, len) == 0;
}

static const char *req_second_word(const pocket_app_request *req, size_t *out_len) {
  const char *p = req->name + req->name_length;
  const char *end = req->text + req->text_length;
  while (p < end && is_ws(*p)) {
    ++p;
  }
  const char *start = p;
  while (p < end && !is_ws(*p)) {
    ++p;
  }
  *out_len = (size_t)(p - start);
  return start;
}

static bool word_eq(const char *w, size_t len, const char *s) {
  return len == strlen(s) && memcmp(w, s, len) == 0;
}

bool pocket_kindle_handle_builtin_request(pocket_app *app, const pocket_app_request *request) {
  if (app == NULL || request == NULL) {
    return false;
  }
  if (req_name_eq(request, "sys.exit")) {
    app->exit_requested = true;
    return true;
  }
  if (app->display == NULL) {
    return false;
  }
  if (req_name_eq(request, "eink.mode")) {
    size_t len = 0u;
    const char *arg = req_second_word(request, &len);
    if (word_eq(arg, len, "auto")) {
      pocket_kindle_display_set_mode(app->display, POCKET_EINK_WAVEFORM_AUTO);
    } else if (word_eq(arg, len, "a2")) {
      pocket_kindle_display_set_mode(app->display, POCKET_EINK_WAVEFORM_A2);
    } else if (word_eq(arg, len, "du")) {
      pocket_kindle_display_set_mode(app->display, POCKET_EINK_WAVEFORM_DU);
    } else if (word_eq(arg, len, "glr16") || word_eq(arg, len, "regal")) {
      pocket_kindle_display_set_mode(app->display, POCKET_EINK_WAVEFORM_GLR16);
    } else if (word_eq(arg, len, "gc16")) {
      pocket_kindle_display_set_mode(app->display, POCKET_EINK_WAVEFORM_GC16);
    }
    return true;
  }
  if (req_name_eq(request, "eink.dither")) {
    size_t len = 0u;
    const char *arg = req_second_word(request, &len);
    if (word_eq(arg, len, "none")) {
      pocket_kindle_display_set_dither(app->display, POCKET_EINK_DITHER_NONE);
    } else if (word_eq(arg, len, "bayer") || word_eq(arg, len, "bayer4")) {
      pocket_kindle_display_set_dither(app->display, POCKET_EINK_DITHER_BAYER4);
    } else if (word_eq(arg, len, "atkinson")) {
      pocket_kindle_display_set_dither(app->display, POCKET_EINK_DITHER_ATKINSON);
    }
    return true;
  }
  if (req_name_eq(request, "eink.invert")) {
    bool inv = request->argc > 0u ? (request->args[0] != 0.0) : false;
    pocket_kindle_display_set_inverted(app->display, inv);
    return true;
  }
  if (req_name_eq(request, "eink.refresh")) {
    size_t len = 0u;
    const char *arg = req_second_word(request, &len);
    if (word_eq(arg, len, "fast")) {
      pocket_kindle_display_request_refresh(app->display, POCKET_EINK_WAVEFORM_DU, false);
    } else if (word_eq(arg, len, "partial") || word_eq(arg, len, "regal")) {
      pocket_kindle_display_request_refresh(app->display, POCKET_EINK_WAVEFORM_GLR16, false);
    } else {
      pocket_kindle_display_request_refresh(app->display, POCKET_EINK_WAVEFORM_GC16, true);
    }
    return true;
  }
  if (req_name_eq(request, "eink.swipe")) {
    size_t len = 0u;
    const char *arg = req_second_word(request, &len);
    if (word_eq(arg, len, "left")) {
      pocket_kindle_display_request_swipe(app->display, POCKET_EINK_SWIPE_LEFT);
    } else if (word_eq(arg, len, "right")) {
      pocket_kindle_display_request_swipe(app->display, POCKET_EINK_SWIPE_RIGHT);
    } else if (word_eq(arg, len, "up")) {
      pocket_kindle_display_request_swipe(app->display, POCKET_EINK_SWIPE_UP);
    } else if (word_eq(arg, len, "down")) {
      pocket_kindle_display_request_swipe(app->display, POCKET_EINK_SWIPE_DOWN);
    }
    return true;
  }
  if (req_name_eq(request, "eink.screenshot")) {
    size_t len = 0u;
    const char *arg = req_second_word(request, &len);
    char path[256];
    if (len > 0u && len < sizeof(path)) {
      memcpy(path, arg, len);
      path[len] = '\0';
    } else {
      strcpy(path, "/tmp/pocket_kindle.pgm");
    }
    (void)pocket_kindle_display_save_pgm(app->display, path);
    return true;
  }
  return false;
}

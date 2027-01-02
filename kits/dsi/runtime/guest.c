/* The QuickJS guest over PocketJS's engine/guest-quickjs binding. Promise rejections nobody handled
 * are reported when the guest runs, and the console goes to stderr, which harnesses read. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "guest.h"
#include "pocket_guest_quickjs.h"
#include "quickjs.h"

typedef struct rejection_node {
  JSValue promise;
  JSValue reason;
  struct rejection_node *next;
} rejection_node;

struct pocket_dsi_guest {
  JSRuntime *runtime;
  JSContext *context;
  pocket_guest_quickjs *binding;
  rejection_node *rejections;
  bool rejection_tracking_failed;
  size_t heap_limit;
};

static void on_promise_rejection(JSContext *ctx, JSValueConst promise, JSValueConst reason,
                                 JS_BOOL handled, void *opaque) {
  pocket_dsi_guest *guest = (pocket_dsi_guest *)opaque;
  rejection_node **slot = &guest->rejections;
  while (*slot != NULL && JS_VALUE_GET_PTR((*slot)->promise) != JS_VALUE_GET_PTR(promise)) {
    slot = &(*slot)->next;
  }
  if (handled) {
    if (*slot != NULL) {
      rejection_node *entry = *slot;
      *slot = entry->next;
      JS_FreeValue(ctx, entry->promise);
      JS_FreeValue(ctx, entry->reason);
      free(entry);
    }
    return;
  }
  if (*slot != NULL) {
    return;
  }
  rejection_node *entry = (rejection_node *)calloc(1u, sizeof(*entry));
  if (entry == NULL) {
    guest->rejection_tracking_failed = true;
    return;
  }
  entry->promise = JS_DupValue(ctx, promise);
  entry->reason = JS_DupValue(ctx, reason);
  *slot = entry;
}

static int32_t report_rejections(pocket_dsi_guest *guest) {
  bool failed = guest->rejection_tracking_failed;
  guest->rejection_tracking_failed = false;
  while (guest->rejections != NULL) {
    rejection_node *entry = guest->rejections;
    guest->rejections = entry->next;
    failed = true;
    const char *text = JS_ToCString(guest->context, entry->reason);
    fprintf(stderr, "[PocketJS] unhandled Promise rejection: %s\n", text != NULL ? text : "<value>");
    if (text != NULL) {
      JS_FreeCString(guest->context, text);
    } else {
      JS_FreeValue(guest->context, JS_GetException(guest->context));
    }
    JS_FreeValue(guest->context, entry->reason);
    JS_FreeValue(guest->context, entry->promise);
    free(entry);
  }
  return failed ? POCKET_STATUS_FAILED : POCKET_STATUS_OK;
}

static void on_console_log(void *context, pocket_qjs_log_level level, const uint8_t *message,
                           size_t length) {
  (void)context;
  const char *tag = level >= POCKET_QJS_ERROR  ? "ERR"
                    : level == POCKET_QJS_WARN ? "WRN"
                                               : "LOG";
  fprintf(stderr, "[JS %s] %.*s\n", tag, (int)length, (const char *)message);
}

static int32_t guest_initialize(void *opaque, pocket_runtime *runtime, const pocket_guest_environment *env) {
  pocket_dsi_guest *guest = (pocket_dsi_guest *)opaque;
  return pocket_guest_quickjs_vtable()->initialize(guest->binding, runtime, env);
}

static int32_t guest_evaluate(void *opaque, pocket_runtime *runtime, const uint8_t *code, size_t size) {
  pocket_dsi_guest *guest = (pocket_dsi_guest *)opaque;
  JS_UpdateStackTop(guest->runtime);
  int32_t st = pocket_guest_quickjs_vtable()->evaluate(guest->binding, runtime, code, size);
  return st == POCKET_STATUS_OK ? report_rejections(guest) : st;
}

static int32_t guest_evaluate_bytecode(void *opaque, pocket_runtime *runtime, const uint8_t *code, size_t size) {
  pocket_dsi_guest *guest = (pocket_dsi_guest *)opaque;
  JS_UpdateStackTop(guest->runtime);
  int32_t st = pocket_guest_quickjs_vtable()->evaluate_bytecode(guest->binding, runtime, code, size);
  return st == POCKET_STATUS_OK ? report_rejections(guest) : st;
}

static int32_t guest_frame(void *opaque, const pocket_guest_frame *input) {
  pocket_dsi_guest *guest = (pocket_dsi_guest *)opaque;
  JS_UpdateStackTop(guest->runtime);
  int32_t st = pocket_guest_quickjs_vtable()->frame(guest->binding, input);
  return st == POCKET_STATUS_OK ? report_rejections(guest) : st;
}

static int32_t guest_collect(void *opaque) {
  pocket_dsi_guest *guest = (pocket_dsi_guest *)opaque;
  int32_t st = pocket_guest_quickjs_vtable()->collect(guest->binding);
  return st == POCKET_STATUS_OK ? report_rejections(guest) : st;
}

static void guest_shutdown(void *opaque) {
  pocket_dsi_guest *guest = (pocket_dsi_guest *)opaque;
  pocket_guest_quickjs_vtable()->shutdown(guest->binding);
}

static const pocket_guest_v1 GUEST_VTABLE = {
  .struct_size = sizeof(pocket_guest_v1),
  .evaluate = guest_evaluate,
  .frame = guest_frame,
  .collect = guest_collect,
  .shutdown = guest_shutdown,
  .initialize = guest_initialize,
  .evaluate_bytecode = guest_evaluate_bytecode,
};

const pocket_guest_v1 *pocket_dsi_guest_vtable(void) { return &GUEST_VTABLE; }

pocket_dsi_guest *pocket_dsi_guest_create(size_t heap_limit, size_t stack_limit) {
  pocket_dsi_guest *guest = (pocket_dsi_guest *)calloc(1u, sizeof(*guest));
  if (guest == NULL) return NULL;
  guest->heap_limit = heap_limit;
  guest->runtime = JS_NewRuntime();
  if (guest->runtime == NULL) {
    pocket_dsi_guest_destroy(guest);
    return NULL;
  }
  JS_SetMemoryLimit(guest->runtime, heap_limit);
  JS_SetMaxStackSize(guest->runtime, stack_limit);
  JS_SetHostPromiseRejectionTracker(guest->runtime, on_promise_rejection, guest);
  guest->context = JS_NewContext(guest->runtime);
  if (guest->context == NULL) {
    pocket_dsi_guest_destroy(guest);
    return NULL;
  }
  guest->binding = pocket_guest_quickjs_attach(guest->context, POCKET_QJS_CANONICAL);
  if (guest->binding == NULL) {
    pocket_dsi_guest_destroy(guest);
    return NULL;
  }
  (void)pocket_guest_quickjs_set_log_hook(guest->binding, on_console_log, guest);
  return guest;
}

void pocket_dsi_guest_destroy(pocket_dsi_guest *guest) {
  if (guest == NULL) return;
  if (guest->binding != NULL) pocket_guest_quickjs_destroy(guest->binding);
  while (guest->rejections != NULL) {
    rejection_node *entry = guest->rejections;
    guest->rejections = entry->next;
    JS_FreeValue(guest->context, entry->promise);
    JS_FreeValue(guest->context, entry->reason);
    free(entry);
  }
  if (guest->context != NULL) JS_FreeContext(guest->context);
  if (guest->runtime != NULL) JS_FreeRuntime(guest->runtime);
  free(guest);
}

JSContext *pocket_dsi_guest_context(pocket_dsi_guest *guest) {
  return guest != NULL ? guest->context : NULL;
}

const char *pocket_dsi_guest_error(const pocket_dsi_guest *guest) {
  return guest != NULL && guest->binding != NULL ? pocket_guest_quickjs_error(guest->binding) : "invalid guest";
}

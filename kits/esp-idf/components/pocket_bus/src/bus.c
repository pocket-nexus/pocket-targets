/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* globalThis.pocketBus. The application's task only copies bytes into a queue
 * and out of another; one task carries out the transactions, so each port has
 * its own in order and a slow chip never holds up a frame. */
#include "pocket_bus.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "pocket/guest_idf.h"
#include "sdkconfig.h"
#include "wires.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "pocket_bus";

#define WAITING_MAX 32
#define TASK_STACK 4096

typedef struct {
  int32_t id;
  uint32_t guest; /* the start of the application it belongs to */
  int port;
  int status;
  uint8_t op;
  uint8_t *out; /* from malloc */
  size_t out_length;
  size_t length;
  uint8_t payload[];
} transaction;

static QueueHandle_t requests, completions;
static const char *ports_json = "[]";
/* Used by the application's task only. */
static uint32_t guest_count;
static int32_t next_id;
static int waiting;

static void release(transaction *t) {
  free(t->out);
  free(t);
}

static void bus_task(void *arg) {
  (void)arg;
  for (;;) {
    transaction *t;
    if (xQueueReceive(requests, &t, portMAX_DELAY) != pdTRUE)
      continue;
    t->status =
        wires_run(t->port, t->op, t->payload, t->length, &t->out, &t->out_length);
    /* Never waits: no more than WAITING_MAX transactions exist. */
    xQueueSend(completions, &t, portMAX_DELAY);
  }
}

void pocket_bus_init(void) {
  ports_json = wires_init(CONFIG_POCKET_BUS_PORTS);
  requests = xQueueCreate(WAITING_MAX, sizeof(transaction *));
  completions = xQueueCreate(WAITING_MAX, sizeof(transaction *));
  if (!requests || !completions ||
      xTaskCreate(bus_task, "pocket_bus", TASK_STACK, NULL,
                  CONFIG_POCKET_BUS_TASK_PRIORITY, NULL) != pdPASS) {
    ESP_LOGE(TAG, "no memory");
    ports_json = "[]";
    return;
  }
  ESP_LOGI(TAG, "ports %s", CONFIG_POCKET_BUS_PORTS);
}

static JSValue bus_now(JSContext *js, JSValueConst self, int argc,
                       JSValueConst *argv) {
  (void)self;
  (void)argc;
  (void)argv;
  return JS_NewFloat64(js, (double)esp_timer_get_time() / 1000.0);
}

static JSValue bus_submit(JSContext *js, JSValueConst self, int argc,
                          JSValueConst *argv) {
  (void)self;
  int32_t op = 0;
  size_t length = 0;
  if (argc < 3 || JS_ToInt32(js, &op, argv[1]))
    return JS_ThrowTypeError(js, "pocketBus.submit(port, op, payload)");
  const uint8_t *payload = JS_GetUint8Array(js, &length, argv[2]);
  if (!payload)
    return JS_EXCEPTION;
  const char *name = JS_ToCString(js, argv[0]);
  if (!name)
    return JS_EXCEPTION;
  const int port = wires_port(name);
  JS_FreeCString(js, name);
  if (port < 0)
    return JS_NewInt32(js, BUS_UNSUPPORTED);
  if (op < BUS_OP_I2C || op > BUS_OP_TONE || length > BUS_DATA_MAX + 16U)
    return JS_NewInt32(js, BUS_INVALID);
  if (waiting >= WAITING_MAX)
    return JS_NewInt32(js, BUS_BUSY);
  /* Internal memory: an interrupt reads pixels from here while the flash and
   * the PSRAM may be busy. */
  transaction *t = heap_caps_calloc(1, sizeof(*t) + length,
                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!t)
    return JS_NewInt32(js, BUS_BUSY);
  next_id = next_id == INT32_MAX ? 1 : next_id + 1;
  t->id = next_id;
  t->guest = guest_count;
  t->port = port;
  t->op = (uint8_t)op;
  t->length = length;
  memcpy(t->payload, payload, length);
  if (xQueueSend(requests, &t, 0) != pdTRUE) {
    release(t);
    return JS_NewInt32(js, BUS_BUSY);
  }
  waiting++;
  return JS_NewInt32(js, t->id);
}

static JSValue bus_take(JSContext *js, JSValueConst self, int argc,
                        JSValueConst *argv) {
  (void)self;
  (void)argc;
  (void)argv;
  transaction *t;
  while (xQueueReceive(completions, &t, 0) == pdTRUE) {
    waiting--;
    if (t->guest != guest_count) {
      release(t);
      continue;
    }
    JSValue done = JS_NewObject(js);
    JS_SetPropertyStr(js, done, "id", JS_NewInt32(js, t->id));
    JS_SetPropertyStr(js, done, "status", JS_NewInt32(js, t->status));
    JS_SetPropertyStr(js, done, "data",
                      JS_NewUint8ArrayCopy(js, t->out, t->out_length));
    release(t);
    return done;
  }
  return JS_UNDEFINED;
}

void pocket_bus_on_guest_ready(void *context, struct JSContext *js) {
  (void)context;
  if (!completions)
    return;
  guest_count++;
  JSValue bus = JS_NewObject(js);
  JS_SetPropertyStr(js, bus, "ports", JS_NewString(js, ports_json));
  JS_SetPropertyStr(js, bus, "now", JS_NewCFunction(js, bus_now, "now", 0));
  JS_SetPropertyStr(js, bus, "submit",
                    JS_NewCFunction(js, bus_submit, "submit", 3));
  JS_SetPropertyStr(js, bus, "take", JS_NewCFunction(js, bus_take, "take", 0));
  JSValue global = JS_GetGlobalObject(js);
  JS_SetPropertyStr(js, global, "pocketBus", bus);
  JS_FreeValue(js, global);
}

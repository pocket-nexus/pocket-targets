/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Provider of the `websocket` driver interface: one client connection with
 * esp_websocket_client, text messages only.
 *
 *   worker    one task owns the client: open, send, close and teardown run
 *             there in call order, so the app task never waits on the network
 *   send      copied into the worker's queue (CONFIG_POCKET_NET_WS_SEND_QUEUE);
 *             held while connecting, dropped while closed or when full
 *   receive   parts and continuation frames are joined; a text message goes
 *             into the inbox (inbox.h) until the app acks it; binary
 *             messages are dropped
 *   latency   TCP_NODELAY on the connection: a controller's small messages
 *             leave at once instead of waiting for the previous ACK (Nagle)
 *   wss:      server certificates checked against the ESP-IDF CA bundle
 */
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "http_parser.h"
#include "inbox.h"
#include "lwip/sockets.h"
#include "net_internal.h"
#include "pocket_drivers_gen.h"
#include "sdkconfig.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "pocket_net_ws";

#define WORKER_STACK 4096
#define SEND_TIMEOUT_MS 1000
#define CLOSE_TIMEOUT_MS 1500
#define URL_MAX 512
#define CLOSE_ABNORMAL 1006
#define CLOSE_NORMAL 1000
/* Queue slots only the client task's events (connected, server close,
 * finished: at most three per connection) and open/close may take, so a
 * full send queue cannot lose them. */
#define RESERVED_SLOTS 8

enum { STATUS_CLOSED = 0, STATUS_CONNECTING = 1, STATUS_OPEN = 2, STATUS_CLOSING = 3 };

typedef enum {
  CMD_OPEN,      /* text: URL */
  CMD_SEND,      /* text: message */
  CMD_CLOSE,     /* code */
  CMD_CONNECTED, /* from the client task; generation */
  CMD_FINISHED,  /* from the client task; generation */
} cmd_kind;

typedef struct {
  cmd_kind kind;
  int32_t code;
  uint32_t generation;
  char *text;
  size_t length;
} cmd_t;

static QueueHandle_t s_commands;
static SemaphoreHandle_t s_lock; /* inbox, counters, receive buffer */
static pocket_inbox s_inbox;
static char *s_publication;
static char *s_part;          /* the message being joined */
static size_t s_part_length;
static bool s_part_dropping;  /* the message being joined is dropped */
static uint32_t s_received, s_sent, s_dropped;
static uint32_t s_published_received = UINT32_MAX, s_published_sent = UINT32_MAX,
                s_published_dropped = UINT32_MAX;
static volatile uint32_t s_generation; /* the current client's */

/* Worker-task state. */
static esp_websocket_client_handle_t s_client;
static esp_transport_handle_t s_transport_base, s_transport_ws;
static int32_t s_status = STATUS_CLOSED;
static int32_t s_close_code = CLOSE_ABNORMAL;
static cmd_t *s_held; /* sends made while connecting */
static size_t s_held_count;

static void *alloc_prefer_psram(size_t size) {
  return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT);
}

static void count_drop(void) {
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_dropped++;
  xSemaphoreGive(s_lock);
}

static void set_status(int32_t status) {
  s_status = status;
  pocket_drv_websocket_set_status(status);
}

static bool post(cmd_kind kind, int32_t code, const char *text, size_t length) {
  if (kind == CMD_SEND && uxQueueSpacesAvailable(s_commands) <= RESERVED_SLOTS)
    return false;
  cmd_t cmd = {.kind = kind, .code = code, .generation = s_generation};
  if (text) {
    cmd.text = alloc_prefer_psram(length + 1);
    if (!cmd.text)
      return false;
    memcpy(cmd.text, text, length);
    cmd.text[length] = 0;
    cmd.length = length;
  }
  if (xQueueSend(s_commands, &cmd, 0) != pdTRUE) {
    free(cmd.text);
    return false;
  }
  return true;
}

/* ------------------------------ methods --------------------------------- */
/* On the app's request dispatcher: they only queue work for the worker. */

void pocket_drv_websocket_open(const char *url, size_t url_length) {
  if (!s_commands || !url_length || url_length >= URL_MAX)
    return;
  if (!post(CMD_OPEN, 0, url, url_length))
    ESP_LOGW(TAG, "open dropped: queue full");
}

void pocket_drv_websocket_send(const char *data, size_t data_length) {
  if (!s_commands || !post(CMD_SEND, 0, data, data_length))
    count_drop();
}

void pocket_drv_websocket_close(int32_t code) {
  if (s_commands && !post(CMD_CLOSE, code, NULL, 0))
    ESP_LOGW(TAG, "close dropped: queue full");
}

void pocket_drv_websocket_ack(uint32_t seq) {
  if (!s_lock)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  pocket_inbox_ack(&s_inbox, seq);
  xSemaphoreGive(s_lock);
}

/* ------------------------- client task events ---------------------------- */

static void receive(const esp_websocket_event_data_t *data) {
  /* op_code is the frame's: 1 text, 2 binary, 0 continuation; others are
   * control frames the client answers itself. */
  const uint8_t op = data->op_code;
  if (op > 2)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (data->payload_offset == 0 && op != 0) { /* a new message */
    s_part_length = 0;
    s_part_dropping = op != 1;
  }
  const size_t max = pocket_inbox_message_max(&s_inbox);
  if (!s_part_dropping && data->data_len > 0) {
    if (s_part_length + (size_t)data->data_len > max) {
      s_part_dropping = true;
    } else {
      memcpy(s_part + s_part_length, data->data_ptr, (size_t)data->data_len);
      s_part_length += (size_t)data->data_len;
    }
  }
  const bool frame_done = data->payload_offset + data->data_len >= data->payload_len;
  if (frame_done && data->fin) {
    if (s_part_dropping) {
      s_dropped++;
    } else if (pocket_inbox_push(&s_inbox, s_part, s_part_length) == POCKET_INBOX_OK) {
      s_received++;
    } else {
      s_dropped++;
    }
    s_part_length = 0;
    s_part_dropping = false;
  }
  xSemaphoreGive(s_lock);
}

static void on_client_event(void *argument, esp_event_base_t base, int32_t id, void *event_data) {
  (void)base;
  const uint32_t generation = (uint32_t)(uintptr_t)argument;
  if (generation != s_generation)
    return; /* a replaced client winding down */
  const esp_websocket_event_data_t *data = event_data;
  switch (id) {
  case WEBSOCKET_EVENT_CONNECTED:
    (void)post(CMD_CONNECTED, 0, NULL, 0);
    break;
  case WEBSOCKET_EVENT_DATA:
    receive(data);
    break;
  case WEBSOCKET_EVENT_CLOSED:
    if (data && data->close_status_code)
      (void)post(CMD_CLOSE, -data->close_status_code, NULL, 0); /* negative: the server's code */
    break;
  case WEBSOCKET_EVENT_FINISH:
    (void)post(CMD_FINISHED, 0, NULL, 0);
    break;
  default:
    break;
  }
}

/* ------------------------------- worker ---------------------------------- */

static void release_held(void) {
  for (size_t i = 0; i < s_held_count; i++)
    free(s_held[i].text);
  if (s_held_count) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_dropped += s_held_count;
    xSemaphoreGive(s_lock);
  }
  s_held_count = 0;
}

static void teardown(void) {
  if (!s_client)
    return;
  esp_websocket_client_destroy(s_client); /* stops the client task first */
  s_client = NULL;
  if (s_transport_ws)
    esp_transport_destroy(s_transport_ws);
  if (s_transport_base)
    esp_transport_destroy(s_transport_base);
  s_transport_ws = s_transport_base = NULL;
}

static void finish(int32_t code) {
  teardown();
  release_held();
  s_close_code = code;
  pocket_drv_websocket_set_closeCode(code);
  if (s_status != STATUS_CLOSED) {
    set_status(STATUS_CLOSED);
    pocket_drv_websocket_emit_closed(code);
  }
}

/* The path and query of `url`, "/" when it has none. */
static char *url_path(const char *url, bool *secure) {
  struct http_parser_url parsed;
  http_parser_url_init(&parsed);
  if (http_parser_parse_url(url, strlen(url), 0, &parsed) != 0 || !(parsed.field_set & (1 << UF_SCHEMA)) ||
      !(parsed.field_set & (1 << UF_HOST)))
    return NULL;
  const char *schema = url + parsed.field_data[UF_SCHEMA].off;
  const size_t schema_length = parsed.field_data[UF_SCHEMA].len;
  if (schema_length == 3 && strncasecmp(schema, "wss", 3) == 0)
    *secure = true;
  else if (schema_length == 2 && strncasecmp(schema, "ws", 2) == 0)
    *secure = false;
  else
    return NULL;
  size_t start = strlen(url), end = start;
  if (parsed.field_set & (1 << UF_PATH)) {
    start = parsed.field_data[UF_PATH].off;
    end = start + parsed.field_data[UF_PATH].len;
  }
  if (parsed.field_set & (1 << UF_QUERY)) {
    if (!(parsed.field_set & (1 << UF_PATH)))
      start = parsed.field_data[UF_QUERY].off - 1; /* the '?' */
    end = parsed.field_data[UF_QUERY].off + parsed.field_data[UF_QUERY].len;
  }
  const bool has_path = end > start;
  char *path = malloc(has_path ? end - start + 1 : 2);
  if (!path)
    return NULL;
  if (has_path) {
    memcpy(path, url + start, end - start);
    path[end - start] = 0;
    if (path[0] == '?') { /* "?q" -> "/?q" */
      char *with_slash = malloc(end - start + 2);
      if (with_slash) {
        with_slash[0] = '/';
        memcpy(with_slash + 1, path, end - start + 1);
      }
      free(path);
      path = with_slash;
    }
  } else {
    strcpy(path, "/");
  }
  return path;
}

/* Our own transports, so that the socket is reachable for TCP_NODELAY. */
static bool create_transports(bool secure, const char *path) {
  s_transport_base = secure ? esp_transport_ssl_init() : esp_transport_tcp_init();
  if (!s_transport_base)
    return false;
  esp_transport_set_default_port(s_transport_base, secure ? 443 : 80);
  if (secure)
    esp_transport_ssl_crt_bundle_attach(s_transport_base, esp_crt_bundle_attach);
  s_transport_ws = esp_transport_ws_init(s_transport_base);
  if (!s_transport_ws)
    return false;
  esp_transport_set_default_port(s_transport_ws, secure ? 443 : 80);
  const esp_transport_ws_config_t config = {
      .ws_path = path,
      .propagate_control_frames = true, /* the client answers pings from these */
  };
  return esp_transport_ws_set_config(s_transport_ws, &config) == ESP_OK;
}

static void do_open(const char *url) {
  s_generation++; /* events of the client being replaced are ignored */
  teardown();
  release_held();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_part_length = 0;
  s_part_dropping = false;
  xSemaphoreGive(s_lock);

  bool secure = false;
  char *path = url_path(url, &secure);
  if (!path) {
    ESP_LOGW(TAG, "not a ws: or wss: URL: %s", url);
    set_status(STATUS_CONNECTING); /* so that finish() reports the failure */
    finish(CLOSE_ABNORMAL);
    return;
  }
  set_status(STATUS_CONNECTING);
  const esp_websocket_client_config_t config = {
      .uri = url,
      .disable_auto_reconnect = true, /* the application decides */
      .task_stack = CONFIG_POCKET_NET_WS_TASK_STACK,
      .task_prio = 5,
      .buffer_size = CONFIG_POCKET_NET_WS_BUFFER,
      .network_timeout_ms = 5000,
      .ping_interval_sec = 10,
      .pingpong_timeout_sec = 20,
      .ext_transport = NULL,
  };
  esp_websocket_client_config_t with_transport = config;
  if (create_transports(secure, path)) {
    with_transport.ext_transport = s_transport_ws;
    s_client = esp_websocket_client_init(&with_transport);
  }
  free(path);
  if (!s_client ||
      esp_websocket_register_events(s_client, WEBSOCKET_EVENT_ANY, on_client_event,
                                    (void *)(uintptr_t)s_generation) != ESP_OK ||
      esp_websocket_client_start(s_client) != ESP_OK) {
    ESP_LOGE(TAG, "cannot start a client for %s", url);
    finish(CLOSE_ABNORMAL);
  }
}

static void do_send(cmd_t *cmd) {
  if (s_status == STATUS_CONNECTING) {
    if (s_held_count < CONFIG_POCKET_NET_WS_SEND_QUEUE) {
      s_held[s_held_count++] = *cmd;
      cmd->text = NULL; /* now held */
    } else {
      count_drop();
    }
    return;
  }
  if (s_status != STATUS_OPEN || !s_client) {
    count_drop();
    return;
  }
  const int sent = esp_websocket_client_send_text(s_client, cmd->text, (int)cmd->length,
                                                  pdMS_TO_TICKS(SEND_TIMEOUT_MS));
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (sent >= 0 && (size_t)sent >= cmd->length)
    s_sent++;
  else
    s_dropped++;
  xSemaphoreGive(s_lock);
}

static void on_connected(void) {
  if (s_transport_ws) {
    const int sock = esp_transport_get_socket(s_transport_ws);
    const int one = 1;
    if (sock >= 0 && setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one)) != 0)
      ESP_LOGW(TAG, "TCP_NODELAY not set");
  }
  set_status(STATUS_OPEN);
  pocket_drv_websocket_emit_opened();
  const size_t held = s_held_count;
  s_held_count = 0;
  for (size_t i = 0; i < held; i++) {
    do_send(&s_held[i]);
    free(s_held[i].text);
  }
}

static void do_close(int32_t code) {
  if (!s_client || s_status == STATUS_CLOSED)
    return;
  if (code != CLOSE_NORMAL && (code < 3000 || code > 4999))
    code = CLOSE_NORMAL;
  if (s_status == STATUS_OPEN) {
    set_status(STATUS_CLOSING);
    (void)esp_websocket_client_close_with_code(s_client, code, NULL, 0, pdMS_TO_TICKS(CLOSE_TIMEOUT_MS));
  }
  s_generation++; /* ignore the FINISH of this client: closed here */
  finish(code);
}

static void worker(void *argument) {
  (void)argument;
  int32_t server_code = 0;
  for (;;) {
    cmd_t cmd;
    if (xQueueReceive(s_commands, &cmd, portMAX_DELAY) != pdTRUE)
      continue;
    const bool current = cmd.generation == s_generation;
    switch (cmd.kind) {
    case CMD_OPEN:
      server_code = 0;
      do_open(cmd.text);
      break;
    case CMD_SEND:
      do_send(&cmd);
      break;
    case CMD_CLOSE:
      if (cmd.code < 0) { /* the server's close code, ahead of FINISH */
        if (current)
          server_code = -cmd.code;
      } else {
        do_close(cmd.code);
      }
      break;
    case CMD_CONNECTED:
      if (current && s_status == STATUS_CONNECTING)
        on_connected();
      break;
    case CMD_FINISHED:
      if (current)
        finish(server_code ? server_code : CLOSE_ABNORMAL);
      server_code = 0;
      break;
    }
    free(cmd.text);
  }
}

/* --------------------------------- frame --------------------------------- */

void pocket_net_websocket_before_frame(void) {
  if (!s_lock)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  bool publish = s_inbox.dirty;
  if (publish)
    (void)pocket_inbox_format(&s_inbox, s_publication, s_inbox.text_max + 1);
  const uint32_t received = s_received, sent = s_sent, dropped = s_dropped;
  xSemaphoreGive(s_lock);
  /* An empty inbox publishes nothing: the app ignores what it acked. */
  if (publish && s_publication[0])
    pocket_drv_websocket_set_inbox(s_publication);
  if (received != s_published_received)
    pocket_drv_websocket_set_received(s_published_received = received);
  if (sent != s_published_sent)
    pocket_drv_websocket_set_sent(s_published_sent = sent);
  if (dropped != s_published_dropped)
    pocket_drv_websocket_set_dropped(s_published_dropped = dropped);
}

/* --------------------------------- init ---------------------------------- */

void pocket_net_websocket_init(void) {
  s_lock = xSemaphoreCreateMutex();
  s_commands = xQueueCreate(CONFIG_POCKET_NET_WS_SEND_QUEUE + RESERVED_SLOTS, sizeof(cmd_t));
  s_held = calloc(CONFIG_POCKET_NET_WS_SEND_QUEUE, sizeof(cmd_t));
  const size_t text_max = CONFIG_POCKET_BRIDGE_TEXT_MAX;
  bool ok = s_lock && s_commands && s_held &&
            pocket_inbox_init(&s_inbox, CONFIG_POCKET_NET_WS_INBOX_MESSAGES, text_max);
  if (ok) {
    s_publication = alloc_prefer_psram(text_max + 1);
    s_part = alloc_prefer_psram(pocket_inbox_message_max(&s_inbox) + 1);
    ok = s_publication && s_part;
  }
  if (ok)
    ok = xTaskCreate(worker, "pocket_ws", WORKER_STACK, NULL, 4, NULL) == pdPASS;
  if (!ok) {
    ESP_LOGE(TAG, "no memory");
    if (s_commands)
      vQueueDelete(s_commands);
    s_commands = NULL;
    if (s_lock)
      vSemaphoreDelete(s_lock);
    s_lock = NULL;
    return;
  }
  set_status(STATUS_CLOSED);
  pocket_drv_websocket_set_closeCode(CLOSE_ABNORMAL);
  pocket_drv_websocket_set_inbox("");
  ESP_LOGI(TAG, "ready: messages up to %u bytes", (unsigned)pocket_inbox_message_max(&s_inbox));
}

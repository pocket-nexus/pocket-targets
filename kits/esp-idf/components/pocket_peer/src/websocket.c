/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Provider of the `peer` driver interface: one connection to
 * CONFIG_POCKET_PEER_URL with esp_websocket_client, text messages only.
 *
 *   open      with the first address of a network interface; the client opens
 *             it again RECONNECT_MS after it closed or failed, for as long as
 *             the device runs
 *   send      copied into a queue (CONFIG_POCKET_PEER_SEND_QUEUE) that one
 *             task writes to the socket, so the app task never waits on the
 *             network; dropped while the link is not open or the queue is full
 *   receive   parts and continuation frames are joined; a text message goes
 *             into the inbox (inbox.h) until the app acks it; binary
 *             messages are dropped
 *   latency   TCP_NODELAY on the connection: a controller's small messages
 *             leave at once instead of waiting for the previous ACK (Nagle)
 *   wss:      server certificates checked against the ESP-IDF CA bundle
 */
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "inbox.h"
#include "lwip/sockets.h"
#include "pocket_drivers_gen.h"
#include "pocket_peer.h"
#include "sdkconfig.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "pocket_peer";

#define SENDER_STACK 4096
#define SEND_TIMEOUT_MS 1000
#define NETWORK_TIMEOUT_MS 5000
#define RECONNECT_MS 2000
#define RECEIVE_BUFFER 1024 /* a longer message arrives in parts */
#define CLOSE_ABNORMAL 1006

enum { STATUS_NO_NETWORK = 0, STATUS_CONNECTING = 1, STATUS_OPEN = 2 };

typedef struct {
  uint32_t connection; /* the one it was sent on; a later one does not get it */
  size_t length;
  char *text;
} message_t;

static esp_websocket_client_handle_t s_client;
static esp_transport_handle_t s_transport;
static QueueHandle_t s_sends;
static _Atomic int32_t s_status = STATUS_NO_NETWORK;
static _Atomic uint32_t s_connection; /* counts the opened connections */
static _Atomic uint32_t s_received, s_sent, s_dropped;

static SemaphoreHandle_t s_lock; /* the inbox */
static pocket_inbox s_inbox;

/* The client task's: the message being joined. */
static char *s_part;
static size_t s_part_length, s_part_max;
static bool s_part_dropping;

/* The app task's. */
static char *s_publication;
static uint32_t s_published_received, s_published_sent, s_published_dropped;

static void *alloc_prefer_psram(size_t size) {
  return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT);
}

static void set_status(int32_t status) {
  s_status = status;
  pocket_drv_peer_set_status(status);
}

/* ------------------------------ methods --------------------------------- */
/* On the app's request dispatcher. */

void pocket_drv_peer_send(const char *data, size_t data_length) {
  message_t message = {.connection = s_connection, .length = data_length};
  if (s_status == STATUS_OPEN)
    message.text = alloc_prefer_psram(data_length + 1);
  if (message.text) {
    memcpy(message.text, data, data_length);
    message.text[data_length] = 0;
    if (xQueueSend(s_sends, &message, 0) == pdTRUE)
      return;
    free(message.text);
  }
  s_dropped++;
}

void pocket_drv_peer_ack(uint32_t seq) {
  if (!s_client)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  pocket_inbox_ack(&s_inbox, seq);
  xSemaphoreGive(s_lock);
}

static void sender(void *argument) {
  (void)argument;
  for (;;) {
    message_t message;
    if (xQueueReceive(s_sends, &message, portMAX_DELAY) != pdTRUE)
      continue;
    int sent = -1;
    if (s_status == STATUS_OPEN && message.connection == s_connection)
      sent = esp_websocket_client_send_text(s_client, message.text, (int)message.length,
                                            pdMS_TO_TICKS(SEND_TIMEOUT_MS));
    if (sent == (int)message.length)
      s_sent++;
    else
      s_dropped++;
    free(message.text);
  }
}

/* ------------------------- client task events ---------------------------- */

static void receive(const esp_websocket_event_data_t *data) {
  /* op_code is the frame's: 1 text, 2 binary, 0 continuation; others are
   * control frames the client answers itself. */
  const uint8_t op = data->op_code;
  if (op > 2)
    return;
  if (data->payload_offset == 0 && op != 0) { /* a new message */
    s_part_length = 0;
    s_part_dropping = op != 1;
  }
  if (!s_part_dropping && data->data_len > 0) {
    if (s_part_length + (size_t)data->data_len > s_part_max) {
      s_part_dropping = true;
    } else {
      memcpy(s_part + s_part_length, data->data_ptr, (size_t)data->data_len);
      s_part_length += (size_t)data->data_len;
    }
  }
  if (!data->fin || data->payload_offset + data->data_len < data->payload_len)
    return;
  bool kept = false;
  if (!s_part_dropping) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    kept = pocket_inbox_push(&s_inbox, s_part, s_part_length) == POCKET_INBOX_OK;
    xSemaphoreGive(s_lock);
  }
  if (kept)
    s_received++;
  else
    s_dropped++;
}

static void opened(void) {
  const int sock = esp_transport_get_socket(s_transport);
  const int one = 1;
  if (sock < 0 || setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one)) != 0)
    ESP_LOGW(TAG, "TCP_NODELAY not set");
  s_part_length = 0;
  s_part_dropping = false;
  s_connection++;
  set_status(STATUS_OPEN);
  pocket_drv_peer_emit_opened();
}

static void lost(int32_t code) {
  if (s_status != STATUS_OPEN)
    return; /* an attempt that failed; the client tries again */
  set_status(STATUS_CONNECTING);
  pocket_drv_peer_emit_closed(code);
}

static void on_client_event(void *argument, esp_event_base_t base, int32_t id, void *event_data) {
  (void)argument;
  (void)base;
  const esp_websocket_event_data_t *data = event_data;
  switch (id) {
  case WEBSOCKET_EVENT_CONNECTED:
    opened();
    break;
  case WEBSOCKET_EVENT_DATA:
    receive(data);
    break;
  case WEBSOCKET_EVENT_CLOSED:
    lost(data && data->close_status_code ? data->close_status_code : CLOSE_ABNORMAL);
    break;
  case WEBSOCKET_EVENT_DISCONNECTED:
    lost(CLOSE_ABNORMAL);
    break;
  default:
    break;
  }
}

/* --------------------------------- frame --------------------------------- */

void pocket_peer_before_frame(void *context) {
  (void)context;
  if (!s_client)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const bool publish = s_inbox.dirty;
  if (publish)
    (void)pocket_inbox_format(&s_inbox, s_publication, s_inbox.text_max + 1);
  xSemaphoreGive(s_lock);
  if (publish)
    pocket_drv_peer_set_inbox(s_publication);
  const uint32_t received = s_received, sent = s_sent, dropped = s_dropped;
  if (received != s_published_received)
    pocket_drv_peer_set_received(s_published_received = received);
  if (sent != s_published_sent)
    pocket_drv_peer_set_sent(s_published_sent = sent);
  if (dropped != s_published_dropped)
    pocket_drv_peer_set_dropped(s_published_dropped = dropped);
}

/* --------------------------------- init ---------------------------------- */

static void start(void) {
  int32_t expected = STATUS_NO_NETWORK;
  if (!atomic_compare_exchange_strong(&s_status, &expected, STATUS_CONNECTING))
    return; /* started by an earlier address */
  pocket_drv_peer_set_status(STATUS_CONNECTING);
  const esp_err_t err = esp_websocket_client_start(s_client);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "the client did not start: %s", esp_err_to_name(err));
    set_status(STATUS_NO_NETWORK); /* the next address tries again */
  }
}

static void on_ip_event(void *argument, esp_event_base_t base, int32_t id, void *data) {
  (void)argument;
  (void)base;
  (void)data;
  if (id == IP_EVENT_STA_GOT_IP || id == IP_EVENT_ETH_GOT_IP || id == IP_EVENT_PPP_GOT_IP)
    start();
}

/* Transports of this component, so that the socket is reachable for
 * TCP_NODELAY. They live as long as the device runs. */
static bool create_transport(const char *url) {
  const bool secure = strncmp(url, "wss://", 6) == 0;
  if (!secure && strncmp(url, "ws://", 5) != 0)
    return false;
  const char *path = strchr(url + (secure ? 6 : 5), '/');
  esp_transport_handle_t base = secure ? esp_transport_ssl_init() : esp_transport_tcp_init();
  if (!base)
    return false;
  if (secure)
    esp_transport_ssl_crt_bundle_attach(base, esp_crt_bundle_attach);
  s_transport = esp_transport_ws_init(base);
  if (!s_transport)
    return false;
  esp_transport_set_default_port(s_transport, secure ? 443 : 80);
  const esp_transport_ws_config_t config = {
      .ws_path = path ? path : "/",
      .propagate_control_frames = true, /* the client answers pings from these */
  };
  return esp_transport_ws_set_config(s_transport, &config) == ESP_OK;
}

static esp_err_t create(void) {
  const size_t text_max = CONFIG_POCKET_BRIDGE_TEXT_MAX;
  s_lock = xSemaphoreCreateMutex();
  s_sends = xQueueCreate(CONFIG_POCKET_PEER_SEND_QUEUE, sizeof(message_t));
  if (!s_lock || !s_sends || !pocket_inbox_init(&s_inbox, CONFIG_POCKET_PEER_INBOX_MESSAGES, text_max))
    return ESP_ERR_NO_MEM;
  s_part_max = pocket_inbox_message_max(&s_inbox);
  s_part = alloc_prefer_psram(s_part_max);
  s_publication = alloc_prefer_psram(text_max + 1);
  if (!s_part || !s_publication)
    return ESP_ERR_NO_MEM;
  if (!create_transport(CONFIG_POCKET_PEER_URL))
    return ESP_ERR_INVALID_ARG;
  esp_err_t err = esp_netif_init();
  if (err == ESP_OK) {
    err = esp_event_loop_create_default();
    if (err == ESP_ERR_INVALID_STATE)
      err = ESP_OK; /* another module created it */
  }
  if (err != ESP_OK)
    return err;
  const esp_websocket_client_config_t config = {
      .uri = CONFIG_POCKET_PEER_URL,
      .enable_close_reconnect = true,
      .reconnect_timeout_ms = RECONNECT_MS,
      .network_timeout_ms = NETWORK_TIMEOUT_MS,
      .task_name = "pocket_peer",
      .task_stack = CONFIG_POCKET_PEER_TASK_STACK,
      .task_prio = 5,
      .buffer_size = RECEIVE_BUFFER,
      .ping_interval_sec = 10,
      .pingpong_timeout_sec = 20,
      .ext_transport = s_transport,
  };
  esp_websocket_client_handle_t client = esp_websocket_client_init(&config);
  if (!client)
    return ESP_ERR_NO_MEM;
  err = esp_websocket_register_events(client, WEBSOCKET_EVENT_ANY, on_client_event, NULL);
  if (err == ESP_OK && xTaskCreate(sender, "pocket_peer_tx", SENDER_STACK, NULL, 4, NULL) != pdPASS)
    err = ESP_ERR_NO_MEM;
  if (err != ESP_OK)
    return err;
  s_client = client;
  return esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_ip_event, NULL);
}

void pocket_peer_init(void) {
  pocket_drv_peer_set_status(STATUS_NO_NETWORK);
  pocket_drv_peer_set_inbox("");
  const esp_err_t err = create();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "no peer link: %s", esp_err_to_name(err));
    return;
  }
  ESP_LOGI(TAG, "messages of up to %u bytes", (unsigned)s_part_max);
  /* The program may have brought an interface up before the modules started. */
  esp_netif_ip_info_t ip;
  esp_netif_t *netif = esp_netif_get_default_netif();
  if (netif && esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr)
    start();
}

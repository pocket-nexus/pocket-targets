/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Provider of the `wifi` driver interface: one station interface.
 *
 *   boot      joins the network stored in NVS (namespace "pocket_wifi"), or
 *             CONFIG_POCKET_WIFI_SSID / _PASSWORD; status 0 without one
 *   connect   setSsid(ssid) then connect(persist, password)
 *   retries   after every failed attempt and every lost link while a network
 *             is wanted, 1 s doubling to 16 s
 *   rssi      every 2 s while connected
 *   power     modem sleep off unless CONFIG_POCKET_WIFI_POWER_SAVE
 *
 * The task of the default event loop owns the station's state. A method (on
 * the app's request dispatcher) and the retry timer post an event to it, so
 * nothing here is locked, and a change of network is one step between two
 * events of the driver.
 */
#include "pocket_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "pocket_drivers_gen.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "pocket_wifi";

#define NVS_NAMESPACE "pocket_wifi"
#define NVS_SSID "ssid"
#define NVS_PASSWORD "password"
#define RETRY_FIRST_MS 1000
#define RETRY_MAX_MS 16000
#define REPLACE_MAX_MS 3000
#define RSSI_PERIOD_US (2000 * 1000)
#define POST_TIMEOUT pdMS_TO_TICKS(200)
/* 802.11's longest SSID, and WPA's longest key: 64 hexadecimal digits. The
 * fields of wifi_config_t have these sizes and no room for a NUL. */
#define SSID_MAX 32
#define PASSWORD_MAX 64

enum { STATUS_OFF = 0, STATUS_CONNECTING = 1, STATUS_CONNECTED = 2, STATUS_FAILED = 3 };

ESP_EVENT_DEFINE_BASE(POCKET_WIFI_EVENT);
enum { WIFI_JOIN /* network_t */, WIFI_LEAVE, WIFI_RETRY };

typedef struct {
  char ssid[SSID_MAX + 1];
  char password[PASSWORD_MAX + 1];
} network_t;

/* Set once in init. */
static bool s_ready;
static esp_timer_handle_t s_retry_timer, s_rssi_timer;

/* The request dispatcher's: the network the next connect joins. */
static char s_pending_ssid[SSID_MAX + 1];

/* The event loop task's. */
static wifi_config_t s_config; /* the wanted network */
static bool s_want;            /* keep the station in the network of s_config */
static bool s_started;         /* the driver reported WIFI_EVENT_STA_START */
static bool s_busy;            /* joining or joined: a DISCONNECTED event will come */
static bool s_replaced;        /* s_config changed while busy: join it after that event */
static uint32_t s_retry_ms = RETRY_FIRST_MS;

static void publish_status(int32_t status) { pocket_drv_wifi_set_status(status); }

/* ------------------------------ station ---------------------------------- */

static void retry_later(void) {
  ESP_LOGI(TAG, "retry in %lu ms", (unsigned long)s_retry_ms);
  (void)esp_timer_stop(s_retry_timer);
  (void)esp_timer_start_once(s_retry_timer, (uint64_t)s_retry_ms * 1000);
  if (s_retry_ms < RETRY_MAX_MS)
    s_retry_ms *= 2;
}

static void join(void) {
  (void)esp_timer_stop(s_retry_timer);
  s_replaced = false;
  esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &s_config);
  if (err == ESP_OK)
    err = esp_wifi_connect();
  s_busy = err == ESP_OK;
  publish_status(s_busy ? STATUS_CONNECTING : STATUS_FAILED);
  if (!s_busy) {
    ESP_LOGW(TAG, "connect: %s", esp_err_to_name(err));
    retry_later();
  }
}

static void want(const network_t *network) {
  const size_t ssid_length = strlen(network->ssid), password_length = strlen(network->password);
  memset(&s_config, 0, sizeof(s_config));
  memcpy(s_config.sta.ssid, network->ssid, ssid_length);
  memcpy(s_config.sta.password, network->password, password_length);
  s_config.sta.threshold.authmode = password_length ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
  s_config.sta.pmf_cfg.capable = true;
  s_config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
  s_config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
  s_want = true;
  s_retry_ms = RETRY_FIRST_MS;
  (void)esp_timer_stop(s_retry_timer);
  pocket_drv_wifi_set_ssid(network->ssid);
  publish_status(STATUS_CONNECTING);
  if (s_busy) { /* the DISCONNECTED event joins, or the timer when none comes */
    s_replaced = true;
    (void)esp_wifi_disconnect();
    (void)esp_timer_start_once(s_retry_timer, REPLACE_MAX_MS * 1000);
  } else if (s_started) {
    join();
  } /* else WIFI_EVENT_STA_START joins */
}

static void on_action(void *argument, esp_event_base_t base, int32_t id, void *data) {
  (void)argument;
  (void)base;
  switch (id) {
  case WIFI_JOIN:
    want(data);
    break;
  case WIFI_LEAVE:
    s_want = s_replaced = false;
    (void)esp_timer_stop(s_retry_timer);
    if (s_busy)
      (void)esp_wifi_disconnect();
    publish_status(STATUS_OFF);
    break;
  case WIFI_RETRY:
    if (s_want && (!s_busy || s_replaced))
      join();
    break;
  default:
    break;
  }
}

static bool is_failure(uint8_t reason) {
  switch (reason) {
  case WIFI_REASON_AUTH_FAIL:
  case WIFI_REASON_AUTH_EXPIRE:
  case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
  case WIFI_REASON_HANDSHAKE_TIMEOUT:
  case WIFI_REASON_NO_AP_FOUND:
  case WIFI_REASON_CONNECTION_FAIL:
    return true;
  default:
    return false;
  }
}

static void on_wifi_event(void *argument, esp_event_base_t base, int32_t id, void *data) {
  (void)argument;
  (void)base;
  if (id == WIFI_EVENT_STA_START) {
    s_started = true;
    if (s_want)
      join();
    return;
  }
  if (id != WIFI_EVENT_STA_DISCONNECTED)
    return;
  const wifi_event_sta_disconnected_t *event = data;
  s_busy = false;
  (void)esp_timer_stop(s_rssi_timer);
  pocket_drv_wifi_set_ip("");
  pocket_drv_wifi_set_rssi(0);
  pocket_drv_wifi_emit_disconnected(event->reason);
  if (!s_want)
    return;
  if (s_replaced) {
    join();
    return;
  }
  ESP_LOGI(TAG, "disconnected, reason %u", event->reason);
  publish_status(is_failure(event->reason) ? STATUS_FAILED : STATUS_CONNECTING);
  retry_later();
}

static void sample_rssi(void *argument) {
  (void)argument;
  int rssi = 0;
  if (esp_wifi_sta_get_rssi(&rssi) == ESP_OK)
    pocket_drv_wifi_set_rssi(rssi);
}

static void on_ip_event(void *argument, esp_event_base_t base, int32_t id, void *data) {
  (void)argument;
  (void)base;
  if (id == IP_EVENT_STA_LOST_IP && s_busy) {
    pocket_drv_wifi_set_ip("");
    publish_status(STATUS_CONNECTING);
    return;
  }
  if (id != IP_EVENT_STA_GOT_IP || s_replaced || !s_want)
    return;
  const ip_event_got_ip_t *event = data;
  char ip[16];
  snprintf(ip, sizeof(ip), IPSTR, IP2STR(&event->ip_info.ip));
  ESP_LOGI(TAG, "connected, %s", ip);
  s_retry_ms = RETRY_FIRST_MS;
  pocket_drv_wifi_set_ip(ip);
  sample_rssi(NULL);
  publish_status(STATUS_CONNECTED);
  pocket_drv_wifi_emit_connected();
  (void)esp_timer_start_periodic(s_rssi_timer, RSSI_PERIOD_US);
}

static void on_retry_timer(void *argument) {
  (void)argument;
  if (esp_event_post(POCKET_WIFI_EVENT, WIFI_RETRY, NULL, 0, 0) != ESP_OK)
    (void)esp_timer_start_once(s_retry_timer, RETRY_FIRST_MS * 1000); /* the loop's queue is full */
}

/* ------------------------------ storage ---------------------------------- */

static bool load(network_t *network) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK)
    return false;
  size_t ssid_size = sizeof(network->ssid), password_size = sizeof(network->password);
  const bool found = nvs_get_str(nvs, NVS_SSID, network->ssid, &ssid_size) == ESP_OK &&
                     nvs_get_str(nvs, NVS_PASSWORD, network->password, &password_size) == ESP_OK &&
                     network->ssid[0];
  nvs_close(nvs);
  return found;
}

/* `network` NULL erases. */
static void store(const network_t *network) {
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
  if (err == ESP_OK) {
    if (network) {
      err = nvs_set_str(nvs, NVS_SSID, network->ssid);
      if (err == ESP_OK)
        err = nvs_set_str(nvs, NVS_PASSWORD, network->password);
    } else {
      err = nvs_erase_all(nvs);
    }
    if (err == ESP_OK)
      err = nvs_commit(nvs);
    nvs_close(nvs);
  }
  if (err != ESP_OK)
    ESP_LOGE(TAG, "the network was not %s: %s", network ? "stored" : "erased", esp_err_to_name(err));
}

/* ------------------------------ methods --------------------------------- */
/* On the app's request dispatcher, whose stack is in internal RAM: a flash
 * write is allowed there. */

static void post(int32_t id, const void *data, size_t size) {
  const esp_err_t err = esp_event_post(POCKET_WIFI_EVENT, id, data, size, POST_TIMEOUT);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "request dropped: %s", esp_err_to_name(err));
}

void pocket_drv_wifi_setSsid(const char *ssid, size_t ssid_length) {
  s_pending_ssid[0] = 0;
  if (ssid_length > SSID_MAX) {
    ESP_LOGE(TAG, "an SSID has at most %d bytes", SSID_MAX);
    return;
  }
  memcpy(s_pending_ssid, ssid, ssid_length);
  s_pending_ssid[ssid_length] = 0;
}

void pocket_drv_wifi_connect(bool persist, const char *password, size_t password_length) {
  if (!s_ready)
    return;
  if (!s_pending_ssid[0] || password_length > PASSWORD_MAX) {
    ESP_LOGE(TAG, "connect needs setSsid and a password of at most %d bytes", PASSWORD_MAX);
    return;
  }
  network_t network = {0};
  memcpy(network.ssid, s_pending_ssid, sizeof(network.ssid));
  memcpy(network.password, password, password_length);
  if (persist)
    store(&network);
  post(WIFI_JOIN, &network, sizeof(network));
}

void pocket_drv_wifi_disconnect(void) {
  if (s_ready)
    post(WIFI_LEAVE, NULL, 0);
}

void pocket_drv_wifi_forget(void) {
  if (!s_ready)
    return;
  store(NULL);
  post(WIFI_LEAVE, NULL, 0);
  pocket_drv_wifi_set_ssid("");
}

/* --------------------------------- init --------------------------------- */

static esp_err_t start_station(void) {
  const esp_timer_create_args_t retry_args = {.callback = on_retry_timer, .name = "wifi_retry"};
  const esp_timer_create_args_t rssi_args = {.callback = sample_rssi, .name = "wifi_rssi"};
  const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  esp_err_t err = nvs_flash_init(); /* the driver's calibration data and the stored network */
  if (err == ESP_OK)
    err = esp_timer_create(&retry_args, &s_retry_timer);
  if (err == ESP_OK)
    err = esp_timer_create(&rssi_args, &s_rssi_timer);
  if (err == ESP_OK)
    err = esp_netif_init();
  if (err == ESP_OK) {
    err = esp_event_loop_create_default();
    if (err == ESP_ERR_INVALID_STATE)
      err = ESP_OK; /* another module created it */
  }
  if (err == ESP_OK && !esp_netif_create_default_wifi_sta())
    err = ESP_ERR_NO_MEM;
  if (err == ESP_OK)
    err = esp_wifi_init(&init);
  if (err == ESP_OK)
    err = esp_event_handler_register(POCKET_WIFI_EVENT, ESP_EVENT_ANY_ID, on_action, NULL);
  if (err == ESP_OK)
    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL);
  if (err == ESP_OK)
    err = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_ip_event, NULL);
  if (err == ESP_OK)
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM); /* store() keeps the one network that persists */
  if (err == ESP_OK)
    err = esp_wifi_set_mode(WIFI_MODE_STA);
  if (err == ESP_OK)
    err = esp_wifi_start();
#if !CONFIG_POCKET_WIFI_POWER_SAVE
  if (err == ESP_OK)
    err = esp_wifi_set_ps(WIFI_PS_NONE);
#endif
  return err;
}

void pocket_wifi_init(void) {
  publish_status(STATUS_OFF);
  pocket_drv_wifi_set_ssid("");
  pocket_drv_wifi_set_ip("");
  pocket_drv_wifi_set_rssi(0);
  const esp_err_t err = start_station();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "no Wi-Fi: %s", esp_err_to_name(err));
    return;
  }
  s_ready = true;
  _Static_assert(sizeof(CONFIG_POCKET_WIFI_SSID) <= SSID_MAX + 1, "CONFIG_POCKET_WIFI_SSID is too long");
  _Static_assert(sizeof(CONFIG_POCKET_WIFI_PASSWORD) <= PASSWORD_MAX + 1, "CONFIG_POCKET_WIFI_PASSWORD is too long");
  network_t network = {0};
  if (!load(&network))
    network = (network_t){.ssid = CONFIG_POCKET_WIFI_SSID, .password = CONFIG_POCKET_WIFI_PASSWORD};
  if (network.ssid[0])
    post(WIFI_JOIN, &network, sizeof(network));
}

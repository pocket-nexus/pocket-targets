/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Provider of the `wifi` driver interface: one station interface.
 *
 *   boot      joins the network stored in NVS (namespace "pocket_net"), then
 *             with CONFIG_POCKET_NET_SUGARAT_SHARED_WIFI the Sugarat launcher's
 *             (namespace "sugarat_wifi"), then CONFIG_POCKET_NET_WIFI_SSID /
 *             _PASSWORD; status 0 without one
 *   connect   setSsid(ssid) then connect(persist, password)
 *   retries   after every disconnect while a network is configured, 1 s
 *             doubling to 16 s; status 3 for authentication / not-found
 *             reasons, 1 otherwise
 *   rssi      every 2 s while connected
 *   power     modem sleep off unless CONFIG_POCKET_NET_WIFI_POWER_SAVE
 *
 * Methods run on the app's internal-stack helper task (the request
 * dispatcher); Wi-Fi and IP events on the default event loop task.
 */
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "net_internal.h"
#include "nvs.h"
#include "pocket_drivers_gen.h"
#include "pocket_net.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "pocket_net_wifi";

#define NVS_NAMESPACE "pocket_net"
#define NVS_SSID "ssid"
#define NVS_PASSWORD "password"
#define RETRY_FIRST_MS 1000
#define RETRY_MAX_MS 16000
#define RSSI_PERIOD_US (2000 * 1000)

enum { STATUS_OFF = 0, STATUS_CONNECTING = 1, STATUS_CONNECTED = 2, STATUS_FAILED = 3 };

static SemaphoreHandle_t s_lock;
static bool s_ready;
static bool s_want;           /* a network is configured and not disconnected */
static char s_ssid[33];       /* the configured network */
static char s_pending_ssid[33];
static uint32_t s_retry_ms = RETRY_FIRST_MS;
static esp_timer_handle_t s_retry_timer, s_rssi_timer;

static void publish_status(int32_t status) { pocket_drv_wifi_set_status(status); }

static void copy_text(char *out, size_t size, const char *text, size_t length) {
  if (length >= size)
    length = size - 1;
  memcpy(out, text, length);
  out[length] = 0;
}

/* Configure the station for `ssid`; connect now, or on WIFI_EVENT_STA_START
 * when the driver has not started yet. */
static esp_err_t join(const char *ssid, const char *password, bool connect_now) {
  wifi_config_t config = {0};
  copy_text((char *)config.sta.ssid, sizeof(config.sta.ssid), ssid, strlen(ssid));
  copy_text((char *)config.sta.password, sizeof(config.sta.password), password, strlen(password));
  config.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
  config.sta.pmf_cfg.capable = true;
  config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
  config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
  esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "set_config: %s", esp_err_to_name(err));
    return err;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  copy_text(s_ssid, sizeof(s_ssid), ssid, strlen(ssid));
  s_want = true;
  s_retry_ms = RETRY_FIRST_MS;
  xSemaphoreGive(s_lock);
  pocket_drv_wifi_set_ssid(ssid);
  publish_status(STATUS_CONNECTING);
  if (!connect_now)
    return ESP_OK;
  err = esp_wifi_connect();
  if (err != ESP_OK)
    ESP_LOGW(TAG, "connect: %s", esp_err_to_name(err));
  return err;
}

static bool load_stored(char *ssid, size_t ssid_size, char *password, size_t password_size) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK)
    return false;
  size_t ssid_length = ssid_size, password_length = password_size;
  bool found = nvs_get_str(nvs, NVS_SSID, ssid, &ssid_length) == ESP_OK &&
               nvs_get_str(nvs, NVS_PASSWORD, password, &password_length) == ESP_OK && ssid[0];
  nvs_close(nvs);
  return found;
}

#if CONFIG_POCKET_NET_SUGARAT_SHARED_WIFI
/* The Sugarat launcher's network: blob "station" = uint32 version (1) and a
 * wifi_config_t, whose layout begins with ssid[32], password[64] in every
 * ESP-IDF release. The total size differs between releases, so only that
 * prefix is read. */
static bool load_sugarat_shared(char *ssid, size_t ssid_size, char *password, size_t password_size) {
  enum { VERSION = 4, SSID = 32, PASS = 64 };
  nvs_handle_t nvs;
  if (nvs_open("sugarat_wifi", NVS_READONLY, &nvs) != ESP_OK)
    return false;
  size_t length = 0;
  bool found = false;
  if (nvs_get_blob(nvs, "station", NULL, &length) == ESP_OK && length >= VERSION + SSID + PASS && length <= 512) {
    uint8_t *blob = malloc(length);
    if (blob && nvs_get_blob(nvs, "station", blob, &length) == ESP_OK) {
      uint32_t version;
      memcpy(&version, blob, sizeof(version));
      if (version == 1 && blob[VERSION]) {
        copy_text(ssid, ssid_size, (const char *)blob + VERSION, strnlen((const char *)blob + VERSION, SSID));
        copy_text(password, password_size, (const char *)blob + VERSION + SSID,
                  strnlen((const char *)blob + VERSION + SSID, PASS));
        found = true;
      }
    }
    if (blob) {
      memset(blob, 0, length);
      free(blob);
    }
  }
  nvs_close(nvs);
  return found;
}
#endif

static void store(const char *ssid, const char *password) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK)
    return;
  if (ssid) {
    (void)nvs_set_str(nvs, NVS_SSID, ssid);
    (void)nvs_set_str(nvs, NVS_PASSWORD, password);
  } else {
    (void)nvs_erase_key(nvs, NVS_SSID);
    (void)nvs_erase_key(nvs, NVS_PASSWORD);
  }
  (void)nvs_commit(nvs);
  nvs_close(nvs);
}

/* ------------------------------ methods --------------------------------- */

void pocket_drv_wifi_setSsid(const char *ssid, size_t ssid_length) {
  if (!s_ready)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  copy_text(s_pending_ssid, sizeof(s_pending_ssid), ssid, ssid_length);
  xSemaphoreGive(s_lock);
}

void pocket_drv_wifi_connect(bool persist, const char *password, size_t password_length) {
  if (!s_ready)
    return;
  char ssid[33], pass[65];
  xSemaphoreTake(s_lock, portMAX_DELAY);
  memcpy(ssid, s_pending_ssid, sizeof(ssid));
  xSemaphoreGive(s_lock);
  if (!ssid[0]) {
    ESP_LOGW(TAG, "connect without setSsid");
    return;
  }
  copy_text(pass, sizeof(pass), password, password_length);
  (void)esp_timer_stop(s_retry_timer);
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_want = false; /* the disconnect below is not a link loss to retry */
  xSemaphoreGive(s_lock);
  (void)esp_wifi_disconnect();
  if (persist)
    store(ssid, pass);
  (void)join(ssid, pass, true);
}

void pocket_drv_wifi_disconnect(void) {
  if (!s_ready)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_want = false;
  xSemaphoreGive(s_lock);
  (void)esp_timer_stop(s_retry_timer);
  (void)esp_wifi_disconnect();
  publish_status(STATUS_OFF);
}

void pocket_drv_wifi_forget(void) {
  pocket_drv_wifi_disconnect();
  store(NULL, NULL);
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_ssid[0] = 0;
  xSemaphoreGive(s_lock);
  pocket_drv_wifi_set_ssid("");
}

/* ------------------------------- events --------------------------------- */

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

static void retry(void *argument) {
  (void)argument;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const bool want = s_want;
  xSemaphoreGive(s_lock);
  if (want)
    (void)esp_wifi_connect();
}

static void sample_rssi(void *argument) {
  (void)argument;
  int rssi = 0;
  if (esp_wifi_sta_get_rssi(&rssi) == ESP_OK)
    pocket_drv_wifi_set_rssi(rssi);
}

static void on_wifi_event(void *argument, esp_event_base_t base, int32_t id, void *data) {
  (void)argument;
  (void)base;
  if (id == WIFI_EVENT_STA_START) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool want = s_want;
    xSemaphoreGive(s_lock);
    if (want)
      (void)esp_wifi_connect();
    return;
  }
  if (id != WIFI_EVENT_STA_DISCONNECTED)
    return;
  const wifi_event_sta_disconnected_t *event = data;
  (void)esp_timer_stop(s_rssi_timer);
  pocket_drv_wifi_set_ip("");
  pocket_drv_wifi_set_rssi(0);
  pocket_drv_wifi_emit_disconnected(event->reason);
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const bool want = s_want;
  const uint32_t delay = s_retry_ms;
  if (want && s_retry_ms < RETRY_MAX_MS)
    s_retry_ms *= 2;
  xSemaphoreGive(s_lock);
  if (!want)
    return;
  ESP_LOGI(TAG, "disconnected (reason %u), retry in %lu ms", event->reason, (unsigned long)delay);
  publish_status(is_failure(event->reason) ? STATUS_FAILED : STATUS_CONNECTING);
  (void)esp_timer_stop(s_retry_timer);
  (void)esp_timer_start_once(s_retry_timer, (uint64_t)delay * 1000);
}

static void on_ip_event(void *argument, esp_event_base_t base, int32_t id, void *data) {
  (void)argument;
  (void)base;
  if (id == IP_EVENT_STA_LOST_IP) {
    pocket_drv_wifi_set_ip("");
    return;
  }
  if (id != IP_EVENT_STA_GOT_IP)
    return;
  const ip_event_got_ip_t *event = data;
  char ip[16];
  snprintf(ip, sizeof(ip), IPSTR, IP2STR(&event->ip_info.ip));
  ESP_LOGI(TAG, "connected, %s", ip);
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_retry_ms = RETRY_FIRST_MS;
  xSemaphoreGive(s_lock);
  pocket_drv_wifi_set_ip(ip);
  sample_rssi(NULL);
  publish_status(STATUS_CONNECTED);
  pocket_drv_wifi_emit_connected();
  (void)esp_timer_start_periodic(s_rssi_timer, RSSI_PERIOD_US);
}

/* --------------------------------- init --------------------------------- */

void pocket_net_wifi_init(void) {
  publish_status(STATUS_OFF);
  pocket_drv_wifi_set_ssid("");
  pocket_drv_wifi_set_ip("");
  pocket_drv_wifi_set_rssi(0);
  s_lock = xSemaphoreCreateMutex();
  const esp_timer_create_args_t retry_args = {.callback = retry, .name = "wifi_retry"};
  const esp_timer_create_args_t rssi_args = {.callback = sample_rssi, .name = "wifi_rssi"};
  if (!s_lock || esp_timer_create(&retry_args, &s_retry_timer) != ESP_OK ||
      esp_timer_create(&rssi_args, &s_rssi_timer) != ESP_OK) {
    ESP_LOGE(TAG, "no memory");
    return;
  }
  esp_err_t err = esp_netif_init();
  if (err == ESP_OK) {
    err = esp_event_loop_create_default();
    if (err == ESP_ERR_INVALID_STATE)
      err = ESP_OK; /* another module created it */
  }
  if (err == ESP_OK && !esp_netif_create_default_wifi_sta())
    err = ESP_ERR_NO_MEM;
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  if (err == ESP_OK)
    err = esp_wifi_init(&init);
  if (err == ESP_OK)
    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL);
  if (err == ESP_OK)
    err = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_ip_event, NULL);
  if (err == ESP_OK)
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
  if (err == ESP_OK)
    err = esp_wifi_set_mode(WIFI_MODE_STA);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Wi-Fi init failed: %s", esp_err_to_name(err));
    return;
  }

  char ssid[33] = {0}, password[65] = {0};
  bool found = load_stored(ssid, sizeof(ssid), password, sizeof(password));
#if CONFIG_POCKET_NET_SUGARAT_SHARED_WIFI
  if (!found && (found = load_sugarat_shared(ssid, sizeof(ssid), password, sizeof(password))))
    ESP_LOGI(TAG, "using the Sugarat launcher's network");
#endif
  if (!found) {
    copy_text(ssid, sizeof(ssid), CONFIG_POCKET_NET_WIFI_SSID, strlen(CONFIG_POCKET_NET_WIFI_SSID));
    copy_text(password, sizeof(password), CONFIG_POCKET_NET_WIFI_PASSWORD,
              strlen(CONFIG_POCKET_NET_WIFI_PASSWORD));
  }
  if (ssid[0])
    (void)join(ssid, password, false); /* connects on WIFI_EVENT_STA_START */

  err = esp_wifi_start();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Wi-Fi start failed: %s", esp_err_to_name(err));
    publish_status(STATUS_OFF);
    return;
  }
#if CONFIG_POCKET_NET_WIFI_POWER_SAVE
  (void)esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
#else
  (void)esp_wifi_set_ps(WIFI_PS_NONE);
#endif
  s_ready = true;
}

void pocket_net_init(void) {
  pocket_net_wifi_init();
  pocket_net_websocket_init();
}

void pocket_net_before_frame(void *context) {
  (void)context;
  pocket_net_websocket_before_frame();
}

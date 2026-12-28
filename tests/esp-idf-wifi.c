// SPDX-License-Identifier: MIT
/* Runs kits/esp-idf/components/pocket_wifi/src/wifi.c on a simulated ESP-IDF:
 * an event loop, a clock with timers, one NVS namespace and a radio with a
 * list of access points. tests/esp-idf-net.test.ts writes the ESP-IDF header
 * names as files that include this one; with FAKE_IDF_TEST it is the program. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_STATE = 0x103 };
static inline const char *esp_err_to_name(esp_err_t e) { return e == ESP_OK ? "ESP_OK" : "error"; }
#define ESP_LOGI(tag, format, ...) ((void)(tag), (void)snprintf(NULL, 0, format, ##__VA_ARGS__))
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
#define pdMS_TO_TICKS(ms) (ms)
#define CONFIG_POCKET_WIFI_SSID FAKE_SSID
#define CONFIG_POCKET_WIFI_PASSWORD FAKE_PASSWORD

typedef const char *esp_event_base_t;
typedef void (*esp_event_handler_t)(void *, esp_event_base_t, int32_t, void *);
#define ESP_EVENT_DEFINE_BASE(name) static const char name[] = #name
enum { ESP_EVENT_ANY_ID = -1 };
static const char WIFI_EVENT[] = "WIFI_EVENT", IP_EVENT[] = "IP_EVENT";
esp_err_t esp_event_post(esp_event_base_t base, int32_t id, const void *data, size_t size, uint32_t ticks);
esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id, esp_event_handler_t handler, void *argument);
esp_err_t esp_event_loop_create_default(void);

esp_err_t esp_netif_init(void);
void *esp_netif_create_default_wifi_sta(void);
enum { IP_EVENT_STA_GOT_IP, IP_EVENT_STA_LOST_IP };
typedef struct { struct { uint8_t ip[4]; } ip_info; } ip_event_got_ip_t;
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(address) (*(address))[0], (*(address))[1], (*(address))[2], (*(address))[3]

typedef struct fake_timer *esp_timer_handle_t;
typedef struct { void (*callback)(void *); const char *name; } esp_timer_create_args_t;
esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out);
esp_err_t esp_timer_start_once(esp_timer_handle_t timer, uint64_t us);
esp_err_t esp_timer_start_periodic(esp_timer_handle_t timer, uint64_t us);
esp_err_t esp_timer_stop(esp_timer_handle_t timer);

typedef uint32_t nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_flash_init(void);
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *out);
esp_err_t nvs_get_str(nvs_handle_t nvs, const char *key, char *out, size_t *size);
esp_err_t nvs_set_str(nvs_handle_t nvs, const char *key, const char *value);
esp_err_t nvs_erase_all(nvs_handle_t nvs);
esp_err_t nvs_commit(nvs_handle_t nvs);
void nvs_close(nvs_handle_t nvs);

typedef struct { int unused; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() {0}
enum { WIFI_IF_STA, WIFI_MODE_STA, WIFI_STORAGE_RAM, WIFI_PS_NONE, WIFI_AUTH_OPEN, WIFI_AUTH_WPA2_PSK,
       WIFI_ALL_CHANNEL_SCAN, WIFI_CONNECT_AP_BY_SIGNAL };
enum { WIFI_EVENT_STA_START, WIFI_EVENT_STA_DISCONNECTED };
enum { WIFI_REASON_AUTH_EXPIRE = 2, WIFI_REASON_ASSOC_LEAVE = 8, WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT = 15,
       WIFI_REASON_BEACON_TIMEOUT = 200, WIFI_REASON_NO_AP_FOUND = 201, WIFI_REASON_AUTH_FAIL = 202,
       WIFI_REASON_HANDSHAKE_TIMEOUT = 204, WIFI_REASON_CONNECTION_FAIL = 205 };
/* The real struct's sizes: neither field has room for a NUL. */
typedef union {
  struct {
    uint8_t ssid[32], password[64];
    int scan_method, sort_method;
    struct { int authmode; } threshold;
    struct { bool capable; } pmf_cfg;
  } sta;
} wifi_config_t;
typedef struct { uint8_t reason; } wifi_event_sta_disconnected_t;
esp_err_t esp_wifi_init(const wifi_init_config_t *config);
esp_err_t esp_wifi_set_storage(int storage);
esp_err_t esp_wifi_set_mode(int mode);
esp_err_t esp_wifi_set_ps(int ps);
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_set_config(int interface, wifi_config_t *config);
esp_err_t esp_wifi_connect(void);
esp_err_t esp_wifi_disconnect(void);
esp_err_t esp_wifi_sta_get_rssi(int *rssi);

esp_err_t pocket_bridge_set_number(const char *name, double value);
esp_err_t pocket_bridge_set_text(const char *name, const char *text);
esp_err_t pocket_bridge_post_event(const char *name, double value);

#ifdef FAKE_IDF_TEST
#include "pocket_drivers_gen.h"
#include "pocket_wifi.h"

/* ------------------------------- event loop ------------------------------- */
typedef struct { esp_event_base_t base; int32_t id; void *data; } event_t;
static event_t queue[32];
static size_t queued;
static struct { esp_event_base_t base; esp_event_handler_t handler; } handlers[8];
static size_t handler_count;

esp_err_t esp_event_loop_create_default(void) { return ESP_ERR_INVALID_STATE; /* another module's */ }
esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id, esp_event_handler_t handler, void *argument) {
  (void)id, (void)argument;
  handlers[handler_count].base = base;
  handlers[handler_count++].handler = handler;
  return ESP_OK;
}
esp_err_t esp_event_post(esp_event_base_t base, int32_t id, const void *data, size_t size, uint32_t ticks) {
  (void)ticks;
  event_t event = {base, id, NULL};
  if (size)
    event.data = memcpy(malloc(size), data, size);
  queue[queued++] = event;
  return ESP_OK;
}
static void run_loop(void) {
  while (queued) {
    event_t event = queue[0];
    memmove(queue, queue + 1, --queued * sizeof(event_t));
    for (size_t i = 0; i < handler_count; i++)
      if (!strcmp(handlers[i].base, event.base))
        handlers[i].handler(NULL, event.base, event.id, event.data);
    free(event.data);
  }
}

/* --------------------------------- clock ---------------------------------- */
struct fake_timer { void (*callback)(void *); uint64_t at, period; };
static struct fake_timer timers[4];
static size_t timer_count;
static uint64_t now; /* microseconds */
static uint64_t radio_at; /* when the radio reports the running attempt */
static void radio_report(void);

esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out) {
  timers[timer_count].callback = args->callback;
  *out = &timers[timer_count++];
  return ESP_OK;
}
esp_err_t esp_timer_start_once(esp_timer_handle_t timer, uint64_t us) {
  if (timer->at)
    return ESP_ERR_INVALID_STATE;
  timer->at = now + us;
  timer->period = 0;
  return ESP_OK;
}
esp_err_t esp_timer_start_periodic(esp_timer_handle_t timer, uint64_t us) {
  if (timer->at)
    return ESP_ERR_INVALID_STATE;
  timer->at = now + us;
  timer->period = us;
  return ESP_OK;
}
esp_err_t esp_timer_stop(esp_timer_handle_t timer) {
  const bool running = timer->at != 0;
  timer->at = 0;
  return running ? ESP_OK : ESP_ERR_INVALID_STATE;
}
static void pass(uint32_t ms) {
  const uint64_t end = now + (uint64_t)ms * 1000;
  run_loop();
  for (;;) {
    uint64_t next = radio_at ? radio_at : UINT64_MAX;
    struct fake_timer *due = NULL;
    for (size_t i = 0; i < timer_count; i++)
      if (timers[i].at && timers[i].at < next)
        next = timers[i].at, due = &timers[i];
    if (next > end)
      break;
    now = next;
    if (due) {
      due->at = due->period ? now + due->period : 0;
      due->callback(NULL);
    } else {
      radio_report();
    }
    run_loop();
  }
  now = end;
}

/* ---------------------------------- NVS ----------------------------------- */
static struct { char key[16], value[80]; } nvs[4];
static bool nvs_ready;
esp_err_t nvs_flash_init(void) { nvs_ready = true; return ESP_OK; }
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *out) {
  (void)name;
  *out = 1;
  return !nvs_ready || (mode == NVS_READONLY && !nvs[0].key[0]) ? ESP_FAIL : ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *out, size_t *size) {
  (void)handle;
  for (size_t i = 0; i < 4; i++)
    if (!strcmp(nvs[i].key, key) && strlen(nvs[i].value) < *size)
      return strcpy(out, nvs[i].value), ESP_OK;
  return ESP_FAIL;
}
esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value) {
  (void)handle;
  for (size_t i = 0; i < 4; i++)
    if (!nvs[i].key[0] || !strcmp(nvs[i].key, key))
      return strcpy(nvs[i].key, key), strcpy(nvs[i].value, value), ESP_OK;
  return ESP_FAIL;
}
esp_err_t nvs_erase_all(nvs_handle_t handle) { (void)handle; memset(nvs, 0, sizeof(nvs)); return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t handle) { (void)handle; return ESP_OK; }
void nvs_close(nvs_handle_t handle) { (void)handle; }

/* --------------------------------- radio ---------------------------------- */
#define SSID32 "a network name of thirty-two byt"
#define KEY64 "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
static struct { const char *ssid, *password; bool on; } points[] = {
    {"home", "home-password", true}, {"office", "office-password", true}, {SSID32, KEY64, true}, {"cafe", "", true}};
static enum { IDLE, JOINING, JOINED } radio;
static wifi_config_t config;
static int point = -1; /* index of the joined access point */
static uint32_t attempts, misuses;
static bool silent_leave; /* the driver reports no event for a cancelled attempt */

static bool field_is(const uint8_t *field, size_t size, const char *text) {
  return strlen(text) <= size && !memcmp(field, text, strlen(text)) && (strlen(text) == size || !field[strlen(text)]);
}
static void left(uint8_t reason) {
  const wifi_event_sta_disconnected_t event = {reason};
  radio = IDLE;
  radio_at = 0;
  point = -1;
  esp_event_post(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &event, sizeof(event), 0);
}
static void radio_report(void) {
  radio_at = 0;
  for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
    if (!points[i].on || !field_is(config.sta.ssid, 32, points[i].ssid))
      continue;
    if (!field_is(config.sta.password, 64, points[i].password))
      return left(WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT);
    radio = JOINED;
    point = (int)i;
    const ip_event_got_ip_t event = {{{10, 0, 0, (uint8_t)(i + 2)}}};
    esp_event_post(IP_EVENT, IP_EVENT_STA_GOT_IP, &event, sizeof(event), 0);
    return;
  }
  left(WIFI_REASON_NO_AP_FOUND);
}
esp_err_t esp_netif_init(void) { return ESP_OK; }
void *esp_netif_create_default_wifi_sta(void) { return &radio; }
esp_err_t esp_wifi_init(const wifi_init_config_t *c) { (void)c; return nvs_ready ? ESP_OK : ESP_FAIL; }
esp_err_t esp_wifi_set_storage(int s) { return s == WIFI_STORAGE_RAM ? ESP_OK : ESP_FAIL; }
esp_err_t esp_wifi_set_mode(int m) { return m == WIFI_MODE_STA ? ESP_OK : ESP_FAIL; }
esp_err_t esp_wifi_set_ps(int ps) { (void)ps; return ESP_OK; }
esp_err_t esp_wifi_start(void) { return esp_event_post(WIFI_EVENT, WIFI_EVENT_STA_START, NULL, 0, 0); }
esp_err_t esp_wifi_set_config(int interface, wifi_config_t *c) {
  (void)interface;
  if (radio == JOINING)
    return misuses++, ESP_FAIL; /* ESP_ERR_WIFI_STATE */
  config = *c;
  return ESP_OK;
}
esp_err_t esp_wifi_connect(void) {
  if (radio != IDLE)
    return misuses++, ESP_FAIL;
  attempts++;
  radio = JOINING;
  radio_at = now + 100 * 1000;
  return ESP_OK;
}
esp_err_t esp_wifi_disconnect(void) {
  if (radio == IDLE)
    return ESP_OK;
  if (silent_leave && radio == JOINING)
    return radio = IDLE, radio_at = 0, ESP_OK;
  left(WIFI_REASON_ASSOC_LEAVE);
  return ESP_OK;
}
esp_err_t esp_wifi_sta_get_rssi(int *rssi) { return *rssi = -40 - point, point < 0 ? ESP_FAIL : ESP_OK; }

/* --------------------------------- bridge --------------------------------- */
static int status, rssi, connected_events, last_reason;
static char ssid[80], ip[20];
esp_err_t pocket_bridge_set_number(const char *name, double value) {
  if (!strcmp(name, "wifi_status")) status = (int)value;
  if (!strcmp(name, "wifi_rssi")) rssi = (int)value;
  return ESP_OK;
}
esp_err_t pocket_bridge_set_text(const char *name, const char *text) {
  strcpy(!strcmp(name, "wifi_ssid") ? ssid : ip, text);
  return ESP_OK;
}
esp_err_t pocket_bridge_post_event(const char *name, double value) {
  if (!strcmp(name, "wifi_connected")) connected_events++;
  else last_reason = (int)value;
  return ESP_OK;
}

/* -------------------------------- scenarios ------------------------------- */
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d at %llu ms: %s (status %d ssid '%s' ip '%s' attempts %u)\n", \
  __FILE__, __LINE__, (unsigned long long)now / 1000, #c, status, ssid, ip, attempts); exit(1); } } while (0)
static void app_connect(const char *name, const char *password, bool persist) {
  pocket_drv_wifi_setSsid(name, strlen(name));
  pocket_drv_wifi_connect(persist, password, strlen(password));
}

int main(int argc, char **argv) {
  const char *scenario = argc > 1 ? argv[1] : "";
  if (!strcmp(scenario, "stored")) { /* a stored network comes before the configured one */
    nvs_flash_init();
    nvs_set_str(1, "ssid", "office");
    nvs_set_str(1, "password", "office-password");
    pocket_wifi_init();
    pass(500);
    CHECK(status == 2 && !strcmp(ssid, "office") && !strcmp(ip, "10.0.0.3"));
    pocket_drv_wifi_forget();
    pass(500);
    CHECK(status == 0 && !ssid[0] && !ip[0] && !nvs[0].key[0] && radio == IDLE);
    pass(60000);
    CHECK(attempts == 1);
    return 0;
  }
  pocket_wifi_init();
  CHECK(status == 0);
  if (!strcmp(scenario, "configured")) {
    pass(50);
    CHECK(status == 1 && !strcmp(ssid, "home"));
    pass(100);
    CHECK(status == 2 && !strcmp(ip, "10.0.0.2") && rssi == -40 && connected_events == 1);
    CHECK(config.sta.threshold.authmode == WIFI_AUTH_WPA2_PSK);
  } else if (!strcmp(scenario, "backoff")) { /* 1, 2, 4, 8, 16, 16 s; back within one period */
    pass(500);
    points[0].on = false;
    left(WIFI_REASON_BEACON_TIMEOUT);
    pass(10);
    CHECK(status == 1 && !ip[0] && rssi == 0 && last_reason == WIFI_REASON_BEACON_TIMEOUT && attempts == 1);
    pass(1000);
    CHECK(attempts == 2);
    pass(200);
    CHECK(status == 3);
    pass(45000); /* 2 + 4 + 8 + 16 s and the attempts */
    CHECK(attempts == 6);
    points[0].on = true;
    pass(17000);
    CHECK(status == 2 && attempts == 7);
    left(WIFI_REASON_BEACON_TIMEOUT); /* the delay starts again at 1 s */
    pass(1200);
    CHECK(status == 2 && attempts == 8);
  } else if (!strcmp(scenario, "replace")) { /* joined, then another network */
    pass(500);
    app_connect("office", "office-password", false);
    pass(200);
    CHECK(status == 2 && !strcmp(ssid, "office") && !strcmp(ip, "10.0.0.3") && attempts == 2);
    CHECK(!nvs[0].key[0]);
    pass(60000);
    CHECK(attempts == 2 && status == 2);
  } else if (!strcmp(scenario, "replace-joining")) { /* while the first attempt runs */
    pass(50);
    app_connect("office", "office-password", true);
    pass(200);
    CHECK(status == 2 && !strcmp(ip, "10.0.0.3") && attempts == 2);
    CHECK(!strcmp(nvs[0].value, "office") && !strcmp(nvs[1].value, "office-password"));
  } else if (!strcmp(scenario, "replace-silent")) { /* and the driver reports nothing about it */
    silent_leave = true;
    pass(50);
    app_connect("office", "office-password", false);
    pass(3500);
    CHECK(status == 2 && !strcmp(ip, "10.0.0.3"));
  } else if (!strcmp(scenario, "wrong-password")) {
    pass(500);
    app_connect("office", "not the password", false);
    pass(200);
    CHECK(status == 3 && last_reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT);
    app_connect("office", "office-password", false);
    pass(200);
    CHECK(status == 2);
  } else if (!strcmp(scenario, "longest")) { /* 32 bytes and 64 digits, stored and joined after a reboot */
    pass(500);
    app_connect(SSID32, KEY64, true);
    pass(200);
    CHECK(status == 2 && !strcmp(ssid, SSID32) && !strcmp(ip, "10.0.0.4"));
    CHECK(!strcmp(nvs[0].value, SSID32) && !strcmp(nvs[1].value, KEY64));
    app_connect(SSID32 "x", KEY64, true); /* too long: refused, nothing changes */
    app_connect("office", KEY64 "x", true);
    pass(200);
    CHECK(status == 2 && !strcmp(nvs[0].value, SSID32) && attempts == 2);
  } else if (!strcmp(scenario, "disconnect")) {
    pass(500);
    pocket_drv_wifi_disconnect();
    pass(60000);
    CHECK(status == 0 && attempts == 1 && radio == IDLE && !ip[0]);
    app_connect("cafe", "", false);
    pass(200);
    CHECK(status == 2 && !strcmp(ip, "10.0.0.5") && config.sta.threshold.authmode == WIFI_AUTH_OPEN);
  } else {
    return 2;
  }
  CHECK(misuses == 0); /* no set_config or connect in a state where the driver refuses it */
  return 0;
}
#endif

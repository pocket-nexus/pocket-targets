/* SPDX-License-Identifier: MIT */
/* Kindle Paperwhite 5 peripheral bridge: publishes battery, EPDC panel info,
 * refresh statistics, dual-tone frontlight, touch pressure/major, and system
 * wall clock; handles `frontlight` and `warmth` requests. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "kindle_kpw5_bsp.h"
#include "kindle_kpw5_host.h"
#include "kindle_kpw5_peripherals.h"
#include "pocket_kindle/app.h"
#include "pocket_kindle/bridge.h"

static uint64_t g_last_slow_poll_us = 0u;
static uint64_t g_last_clock_poll_us = 0u;
static int32_t g_fl_intensity = 0;
static int32_t g_fl_warmth = 0;
static bool g_fl_initialized = false;

static bool req_eq(const pocket_app_request *req, const char *name) {
  size_t len = strlen(name);
  return req->name_length == len && memcmp(req->name, name, len) == 0;
}

static void publish_clock(void) {
  time_t now = time(NULL);
  struct tm tm_buf;
  if (localtime_r(&now, &tm_buf) == NULL) {
    return;
  }
  char time_str[16];
  char date_str[32];
  snprintf(time_str, sizeof(time_str), "%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min);
  strftime(date_str, sizeof(date_str), "%a, %b %d", &tm_buf);
  (void)pocket_bridge_set_text("clockTime", time_str);
  (void)pocket_bridge_set_text("clockDate", date_str);
  (void)pocket_bridge_set_number("clockHour", (double)tm_buf.tm_hour);
  (void)pocket_bridge_set_number("clockMinute", (double)tm_buf.tm_min);
  (void)pocket_bridge_set_number("clockSecond", (double)tm_buf.tm_sec);
}

static void publish_slow_telemetry(void) {
  kindle_kpw5_bsp *bsp = kindle_kpw5_host_bsp();
  kindle_kpw5_power_info pwr;
  if (kindle_kpw5_power_get(&pwr) == 0) {
    (void)pocket_bridge_set_number("batteryLevel", (double)pwr.capacity_pct);
    (void)pocket_bridge_set_bool("batteryCharging", pwr.charging);
    (void)pocket_bridge_set_number("batteryVoltageMv", (double)pwr.voltage_mv);
    (void)pocket_bridge_set_number("batteryTempC", (double)pwr.temp_c);
    (void)pocket_bridge_set_number("batteryCycles", (double)pwr.cycles);
  }
  if (bsp != NULL) {
    kindle_kpw5_panel_info pi;
    if (kindle_kpw5_panel_info_get(bsp, &pi) == 0) {
      (void)pocket_bridge_set_number("panelTempC", (double)pi.temp_c);
      (void)pocket_bridge_set_number("panelVcomMv", (double)pi.vcom_mv);
      (void)pocket_bridge_set_text("panelWaveform", pi.waveform_file);
    }
  }
  if (!g_fl_initialized) {
    (void)kindle_kpw5_frontlight_get(&g_fl_intensity, &g_fl_warmth);
    g_fl_initialized = true;
  }
  (void)pocket_bridge_set_number("frontlight", (double)g_fl_intensity);
  (void)pocket_bridge_set_number("warmth", (double)g_fl_warmth);
}

void kindle_kpw5_peripherals_init(void) {
  g_last_slow_poll_us = 0u;
  g_last_clock_poll_us = 0u;
  g_fl_initialized = false;
  (void)pocket_bridge_set_bool("hostAttached", true);
}

void kindle_kpw5_peripherals_before_frame(void *context) {
  (void)context;
  uint64_t now = pocket_kindle_now_us();

  if (g_last_slow_poll_us == 0u || (now - g_last_slow_poll_us) >= 3000000ull) {
    publish_slow_telemetry();
    g_last_slow_poll_us = now;
  }
  if (g_last_clock_poll_us == 0u || (now - g_last_clock_poll_us) >= 1000000ull) {
    publish_clock();
    g_last_clock_poll_us = now;
  }

  /* Publish E-Ink display telemetry (fast in-memory read). */
  pocket_kindle_display *disp = kindle_kpw5_host_display();
  if (disp != NULL) {
    pocket_kindle_eink_stats st;
    pocket_kindle_display_get_stats(disp, &st);
    (void)pocket_bridge_set_number("refreshCount", (double)st.refresh_count);
    (void)pocket_bridge_set_number("lastRefreshMs", (double)st.last_refresh_us / 1000.0);
    (void)pocket_bridge_set_text("lastWaveform", pocket_eink_waveform_name(st.last_waveform));
    (void)pocket_bridge_set_text("einkMode", pocket_eink_waveform_name(st.mode));
    (void)pocket_bridge_set_text("einkDither", pocket_eink_dither_name(st.dither));
    (void)pocket_bridge_set_bool("einkInverted", st.inverted);
  }

  /* Publish live touch pressure / contact major radius from pt_mt. */
  const kindle_kpw5_input_state *inp = kindle_kpw5_host_input();
  if (inp != NULL) {
    if (inp->count > 0u) {
      (void)pocket_bridge_set_number("touchPressure", (double)inp->points[0].pressure);
      (void)pocket_bridge_set_number("touchMajor", (double)inp->points[0].major);
    } else {
      (void)pocket_bridge_set_number("touchPressure", 0.0);
      (void)pocket_bridge_set_number("touchMajor", 0.0);
    }
    if (inp->power_key_clicked) {
      (void)pocket_bridge_post_event("powerKey", 1.0);
    }
  }
}

void kindle_kpw5_peripherals_on_request(void *context, const pocket_app_request *request) {
  (void)context;
  if (request == NULL) {
    return;
  }
  if (req_eq(request, "frontlight") && request->argc > 0u) {
    int32_t level = (int32_t)(request->args[0] + 0.5);
    if (level < 0) {
      level = 0;
    } else if (level > 24) {
      level = 24;
    }
    if (kindle_kpw5_frontlight_set_intensity(level) == 0) {
      g_fl_intensity = level;
      g_fl_initialized = true;
      (void)pocket_bridge_set_number("frontlight", (double)g_fl_intensity);
    }
  } else if (req_eq(request, "warmth") && request->argc > 0u) {
    int32_t level = (int32_t)(request->args[0] + 0.5);
    if (level < 0) {
      level = 0;
    } else if (level > 24) {
      level = 24;
    }
    if (kindle_kpw5_frontlight_set_warmth(level) == 0) {
      g_fl_warmth = level;
      g_fl_initialized = true;
      (void)pocket_bridge_set_number("warmth", (double)g_fl_warmth);
    }
  }
}

/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* Wi-Fi station and WebSocket client: native providers of the standard
 * driver interfaces `wifi` and `websocket` (drivers/std.ts) on ESP-IDF. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Module init hook: starts the station (joins the stored or configured
 * network) and the WebSocket worker task. Needs nvs_flash_init() first. */
void pocket_net_init(void);

/* Module beforeFrame hook: publishes the WebSocket inbox and counters. */
void pocket_net_before_frame(void *context);

#ifdef __cplusplus
}
#endif

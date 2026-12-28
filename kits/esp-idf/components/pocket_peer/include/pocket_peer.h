/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* A message link to CONFIG_POCKET_PEER_URL: native provider of the `peer`
 * driver interface (drivers/std.ts) on ESP-IDF, over WebSocket. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Module init hook. The link opens when a network interface has an address,
 * whoever brings that interface up. */
void pocket_peer_init(void);

/* Module beforeFrame hook: publishes the inbox and the counters. */
void pocket_peer_before_frame(void *context);

#ifdef __cplusplus
}
#endif

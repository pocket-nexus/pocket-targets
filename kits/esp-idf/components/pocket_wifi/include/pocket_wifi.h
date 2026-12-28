/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* Wi-Fi station: native provider of the `wifi` driver interface
 * (drivers/std.ts) on ESP-IDF. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Module init hook: starts the station and joins the stored or configured
 * network. */
void pocket_wifi_init(void);

#ifdef __cplusplus
}
#endif

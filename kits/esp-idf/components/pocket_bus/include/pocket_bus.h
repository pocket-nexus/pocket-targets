/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* The Grove ports of a board for drivers in TypeScript: installs
 * globalThis.pocketBus as drivers/bus.ts describes it. JS mode only. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct JSContext;

/* Module init hook: reads CONFIG_POCKET_BUS_PORTS and starts the task that
 * works the wires. */
void pocket_bus_init(void);

/* Module onGuestReady hook. */
void pocket_bus_on_guest_ready(void *context, struct JSContext *js);

#ifdef __cplusplus
}
#endif

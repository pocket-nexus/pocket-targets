/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* Sugarat implementations of the standard driver interfaces battery,
 * backlight, tone, button (instance "key"), power and imu. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Module init hook: restores the saved backlight, starts the I2S output and
 * the sampling and tone tasks, and publishes the initial state. */
void sugarat_round_drivers_init(void);

#ifdef __cplusplus
}
#endif

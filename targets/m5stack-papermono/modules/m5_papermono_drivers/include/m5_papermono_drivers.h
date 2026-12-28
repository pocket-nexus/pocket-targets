/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* PaperMono implementations of the driver interfaces battery, backlight, tone,
 * power and m5stack.epaper. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Module init hook: restores the saved front light, starts the sampling task and
 * publishes the initial state. */
void m5_papermono_drivers_init(void);

#ifdef __cplusplus
}
#endif

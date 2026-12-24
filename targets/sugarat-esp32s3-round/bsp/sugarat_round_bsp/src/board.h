/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* Internal interfaces between the BSP source files. */
#pragma once

#include "sugarat/round.h"

esp_err_t sugarat_round_display_init(const sugarat_round_config_t *config,
                               sugarat_round_handles_t *out);
/* Resets the CST816 and probes 0x15; false when it does not answer. */
bool sugarat_round_touch_init(i2c_master_bus_handle_t bus);
/* Probes WHO_AM_I and writes CTRL1..CTRL7; false when absent. */
bool sugarat_round_imu_init(i2c_master_bus_handle_t bus);
esp_err_t sugarat_round_power_init(void);

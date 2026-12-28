/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "esp_err.h"

/* Hardware reset of the panel's controller. */
esp_err_t board_epd_reset(void);

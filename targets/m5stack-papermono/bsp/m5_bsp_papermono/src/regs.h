/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* Registers of the devices on the internal I2C bus. A failed transfer is
 * repeated: the PM1 and the IOE1 do not answer the access that wakes them.
 * Every call holds one lock, so `regs_update` is atomic between tasks. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

esp_err_t regs_init(i2c_master_bus_handle_t bus);
esp_err_t regs_add(uint8_t address, uint32_t hz, i2c_master_dev_handle_t *out);
esp_err_t regs_read(i2c_master_dev_handle_t device, uint8_t reg, uint8_t *data, size_t length);
/* Up to 4 bytes. */
esp_err_t regs_write(i2c_master_dev_handle_t device, uint8_t reg, const uint8_t *data,
                     size_t length);
esp_err_t regs_write8(i2c_master_dev_handle_t device, uint8_t reg, uint8_t value);
/* Replace the bits of `mask` in one or two registers, the lower one first. */
esp_err_t regs_update(i2c_master_dev_handle_t device, uint8_t reg, uint8_t mask, uint8_t value);
esp_err_t regs_update16(i2c_master_dev_handle_t device, uint8_t reg, uint16_t mask,
                        uint16_t value);

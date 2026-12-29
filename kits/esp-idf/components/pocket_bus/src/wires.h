/* SPDX-License-Identifier: MIT */
/* What the signal wires of the ports do. Everything here but wires_init runs
 * on the bus task. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* BusOp and BusStatus of drivers/bus.ts */
enum {
  BUS_OP_I2C = 1,
  BUS_OP_PROBE = 2,
  BUS_OP_MODE = 3,
  BUS_OP_READ = 4,
  BUS_OP_WRITE = 5,
  BUS_OP_ADC = 6,
  BUS_OP_PWM = 7,
  BUS_OP_PIXELS = 8,
  BUS_OP_TONE = 9, /* only refused: no board feeds a codec on a port yet */
};
enum {
  BUS_OK = 0,
  BUS_NACK = -1,
  BUS_TIMEOUT = -2,
  BUS_UNSUPPORTED = -3,
  BUS_INVALID = -4,
  BUS_BUSY = -5,
};

/* Bytes that one transaction can send or read. */
#define BUS_DATA_MAX 4096U

/* Reads the port list. Returns the JSON of BusPortInfo[]. */
const char *wires_init(const char *ports);

/* The index of a port, -1 when the board has none of that name. */
int wires_port(const char *name);

/* Carries out one transaction. *out, from malloc, is what was read. */
int wires_run(int port, uint8_t op, const uint8_t *payload, size_t length,
              uint8_t **out, size_t *out_length);

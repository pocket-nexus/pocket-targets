/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/* The received-message queue behind the websocket driver's `inbox` state.
 * Messages wait here, numbered, until the application acknowledges them;
 * every frame the unacknowledged ones are published as one text value:
 *
 *   <seq>|<units>:<text><units>:<text>...
 *
 * `seq` numbers the first message, `units` is the message length in UTF-16
 * code units (what a JS string's length counts). The publication replaces
 * the previous one, and it always holds every message after the last ack
 * that fits, so a value the app never saw loses nothing.
 *
 * Plain C without FreeRTOS: the caller serialises access. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t seq;
  size_t length; /* bytes */
  size_t units;  /* UTF-16 code units */
  char *text;
} pocket_inbox_message;

typedef struct {
  pocket_inbox_message *messages;
  size_t capacity, head, count;
  uint32_t next_seq;
  size_t text_max; /* longest publication in bytes */
  bool dirty;      /* changed since the last pocket_inbox_format */
} pocket_inbox;

typedef enum {
  POCKET_INBOX_OK = 0,
  POCKET_INBOX_INVALID = -1,  /* not UTF-8, or contains NUL */
  POCKET_INBOX_TOO_LONG = -2, /* does not fit one publication */
  POCKET_INBOX_FULL = -3,
  POCKET_INBOX_NO_MEMORY = -4,
} pocket_inbox_result;

/* `capacity` messages, publications of at most `text_max` bytes. */
bool pocket_inbox_init(pocket_inbox *inbox, size_t capacity, size_t text_max);
void pocket_inbox_free(pocket_inbox *inbox);

/* Longest message `push` accepts, in bytes. */
size_t pocket_inbox_message_max(const pocket_inbox *inbox);

/* Copy one message in; it gets the next sequence number. */
pocket_inbox_result pocket_inbox_push(pocket_inbox *inbox, const char *text, size_t length);

/* Drop the messages numbered up to and including `seq` (wrap-around safe). */
void pocket_inbox_ack(pocket_inbox *inbox, uint32_t seq);

/* Write the publication into `out` (NUL-terminated, at most text_max bytes
 * plus the NUL) and clear `dirty`. Returns its length; 0 when the inbox is
 * empty. `out_size` must be at least text_max + 1. */
size_t pocket_inbox_format(pocket_inbox *inbox, char *out, size_t out_size);

/* UTF-16 length of UTF-8 text; false for invalid UTF-8 or a NUL byte. */
bool pocket_inbox_utf16_units(const char *text, size_t length, size_t *units);

#ifdef __cplusplus
}
#endif

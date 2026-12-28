/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
#include "inbox.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* "4294967295|" */
#define SEQ_HEADER_MAX 11u

static size_t decimal_digits(size_t value) {
  size_t digits = 1;
  while (value >= 10) {
    value /= 10;
    digits++;
  }
  return digits;
}

bool pocket_inbox_utf16_units(const char *text, size_t length, size_t *units) {
  const unsigned char *at = (const unsigned char *)text;
  const unsigned char *end = at + length;
  size_t count = 0;
  while (at < end) {
    const unsigned char lead = *at;
    size_t extra;
    uint32_t code;
    if (lead == 0)
      return false;
    if (lead < 0x80) {
      at++;
      count++;
      continue;
    } else if ((lead & 0xE0) == 0xC0) {
      extra = 1;
      code = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
      extra = 2;
      code = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
      extra = 3;
      code = lead & 0x07;
    } else {
      return false;
    }
    if ((size_t)(end - at) <= extra)
      return false;
    for (size_t i = 1; i <= extra; i++) {
      if ((at[i] & 0xC0) != 0x80)
        return false;
      code = (code << 6) | (at[i] & 0x3F);
    }
    /* Overlong forms, surrogates and values past U+10FFFF. */
    if ((extra == 1 && code < 0x80) || (extra == 2 && code < 0x800) ||
        (extra == 3 && (code < 0x10000 || code > 0x10FFFF)) ||
        (code >= 0xD800 && code <= 0xDFFF))
      return false;
    count += code >= 0x10000 ? 2 : 1;
    at += extra + 1;
  }
  *units = count;
  return true;
}

bool pocket_inbox_init(pocket_inbox *inbox, size_t capacity, size_t text_max) {
  memset(inbox, 0, sizeof(*inbox));
  if (!capacity || text_max <= SEQ_HEADER_MAX + 2)
    return false;
  inbox->messages = calloc(capacity, sizeof(pocket_inbox_message));
  if (!inbox->messages)
    return false;
  inbox->capacity = capacity;
  inbox->text_max = text_max;
  inbox->next_seq = 1;
  return true;
}

void pocket_inbox_free(pocket_inbox *inbox) {
  if (inbox->messages)
    for (size_t i = 0; i < inbox->count; i++)
      free(inbox->messages[(inbox->head + i) % inbox->capacity].text);
  free(inbox->messages);
  memset(inbox, 0, sizeof(*inbox));
}

size_t pocket_inbox_message_max(const pocket_inbox *inbox) {
  /* A message alone after the longest header: "<seq>|<units>:<text>", with
   * units <= bytes, so its digits are at most those of the byte length. */
  size_t room = inbox->text_max - SEQ_HEADER_MAX;
  size_t max = room - 2; /* ":" and one digit */
  while (max && decimal_digits(max) + 1 + max > room)
    max--;
  return max;
}

pocket_inbox_result pocket_inbox_push(pocket_inbox *inbox, const char *text, size_t length) {
  size_t units = 0;
  if (!pocket_inbox_utf16_units(text, length, &units))
    return POCKET_INBOX_INVALID;
  if (length > pocket_inbox_message_max(inbox))
    return POCKET_INBOX_TOO_LONG;
  if (inbox->count == inbox->capacity)
    return POCKET_INBOX_FULL;
  char *copy = malloc(length + 1);
  if (!copy)
    return POCKET_INBOX_NO_MEMORY;
  memcpy(copy, text, length);
  copy[length] = 0;
  pocket_inbox_message *slot = &inbox->messages[(inbox->head + inbox->count) % inbox->capacity];
  *slot = (pocket_inbox_message){.seq = inbox->next_seq++, .length = length, .units = units, .text = copy};
  inbox->count++;
  inbox->dirty = true;
  return POCKET_INBOX_OK;
}

void pocket_inbox_ack(pocket_inbox *inbox, uint32_t seq) {
  while (inbox->count) {
    pocket_inbox_message *first = &inbox->messages[inbox->head];
    if ((int32_t)(seq - first->seq) < 0)
      break;
    free(first->text);
    first->text = NULL;
    inbox->head = (inbox->head + 1) % inbox->capacity;
    inbox->count--;
    inbox->dirty = true;
  }
}

size_t pocket_inbox_format(pocket_inbox *inbox, char *out, size_t out_size) {
  inbox->dirty = false;
  if (!inbox->count || out_size < inbox->text_max + 1) {
    if (out_size)
      out[0] = 0;
    return 0;
  }
  const size_t limit = inbox->text_max;
  int written = snprintf(out, out_size, "%lu|", (unsigned long)inbox->messages[inbox->head].seq);
  size_t at = written > 0 ? (size_t)written : 0;
  for (size_t i = 0; i < inbox->count; i++) {
    const pocket_inbox_message *message = &inbox->messages[(inbox->head + i) % inbox->capacity];
    char prefix[24];
    const int prefix_length = snprintf(prefix, sizeof(prefix), "%lu:", (unsigned long)message->units);
    if (prefix_length <= 0 || at + (size_t)prefix_length + message->length > limit)
      break; /* the rest goes in a later publication, after an ack */
    memcpy(out + at, prefix, (size_t)prefix_length);
    at += (size_t)prefix_length;
    memcpy(out + at, message->text, message->length);
    at += message->length;
  }
  out[at] = 0;
  return at;
}

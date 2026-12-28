// SPDX-License-Identifier: MIT
/* kits/esp-idf/components/pocket_peer/src/inbox.c, run by tests/esp-idf-net.test.ts. */
#include "inbox.h"
#include <stdio.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
int main(void) {
  pocket_inbox in;
  char out[64];
  CHECK(pocket_inbox_init(&in, 3, 40));
  size_t max = pocket_inbox_message_max(&in);
  CHECK(max == 26); /* 40 - "4294967295|" - "26:" */
  CHECK(pocket_inbox_format(&in, out, sizeof(out)) == 0 && out[0] == 0);
  CHECK(pocket_inbox_push(&in, "hi", 2) == POCKET_INBOX_OK);
  CHECK(pocket_inbox_push(&in, "\xc3\xa9\xf0\x9f\x98\x80", 6) == POCKET_INBOX_OK); /* é😀: 3 units */
  CHECK(pocket_inbox_push(&in, "\xc3", 1) == POCKET_INBOX_INVALID);
  CHECK(pocket_inbox_push(&in, "a\0b", 3) == POCKET_INBOX_INVALID);
  CHECK(pocket_inbox_push(&in, "\xed\xa0\x80", 3) == POCKET_INBOX_INVALID); /* surrogate */
  CHECK(pocket_inbox_push(&in, "\xc0\xaf", 2) == POCKET_INBOX_INVALID);     /* overlong */
  char long_text[32];
  memset(long_text, 'x', sizeof(long_text));
  CHECK(pocket_inbox_push(&in, long_text, max + 1) == POCKET_INBOX_TOO_LONG);
  CHECK(in.dirty);
  size_t n = pocket_inbox_format(&in, out, sizeof(out));
  CHECK(!in.dirty);
  CHECK(strcmp(out, "1|2:hi3:\xc3\xa9\xf0\x9f\x98\x80") == 0 && n == strlen(out));
  CHECK(pocket_inbox_push(&in, long_text, 24) == POCKET_INBOX_OK);
  CHECK(pocket_inbox_push(&in, "z", 1) == POCKET_INBOX_FULL);
  /* 1|2:hi3:..(6 bytes) = 16 bytes; the 24-byte message (27 with its prefix) does not fit 40. */
  n = pocket_inbox_format(&in, out, sizeof(out));
  CHECK(n <= 40 && strncmp(out, "1|2:hi3:", 8) == 0 && strchr(out, 'x') == NULL);
  pocket_inbox_ack(&in, 2);
  n = pocket_inbox_format(&in, out, sizeof(out));
  CHECK(strncmp(out, "3|24:xxxx", 9) == 0 && n == 2 + 3 + 24);
  pocket_inbox_ack(&in, 1); /* stale ack: no effect */
  CHECK(in.count == 1);
  pocket_inbox_ack(&in, 3);
  CHECK(in.count == 0 && pocket_inbox_format(&in, out, sizeof(out)) == 0);
  CHECK(pocket_inbox_push(&in, "next", 4) == POCKET_INBOX_OK);
  pocket_inbox_format(&in, out, sizeof(out));
  CHECK(strcmp(out, "4|4:next") == 0);
  pocket_inbox_free(&in);
  return 0;
}

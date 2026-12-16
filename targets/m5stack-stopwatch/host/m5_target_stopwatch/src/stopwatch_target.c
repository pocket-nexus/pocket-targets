/* SPDX-License-Identifier: MIT */
#include "m5_target/stopwatch.h"

static m5_stopwatch_handles_t *s_handles;

void m5_target_stopwatch_set_handles(m5_stopwatch_handles_t *handles) {
  s_handles = handles;
}

m5_stopwatch_handles_t *m5_target_stopwatch_handles(void) { return s_handles; }

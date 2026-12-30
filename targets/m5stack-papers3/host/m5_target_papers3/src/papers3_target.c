/* SPDX-License-Identifier: MIT */
#include "m5_target/papers3.h"

static m5_papers3_handles_t *s_handles;
static m5_papers3_epd_display_t *s_display;

void m5_target_papers3_set_handles(m5_papers3_handles_t *handles) {
  s_handles = handles;
}

m5_papers3_handles_t *m5_target_papers3_handles(void) { return s_handles; }

void m5_target_papers3_set_display(m5_papers3_epd_display_t *display) {
  s_display = display;
}

m5_papers3_epd_display_t *m5_target_papers3_display(void) { return s_display; }

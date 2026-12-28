/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdint.h>

/* Keys A and B as POCKET_BTN_LEFT and POCKET_BTN_RIGHT. The BSP sets their
 * pins up as inputs with pull-ups; a pressed key reads low. */
uint32_t orbs_keys_buttons(void *context);

/* SPDX-License-Identifier: MIT */
#include "orbs_keys.h"
#include "driver/gpio.h"
#include "m5_stopwatch/bsp.h"
#include "pocket_spec.h"

uint32_t orbs_keys_buttons(void *context) {
  (void)context;
  uint32_t buttons = 0;
  if (gpio_get_level(M5_STOPWATCH_PIN_BUTTON_A) == 0)
    buttons |= POCKET_BTN_LEFT;
  if (gpio_get_level(M5_STOPWATCH_PIN_BUTTON_B) == 0)
    buttons |= POCKET_BTN_RIGHT;
  return buttons;
}

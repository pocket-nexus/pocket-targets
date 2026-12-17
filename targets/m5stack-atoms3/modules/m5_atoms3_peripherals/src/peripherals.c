/* SPDX-License-Identifier: MIT */
#include "m5_atoms3_peripherals.h"
#include "atoms3_device.h"

static atoms3_device_t s_device;

void m5_atoms3_peripherals_init(void) {
  ESP_ERROR_CHECK(atoms3_device_init(&s_device));
}

uint32_t m5_atoms3_peripherals_buttons(void *context) {
  (void)context;
  return atoms3_device_buttons(&s_device);
}

void m5_atoms3_peripherals_before_frame(void *context) {
  (void)context;
  atoms3_device_before_frame(&s_device);
}

void m5_atoms3_peripherals_on_request(void *context,
                                      const pocket_app_request *request) {
  (void)context;
  atoms3_device_request(&s_device, request);
}

/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Power latch (GPIO7, high = on), key (GPIO6, active low, pull-up), battery
 * on ADC1 channel 7 (GPIO8, 12 dB attenuation, divider x3) and USB 5 V
 * detect (GPIO14, no pull). The level is linear from 3000 to 4280 mV, the
 * mapping of the SDGOODS launcher (sdgoods_cc.c); readings at or below
 * 300 mV are treated as no reading.
 *
 * GPIO14 as USB detect comes from the kit's sugarat-star-drop board_pins.h
 * (measured 2026-11-25); other SDGOODS revisions leave the pin unassigned.
 */
#include "board.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"

#define BATTERY_MV_MIN 3000
#define BATTERY_MV_MAX 4280

static const char *TAG = "sugarat_round_power";
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;

esp_err_t sugarat_round_power_init(void) {
  const gpio_config_t latch = {.pin_bit_mask = 1ULL << SUGARAT_ROUND_PIN_POWER_LATCH,
                               .mode = GPIO_MODE_OUTPUT};
  ESP_RETURN_ON_ERROR(gpio_config(&latch), TAG, "latch");
  gpio_set_level(SUGARAT_ROUND_PIN_POWER_LATCH, 1);

  const gpio_config_t key = {.pin_bit_mask = 1ULL << SUGARAT_ROUND_PIN_KEY,
                             .mode = GPIO_MODE_INPUT,
                             .pull_up_en = GPIO_PULLUP_ENABLE};
  ESP_RETURN_ON_ERROR(gpio_config(&key), TAG, "key");
  const gpio_config_t usb = {.pin_bit_mask = 1ULL << SUGARAT_ROUND_PIN_USB_DETECT,
                             .mode = GPIO_MODE_INPUT};
  ESP_RETURN_ON_ERROR(gpio_config(&usb), TAG, "USB detect");

  const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
  ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit, &s_adc), TAG, "ADC unit");
  const adc_oneshot_chan_cfg_t chan = {.atten = ADC_ATTEN_DB_12,
                                       .bitwidth = ADC_BITWIDTH_DEFAULT};
  ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(s_adc, ADC_CHANNEL_7, &chan),
                      TAG, "ADC channel");
  const adc_cali_curve_fitting_config_t cali = {.unit_id = ADC_UNIT_1,
                                                .chan = ADC_CHANNEL_7,
                                                .atten = ADC_ATTEN_DB_12,
                                                .bitwidth =
                                                    ADC_BITWIDTH_DEFAULT};
  if (adc_cali_create_scheme_curve_fitting(&cali, &s_cali) != ESP_OK)
    s_cali = NULL; /* uncalibrated: raw x 3300 / 4095 */
  return ESP_OK;
}

bool sugarat_round_key_pressed(void) { return gpio_get_level(SUGARAT_ROUND_PIN_KEY) == 0; }

esp_err_t sugarat_round_battery_read(sugarat_round_battery_t *out) {
  ESP_RETURN_ON_FALSE(out, ESP_ERR_INVALID_ARG, TAG, "out");
  ESP_RETURN_ON_FALSE(s_adc, ESP_ERR_INVALID_STATE, TAG, "not initialised");
  int raw = 0, mv = 0;
  ESP_RETURN_ON_ERROR(adc_oneshot_read(s_adc, ADC_CHANNEL_7, &raw), TAG,
                      "ADC read");
  if (!s_cali || adc_cali_raw_to_voltage(s_cali, raw, &mv) != ESP_OK)
    mv = raw * 3300 / 4095;
  const int battery = mv * 3;
  out->battery_mv = (uint16_t)battery;
  if (battery <= 300 || battery <= BATTERY_MV_MIN)
    out->level = 0;
  else if (battery >= BATTERY_MV_MAX)
    out->level = 100;
  else
    out->level = (uint8_t)((battery - BATTERY_MV_MIN) * 100 /
                           (BATTERY_MV_MAX - BATTERY_MV_MIN));
  out->usb_power = gpio_get_level(SUGARAT_ROUND_PIN_USB_DETECT) != 0;
  return ESP_OK;
}

void sugarat_round_power_off(void) { gpio_set_level(SUGARAT_ROUND_PIN_POWER_LATCH, 0); }

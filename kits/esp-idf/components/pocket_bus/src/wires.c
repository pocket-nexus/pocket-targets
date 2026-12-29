/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
#include "wires.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "pocket_bus";

#define PORTS_MAX 8
#define NAME_MAX_LENGTH 8
#define JSON_PER_PORT 160
#define TIMEOUT_MAX_MS 2000

typedef enum { WIRE_FREE, WIRE_INPUT, WIRE_OUTPUT, WIRE_ADC, WIRE_PWM, WIRE_PIXELS } wire_use;

typedef struct {
  gpio_num_t pin;
  wire_use use;
  uint8_t level; /* WIRE_OUTPUT */
  bool can_drive, can_measure;
  adc_unit_t unit;
  adc_channel_t channel;
} wire;

typedef struct {
  char name[NAME_MAX_LENGTH];
  wire wires[2]; /* yellow (SDA), white (SCL) */
} port;

static port ports[PORTS_MAX];
static int port_count;

/* ---- I2C: one controller, on the port that used it last ---------------- */

static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t i2c_device;
static uint16_t i2c_address;
static int i2c_port = -1;

static void i2c_release(void) {
  if (i2c_device)
    i2c_master_bus_rm_device(i2c_device);
  if (i2c_bus)
    i2c_del_master_bus(i2c_bus);
  i2c_device = NULL;
  i2c_bus = NULL;
  i2c_port = -1;
}

static int status_of(esp_err_t err) {
  switch (err) {
  case ESP_OK:
    return BUS_OK;
  case ESP_ERR_TIMEOUT:
    return BUS_TIMEOUT;
  case ESP_ERR_NOT_FOUND: /* i2c_master_probe */
  case ESP_ERR_INVALID_RESPONSE:
  case ESP_ERR_INVALID_STATE: /* transmit without an acknowledge */
    return BUS_NACK;
  case ESP_ERR_NO_MEM:
    return BUS_BUSY;
  default:
    return BUS_INVALID;
  }
}

static void wire_release(wire *w);

static int i2c_claim(int index) {
  if (i2c_port == index)
    return BUS_OK;
  port *p = &ports[index];
  if (!p->wires[0].can_drive || !p->wires[1].can_drive)
    return BUS_UNSUPPORTED;
  i2c_release();
  wire_release(&p->wires[0]);
  wire_release(&p->wires[1]);
  const i2c_master_bus_config_t config = {
      .i2c_port = -1,
      .sda_io_num = p->wires[0].pin,
      .scl_io_num = p->wires[1].pin,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = 7,
      /* The units have pull-ups; without a unit the lines still rest high. */
      .flags.enable_internal_pullup = true,
  };
  esp_err_t err = i2c_new_master_bus(&config, &i2c_bus);
  if (err == ESP_OK) {
    i2c_address = 0x08;
    const i2c_device_config_t device = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = i2c_address,
        .scl_speed_hz = CONFIG_POCKET_BUS_I2C_HZ,
        .scl_wait_us = 10000,
    };
    err = i2c_master_bus_add_device(i2c_bus, &device, &i2c_device);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "I2C on port %s: %s", p->name, esp_err_to_name(err));
    i2c_release();
    return BUS_BUSY;
  }
  i2c_port = index;
  return BUS_OK;
}

static int clamp_timeout(unsigned ms) {
  return (int)(ms < 1 ? 1 : ms > TIMEOUT_MAX_MS ? TIMEOUT_MAX_MS : ms);
}

static int run_script(int index, const uint8_t *payload, size_t length,
                      uint8_t **out, size_t *out_length) {
  if (length < 5 || payload[1] != 1 || payload[0] > 0x7f || payload[2] == 0)
    return BUS_INVALID;
  const uint8_t steps = payload[2];
  const int timeout = clamp_timeout(payload[3] | payload[4] << 8);

  /* The whole script is checked before the first step goes out. */
  size_t at = 5, to_read = 0;
  for (int i = 0; i < steps; i++) {
    if (at + 4 > length)
      return BUS_INVALID;
    const size_t count = payload[at + 2] | payload[at + 3] << 8;
    const uint8_t op = payload[at];
    at += 4;
    if (op == 2) {
      if (count > length - at)
        return BUS_INVALID;
      at += count;
    } else if ((op == 1 || op == 3) && count) {
      to_read += count;
    } else {
      return BUS_INVALID;
    }
  }
  if (at != length || to_read > BUS_DATA_MAX)
    return BUS_INVALID;

  const int claimed = i2c_claim(index);
  if (claimed != BUS_OK)
    return claimed;
  if (payload[0] != i2c_address) {
    const esp_err_t err =
        i2c_master_device_change_address(i2c_device, payload[0], timeout);
    if (err != ESP_OK)
      return status_of(err);
    i2c_address = payload[0];
  }
  uint8_t *data = to_read ? malloc(to_read) : NULL;
  if (to_read && !data)
    return BUS_BUSY;

  esp_err_t err = ESP_OK;
  size_t have = 0;
  at = 5;
  for (int i = 0; err == ESP_OK && i < steps; i++) {
    const uint8_t op = payload[at];
    const size_t count = payload[at + 2] | payload[at + 3] << 8;
    const uint8_t *reg = &payload[at + 1];
    at += 4;
    if (op == 1) {
      err = i2c_master_transmit_receive(i2c_device, reg, 1, data + have, count,
                                        timeout);
      have += count;
    } else if (op == 3) {
      err = i2c_master_receive(i2c_device, data + have, count, timeout);
      have += count;
    } else {
      i2c_master_transmit_multi_buffer_info_t parts[2] = {
          {.write_buffer = reg, .buffer_size = 1},
          {.write_buffer = &payload[at], .buffer_size = count},
      };
      err = i2c_master_multi_buffer_transmit(i2c_device, parts, count ? 2 : 1,
                                             timeout);
      at += count;
    }
  }
  if (err != ESP_OK) {
    free(data);
    return status_of(err);
  }
  *out = data;
  *out_length = to_read;
  return BUS_OK;
}

static int run_probe(int index, const uint8_t *payload, size_t length) {
  if (length != 3 || payload[0] > 0x7f)
    return BUS_INVALID;
  const int claimed = i2c_claim(index);
  if (claimed != BUS_OK)
    return claimed;
  return status_of(i2c_master_probe(i2c_bus, payload[0],
                                    clamp_timeout(payload[1] | payload[2] << 8)));
}

/* ---- PWM --------------------------------------------------------------- */

/* The boards' backlights hold timer 0 and channel 1, or timer 3 and channel
 * 7: these are free on all of them. */
static struct {
  const ledc_timer_t timer;
  const ledc_channel_t channel;
  wire *owner;
} pwm_slots[] = {{LEDC_TIMER_1, LEDC_CHANNEL_4, NULL},
                 {LEDC_TIMER_2, LEDC_CHANNEL_5, NULL}};
#define PWM_SLOTS (sizeof(pwm_slots) / sizeof(pwm_slots[0]))
#define PWM_CLOCK_HZ 80000000U
#define PWM_BITS_MAX 14U
#define PWM_HZ_MAX 1000000U
#define PWM_WIDE_BELOW_HZ 10U

static int pwm_slot(const wire *w) {
  for (size_t i = 0; i < PWM_SLOTS; i++)
    if (pwm_slots[i].owner == w)
      return (int)i;
  return -1;
}

/* ---- WS2812 ------------------------------------------------------------- */

#define PIXEL_TICK_HZ 10000000U /* 0.1 us */
#if CONFIG_IDF_TARGET_ESP32
#define PIXEL_SYMBOLS 64
#else
#define PIXEL_SYMBOLS 48
#endif
#define PIXEL_LATCH_US 300

static struct {
  rmt_channel_handle_t channel;
  rmt_encoder_handle_t encoder;
  wire *owner;
} pixels;

static void pixels_release(void) {
  if (pixels.channel) {
    rmt_disable(pixels.channel);
    rmt_del_channel(pixels.channel);
  }
  if (pixels.encoder)
    rmt_del_encoder(pixels.encoder);
  pixels.channel = NULL;
  pixels.encoder = NULL;
  if (pixels.owner)
    pixels.owner->use = WIRE_FREE;
  pixels.owner = NULL;
}

/* ---- wires ---------------------------------------------------------------- */

static void wire_release(wire *w) {
  if (w->use == WIRE_PWM) {
    const int slot = pwm_slot(w);
    if (slot >= 0) {
      ledc_stop(LEDC_LOW_SPEED_MODE, pwm_slots[slot].channel, 0);
      pwm_slots[slot].owner = NULL;
    }
  } else if (w->use == WIRE_PIXELS) {
    pixels_release();
  }
  if (w->use != WIRE_FREE)
    gpio_reset_pin(w->pin);
  w->use = WIRE_FREE;
}

/* Takes the wire from I2C, or from another use. */
static void wire_claim(int index, wire *w, wire_use use) {
  if (i2c_port == index)
    i2c_release();
  if (w->use != use)
    wire_release(w);
}

static esp_err_t wire_output(int index, wire *w, uint8_t level) {
  wire_claim(index, w, WIRE_OUTPUT);
  gpio_set_level(w->pin, level);
  if (w->use != WIRE_OUTPUT) {
    const gpio_config_t config = {.pin_bit_mask = 1ULL << w->pin,
                                  .mode = GPIO_MODE_INPUT_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&config), TAG, "output");
  }
  w->use = WIRE_OUTPUT;
  w->level = level;
  return ESP_OK;
}

static esp_err_t wire_input(int index, wire *w, uint8_t pull) {
  wire_claim(index, w, WIRE_INPUT);
  const gpio_config_t config = {.pin_bit_mask = 1ULL << w->pin,
                                .mode = GPIO_MODE_INPUT,
                                .pull_up_en = pull == 1,
                                .pull_down_en = pull == 2};
  ESP_RETURN_ON_ERROR(gpio_config(&config), TAG, "input");
  w->use = WIRE_INPUT;
  return ESP_OK;
}

static int run_pwm(int index, wire *w, uint32_t hz, uint16_t duty) {
  if (!w->can_drive)
    return BUS_UNSUPPORTED;
  if (hz == 0)
    return status_of(wire_output(index, w, 0));
  if (hz > PWM_HZ_MAX)
    return BUS_INVALID;
  uint32_t bits = ledc_find_suitable_duty_resolution(PWM_CLOCK_HZ, hz);
  if (bits == 0)
    return BUS_INVALID; /* slower than the timer can count */
  /* One bit less than the timer has, where it is not needed: at its widest
   * resolution the channel cannot stay high for the whole period. */
  if (bits > PWM_BITS_MAX)
    bits = PWM_BITS_MAX;
  if (bits == PWM_BITS_MAX && hz >= PWM_WIDE_BELOW_HZ)
    bits--;

  wire_claim(index, w, WIRE_PWM);
  int slot = pwm_slot(w);
  if (slot < 0)
    slot = pwm_slot(NULL);
  if (slot < 0)
    return BUS_BUSY;
  const uint32_t full = 1U << bits;
  uint32_t count = (uint32_t)(((uint64_t)duty * full + 32767U) / 65535U);
  if (bits == PWM_BITS_MAX && count == full)
    count = full - 1;
  const ledc_timer_config_t timer = {
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .duty_resolution = (ledc_timer_bit_t)bits,
      .timer_num = pwm_slots[slot].timer,
      .freq_hz = hz,
      .clk_cfg = LEDC_AUTO_CLK,
  };
  esp_err_t err = ledc_timer_config(&timer);
  if (err == ESP_OK && w->use == WIRE_PWM) {
    err = ledc_set_duty(LEDC_LOW_SPEED_MODE, pwm_slots[slot].channel, count);
    if (err == ESP_OK)
      err = ledc_update_duty(LEDC_LOW_SPEED_MODE, pwm_slots[slot].channel);
  } else if (err == ESP_OK) {
    const ledc_channel_config_t channel = {
        .gpio_num = w->pin,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = pwm_slots[slot].channel,
        .timer_sel = pwm_slots[slot].timer,
        .duty = count,
    };
    err = ledc_channel_config(&channel);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "PWM %u Hz: %s", (unsigned)hz, esp_err_to_name(err));
    return BUS_INVALID;
  }
  pwm_slots[slot].owner = w;
  w->use = WIRE_PWM;
  return BUS_OK;
}

static int run_pixels(int index, wire *w, const uint8_t *data, size_t length) {
  if (!w->can_drive)
    return BUS_UNSUPPORTED;
  if (!length || length > BUS_DATA_MAX)
    return BUS_INVALID;
  wire_claim(index, w, WIRE_PIXELS);
  esp_err_t err = ESP_OK;
  if (w->use != WIRE_PIXELS) {
    pixels_release(); /* another wire's */
    const rmt_tx_channel_config_t channel = {
        .gpio_num = w->pin,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = PIXEL_TICK_HZ,
        .mem_block_symbols = PIXEL_SYMBOLS,
        .trans_queue_depth = 1,
    };
    /* WS2812C, SK6812: 0 is 0.3 us high and 0.9 low, 1 the reverse. */
    const rmt_bytes_encoder_config_t encoder = {
        .bit0 = {.level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9},
        .bit1 = {.level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3},
        .flags.msb_first = 1,
    };
    err = rmt_new_tx_channel(&channel, &pixels.channel);
    if (err == ESP_OK)
      err = rmt_new_bytes_encoder(&encoder, &pixels.encoder);
    if (err == ESP_OK)
      err = rmt_enable(pixels.channel);
    w->use = WIRE_PIXELS;
    pixels.owner = w;
  }
  const rmt_transmit_config_t once = {.loop_count = 0};
  if (err == ESP_OK)
    err = rmt_transmit(pixels.channel, pixels.encoder, data, length, &once);
  if (err == ESP_OK)
    err = rmt_tx_wait_all_done(pixels.channel, 1000);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "pixels: %s", esp_err_to_name(err));
    wire_release(w);
    return err == ESP_ERR_TIMEOUT ? BUS_TIMEOUT : BUS_BUSY;
  }
  esp_rom_delay_us(PIXEL_LATCH_US);
  return BUS_OK;
}

/* ---- ADC ----------------------------------------------------------------- */

static adc_oneshot_unit_handle_t adc_units[2];

static esp_err_t measure(const wire *w, int *millivolts) {
  adc_oneshot_unit_handle_t *unit = &adc_units[w->unit == ADC_UNIT_2];
  if (!*unit) {
    const adc_oneshot_unit_init_cfg_t config = {.unit_id = w->unit};
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&config, unit), TAG, "ADC unit");
  }
  const adc_oneshot_chan_cfg_t channel = {.atten = ADC_ATTEN_DB_12,
                                          .bitwidth = ADC_BITWIDTH_DEFAULT};
  ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(*unit, w->channel, &channel),
                      TAG, "ADC channel");
  adc_cali_handle_t scale = NULL;
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
  const adc_cali_curve_fitting_config_t curve = {
      .unit_id = w->unit,
      .chan = w->channel,
      .atten = ADC_ATTEN_DB_12,
      .bitwidth = ADC_BITWIDTH_DEFAULT,
  };
  if (adc_cali_create_scheme_curve_fitting(&curve, &scale) != ESP_OK)
    scale = NULL;
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
  const adc_cali_line_fitting_config_t line = {
      .unit_id = w->unit,
      .atten = ADC_ATTEN_DB_12,
      .bitwidth = ADC_BITWIDTH_DEFAULT,
  };
  if (adc_cali_create_scheme_line_fitting(&line, &scale) != ESP_OK)
    scale = NULL;
#endif
  /* The mean of a few readings: one alone scatters by some ten millivolts. */
  enum { READINGS = 8 };
  int sum = 0;
  esp_err_t err = ESP_OK;
  for (int i = 0; err == ESP_OK && i < READINGS; i++) {
    int raw = 0;
    err = adc_oneshot_read(*unit, w->channel, &raw);
    sum += raw;
  }
  const int raw = sum / READINGS;
  if (err == ESP_OK && scale)
    err = adc_cali_raw_to_voltage(scale, raw, millivolts);
  else if (err == ESP_OK) /* a chip without calibration in its fuses */
    *millivolts = raw * 3100 / 4095;
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
  if (scale)
    adc_cali_delete_scheme_curve_fitting(scale);
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
  if (scale)
    adc_cali_delete_scheme_line_fitting(scale);
#endif
  return err;
}

static int run_adc(int index, wire *w, uint8_t **out, size_t *out_length) {
  if (!w->can_measure)
    return BUS_UNSUPPORTED;
  wire_claim(index, w, WIRE_ADC);
  w->use = WIRE_ADC;
  int millivolts = 0;
  const esp_err_t err = measure(w, &millivolts);
  if (err != ESP_OK)
    return err == ESP_ERR_TIMEOUT ? BUS_TIMEOUT : BUS_INVALID;
  uint8_t *data = malloc(2);
  if (!data)
    return BUS_BUSY;
  if (millivolts < 0)
    millivolts = 0;
  data[0] = (uint8_t)millivolts;
  data[1] = (uint8_t)(millivolts >> 8);
  *out = data;
  *out_length = 2;
  return BUS_OK;
}

/* ---- transactions ----------------------------------------------------------- */

int wires_run(int index, uint8_t op, const uint8_t *payload, size_t length,
              uint8_t **out, size_t *out_length) {
  *out = NULL;
  *out_length = 0;
  if (op == BUS_OP_I2C)
    return run_script(index, payload, length, out, out_length);
  if (op == BUS_OP_PROBE)
    return run_probe(index, payload, length);
  if (op == BUS_OP_TONE)
    return length == 4 ? BUS_UNSUPPORTED : BUS_INVALID;
  if (length < 1 || payload[0] > 1)
    return BUS_INVALID;
  wire *w = &ports[index].wires[payload[0]];
  switch (op) {
  case BUS_OP_MODE:
    if (length != 2 || payload[1] > 3)
      return BUS_INVALID;
    if (payload[1] < 3)
      return status_of(wire_input(index, w, payload[1]));
    return w->can_drive ? status_of(wire_output(index, w, 0)) : BUS_UNSUPPORTED;
  case BUS_OP_READ: {
    if (length != 1)
      return BUS_INVALID;
    if (w->use != WIRE_INPUT && w->use != WIRE_OUTPUT) {
      const esp_err_t err = wire_input(index, w, 0);
      if (err != ESP_OK)
        return status_of(err);
    }
    uint8_t *data = malloc(1);
    if (!data)
      return BUS_BUSY;
    data[0] = w->use == WIRE_OUTPUT ? w->level
                                    : (uint8_t)(gpio_get_level(w->pin) != 0);
    *out = data;
    *out_length = 1;
    return BUS_OK;
  }
  case BUS_OP_WRITE:
    if (length != 2 || payload[1] > 1)
      return BUS_INVALID;
    return w->can_drive ? status_of(wire_output(index, w, payload[1]))
                        : BUS_UNSUPPORTED;
  case BUS_OP_ADC:
    return length == 1 ? run_adc(index, w, out, out_length) : BUS_INVALID;
  case BUS_OP_PWM:
    if (length != 7)
      return BUS_INVALID;
    return run_pwm(index, w,
                   payload[1] | (uint32_t)payload[2] << 8 |
                       (uint32_t)payload[3] << 16 | (uint32_t)payload[4] << 24,
                   (uint16_t)(payload[5] | payload[6] << 8));
  case BUS_OP_PIXELS:
    return run_pixels(index, w, payload + 1, length - 1);
  default:
    return BUS_INVALID;
  }
}

/* ---- the port list ------------------------------------------------------------ */

static void wire_init(wire *w, int pin) {
  *w = (wire){.pin = (gpio_num_t)pin,
              .can_drive = GPIO_IS_VALID_OUTPUT_GPIO(pin)};
  w->can_measure = adc_oneshot_io_to_channel(pin, &w->unit, &w->channel) == ESP_OK;
}

static int describe(const wire *w, bool i2c, char *out, size_t room) {
  return snprintf(out, room, "[%s\"gpio\"%s%s]", i2c ? "\"i2c\"," : "",
                  w->can_measure ? ",\"adc\"" : "",
                  w->can_drive ? ",\"pwm\",\"pixels\"" : "");
}

const char *wires_init(const char *list) {
  esp_log_level_set("i2c.master", ESP_LOG_NONE); /* NACKs are answers here */
  while (*list && port_count < PORTS_MAX) {
    char name[NAME_MAX_LENGTH];
    int yellow = -1, white = -1, used = 0;
    if (sscanf(list, "%7[^:]:%d,%d%n", name, &yellow, &white, &used) != 3 ||
        !GPIO_IS_VALID_GPIO(yellow) || !GPIO_IS_VALID_GPIO(white)) {
      ESP_LOGE(TAG, "port list: %s", list);
      break;
    }
    port *p = &ports[port_count++];
    strlcpy(p->name, name, sizeof(p->name));
    wire_init(&p->wires[0], yellow);
    wire_init(&p->wires[1], white);
    list += used;
    if (*list == ';')
      list++;
  }

  const size_t size = (size_t)port_count * JSON_PER_PORT + 3;
  char *json = malloc(size);
  if (!json)
    return "[]";
  size_t at = (size_t)snprintf(json, size, "[");
  for (int i = 0; i < port_count; i++) {
    const wire *w = ports[i].wires;
    const bool i2c = w[0].can_drive && w[1].can_drive;
    char yellow[64], white[64];
    describe(&w[0], i2c, yellow, sizeof(yellow));
    describe(&w[1], i2c, white, sizeof(white));
    at += (size_t)snprintf(json + at, size - at,
                           "%s{\"name\":\"%s\",\"yellow\":%s,\"white\":%s}",
                           i ? "," : "", ports[i].name, yellow, white);
  }
  snprintf(json + at, size - at, "]");
  return json;
}

int wires_port(const char *name) {
  for (int i = 0; i < port_count; i++)
    if (!strcmp(ports[i].name, name))
      return i;
  return -1;
}

/* SPDX-License-Identifier: MIT */
/* The parts of ESP-IDF that pocket_bus/src/wires.c calls, for a run on the
 * computer: every call is written to `calls`, and I2C answers from a script. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_NOT_FOUND = 0x105, ESP_ERR_TIMEOUT = 0x107, ESP_ERR_INVALID_RESPONSE = 0x108 };
#define ESP_RETURN_ON_ERROR(x, tag, ...) do { (void)(tag); const esp_err_t e_ = (x); if (e_) return e_; } while (0)
#define ESP_LOGE(tag, ...) (void)(tag)
#define ESP_LOG_NONE 0
#define esp_log_level_set(tag, level) (void)0
#define esp_err_to_name(e) "error"
#define esp_rom_delay_us(us) (void)0
#define CONFIG_POCKET_BUS_I2C_HZ 100000

extern char calls[4096];
extern esp_err_t i2c_result;
#define CALL(...) snprintf(calls + strlen(calls), sizeof(calls) - strlen(calls), __VA_ARGS__)

/* GPIO 40 and up are inputs only; 0 to 20 have an ADC channel. */
typedef int gpio_num_t;
#define GPIO_IS_VALID_GPIO(p) ((p) >= 0 && (p) < 49)
#define GPIO_IS_VALID_OUTPUT_GPIO(p) ((p) >= 0 && (p) < 40)
enum { GPIO_MODE_INPUT = 1, GPIO_MODE_INPUT_OUTPUT = 3 };
typedef struct { uint64_t pin_bit_mask; int mode; int pull_up_en, pull_down_en; } gpio_config_t;
static inline esp_err_t gpio_config(const gpio_config_t *c) { CALL("gpio(%d) ", c->mode); return 0; }
static inline esp_err_t gpio_reset_pin(int p) { CALL("reset(%d) ", p); return 0; }
static inline esp_err_t gpio_set_level(int p, uint32_t l) { CALL("set(%d,%d) ", p, (int)l); return 0; }
static inline int gpio_get_level(int p) { return p & 1; }

typedef struct fake_bus *i2c_master_bus_handle_t;
typedef struct fake_dev *i2c_master_dev_handle_t;
enum { I2C_CLK_SRC_DEFAULT, I2C_ADDR_BIT_LEN_7 = 0 };
typedef struct { int i2c_port, sda_io_num, scl_io_num, clk_source, glitch_ignore_cnt; struct { int enable_internal_pullup; } flags; } i2c_master_bus_config_t;
typedef struct { int dev_addr_length, device_address; unsigned scl_speed_hz, scl_wait_us; } i2c_device_config_t;
typedef struct { const uint8_t *write_buffer; size_t buffer_size; } i2c_master_transmit_multi_buffer_info_t;
static inline esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *c, i2c_master_bus_handle_t *b) { CALL("bus(%d,%d) ", c->sda_io_num, c->scl_io_num); *b = (void *)1; return 0; }
static inline esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t b) { (void)b; CALL("nobus "); return 0; }
static inline esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t b, const i2c_device_config_t *c, i2c_master_dev_handle_t *d) { (void)b; (void)c; *d = (void *)1; return 0; }
static inline esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t d) { (void)d; return 0; }
static inline esp_err_t i2c_master_device_change_address(i2c_master_dev_handle_t d, uint16_t a, int t) { (void)d; (void)t; CALL("to(%02x) ", a); return 0; }
static inline esp_err_t i2c_master_probe(i2c_master_bus_handle_t b, uint16_t a, int t) { (void)b; CALL("probe(%02x,%d) ", a, t); return i2c_result; }
static inline esp_err_t i2c_master_receive(i2c_master_dev_handle_t d, uint8_t *o, size_t n, int t) { (void)d; (void)t; CALL("R%d ", (int)n); memset(o, 0xb0, n); return i2c_result; }
static inline esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t d, const uint8_t *w, size_t wn, uint8_t *o, size_t n, int t) { (void)d; (void)t; (void)wn; CALL("W%02x,R%d ", w[0], (int)n); memset(o, w[0], n); return i2c_result; }
static inline esp_err_t i2c_master_multi_buffer_transmit(i2c_master_dev_handle_t d, i2c_master_transmit_multi_buffer_info_t *p, size_t n, int t) {
  (void)d; (void)t; CALL("W");
  for (size_t i = 0; i < n; i++) for (size_t j = 0; j < p[i].buffer_size; j++) CALL("%02x", p[i].write_buffer[j]);
  CALL(" "); return i2c_result;
}

typedef enum { LEDC_TIMER_1 = 1, LEDC_TIMER_2 } ledc_timer_t;
typedef enum { LEDC_CHANNEL_4 = 4, LEDC_CHANNEL_5 } ledc_channel_t;
typedef int ledc_timer_bit_t;
enum { LEDC_LOW_SPEED_MODE, LEDC_AUTO_CLK = 0 };
typedef struct { int speed_mode, duty_resolution, timer_num; uint32_t freq_hz; int clk_cfg; } ledc_timer_config_t;
typedef struct { int gpio_num, speed_mode, channel, timer_sel; uint32_t duty; } ledc_channel_config_t;
static inline uint32_t ledc_find_suitable_duty_resolution(uint32_t clock, uint32_t hz) { uint32_t div = clock / hz, bits = 0; while (bits < 14 && (div >> (bits + 1))) bits++; return div >> bits >= 1024 ? 0 : bits; }
static inline esp_err_t ledc_timer_config(const ledc_timer_config_t *c) { CALL("timer%d(%u,%d) ", c->timer_num, (unsigned)c->freq_hz, c->duty_resolution); return 0; }
static inline esp_err_t ledc_channel_config(const ledc_channel_config_t *c) { CALL("pwm%d(%d,%u) ", c->channel, c->gpio_num, (unsigned)c->duty); return 0; }
static inline esp_err_t ledc_set_duty(int m, int c, uint32_t d) { (void)m; CALL("duty%d(%u) ", c, (unsigned)d); return 0; }
static inline esp_err_t ledc_update_duty(int m, int c) { (void)m; (void)c; return 0; }
static inline esp_err_t ledc_stop(int m, int c, uint32_t l) { (void)m; (void)l; CALL("stop%d ", c); return 0; }

typedef struct fake_channel *rmt_channel_handle_t;
typedef struct fake_encoder *rmt_encoder_handle_t;
enum { RMT_CLK_SRC_DEFAULT };
typedef struct { int gpio_num, clk_src; uint32_t resolution_hz; size_t mem_block_symbols, trans_queue_depth; } rmt_tx_channel_config_t;
typedef struct { struct { unsigned level0, duration0, level1, duration1; } bit0, bit1; struct { int msb_first; } flags; } rmt_bytes_encoder_config_t;
typedef struct { int loop_count; } rmt_transmit_config_t;
static inline esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *c, rmt_channel_handle_t *o) { CALL("rmt(%d) ", c->gpio_num); *o = (void *)1; return 0; }
static inline esp_err_t rmt_new_bytes_encoder(const rmt_bytes_encoder_config_t *c, rmt_encoder_handle_t *o) { (void)c; *o = (void *)1; return 0; }
static inline esp_err_t rmt_enable(rmt_channel_handle_t c) { (void)c; return 0; }
static inline esp_err_t rmt_disable(rmt_channel_handle_t c) { (void)c; return 0; }
static inline esp_err_t rmt_del_channel(rmt_channel_handle_t c) { (void)c; CALL("normt "); return 0; }
static inline esp_err_t rmt_del_encoder(rmt_encoder_handle_t e) { (void)e; return 0; }
static inline esp_err_t rmt_transmit(rmt_channel_handle_t c, rmt_encoder_handle_t e, const void *d, size_t n, const rmt_transmit_config_t *t) { (void)c; (void)e; (void)d; (void)t; CALL("pixels%d ", (int)n); return 0; }
static inline esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t c, int t) { (void)c; (void)t; return 0; }

typedef enum { ADC_UNIT_1, ADC_UNIT_2 } adc_unit_t;
typedef int adc_channel_t;
typedef struct fake_unit *adc_oneshot_unit_handle_t;
typedef struct fake_cali *adc_cali_handle_t;
enum { ADC_ATTEN_DB_12 = 3, ADC_BITWIDTH_DEFAULT = 0 };
typedef struct { adc_unit_t unit_id; } adc_oneshot_unit_init_cfg_t;
typedef struct { int atten, bitwidth; } adc_oneshot_chan_cfg_t;
static inline esp_err_t adc_oneshot_io_to_channel(int p, adc_unit_t *u, adc_channel_t *c) { if (p > 20) return ESP_ERR_NOT_FOUND; *u = p > 10; *c = p % 10; return 0; }
static inline esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *c, adc_oneshot_unit_handle_t *u) { (void)c; *u = (void *)1; return 0; }
static inline esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t u, adc_channel_t c, const adc_oneshot_chan_cfg_t *g) { (void)u; (void)c; (void)g; return 0; }
static inline esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t u, adc_channel_t c, int *raw) { (void)u; (void)c; *raw = 4095; return 0; }
static inline esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t h, int raw, int *mv) { (void)h; *mv = raw; return 0; }

/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * ST77916 bring-up in the order of sdgoods_lcd_init_panel(): panel power
 * (GPIO12 low, 10 ms), reset (low 10 ms, high 50 ms), QSPI bus on SPI2,
 * panel IO with 32-bit commands, ST77916 init (MADCTL 0x60, COLMOD 0x55,
 * vendor table), MADCTL again, display on, black frame, backlight.
 *
 * TE: the vendor table does not turn the tearing-effect output on. This
 * file sends 0x35 0x00 (V-blank only) after init and timestamps rising
 * edges on GPIO18. The app host falls back to unsynchronised transfers when
 * no edge arrives within 50 ms.
 */
#include "board.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "st77916.h"
#include <string.h>

#include "st77916_vendor_init.inc"

static const char *TAG = "sugarat_round_lcd";

#define LCD_SPI_HOST SPI2_HOST
#define LCD_PCLK_HZ (80 * 1000 * 1000)
#define LCD_MADCTL 0x60 /* MV | MX, RGB order */
#define BACKLIGHT_TIMER LEDC_TIMER_0
#define BACKLIGHT_CHANNEL LEDC_CHANNEL_0
#define BACKLIGHT_MAX_DUTY 8191 /* 13-bit */

/* A TE period outside these bounds is a missed or a spurious edge. */
#define PERIOD_MIN_US 8000
#define PERIOD_MAX_US 50000

static uint8_t s_backlight;
static SemaphoreHandle_t s_edge;
static portMUX_TYPE s_te_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_te_start_us;
static uint32_t s_te_period_us;

static void output_pin(gpio_num_t pin, int level) {
  const gpio_config_t cfg = {.pin_bit_mask = 1ULL << pin,
                             .mode = GPIO_MODE_OUTPUT};
  gpio_config(&cfg);
  gpio_set_level(pin, level);
}

static void IRAM_ATTR on_te(void *context) {
  (void)context;
  const int64_t now = esp_timer_get_time();
  portENTER_CRITICAL_ISR(&s_te_lock);
  const int64_t period = now - s_te_start_us;
  if (period >= PERIOD_MIN_US && period <= PERIOD_MAX_US)
    s_te_period_us = (uint32_t)period;
  s_te_start_us = now;
  portEXIT_CRITICAL_ISR(&s_te_lock);
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(s_edge, &woken);
  if (woken == pdTRUE)
    portYIELD_FROM_ISR();
}

static esp_err_t te_init(void) {
  s_edge = xSemaphoreCreateBinary();
  ESP_RETURN_ON_FALSE(s_edge, ESP_ERR_NO_MEM, TAG, "TE semaphore");
  /* Pull-up: an unconnected pin stays high and produces no edges. */
  const gpio_config_t cfg = {.pin_bit_mask = 1ULL << SUGARAT_ROUND_PIN_LCD_TE,
                             .mode = GPIO_MODE_INPUT,
                             .pull_up_en = GPIO_PULLUP_ENABLE,
                             .intr_type = GPIO_INTR_POSEDGE};
  ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "TE pin");
  const esp_err_t service = gpio_install_isr_service(0);
  ESP_RETURN_ON_FALSE(service == ESP_OK || service == ESP_ERR_INVALID_STATE,
                      service, TAG, "GPIO ISR service");
  return gpio_isr_handler_add(SUGARAT_ROUND_PIN_LCD_TE, on_te, NULL);
}

bool sugarat_round_display_wait_refresh(uint32_t timeout_ms, int64_t *start_us,
                                  uint32_t *period_us) {
  if (!s_edge || !start_us || !period_us)
    return false;
  (void)xSemaphoreTake(s_edge, 0); /* the caller wants the next edge */
  if (xSemaphoreTake(s_edge, pdMS_TO_TICKS(timeout_ms)) != pdTRUE)
    return false;
  portENTER_CRITICAL(&s_te_lock);
  *start_us = s_te_start_us;
  *period_us = s_te_period_us;
  portEXIT_CRITICAL(&s_te_lock);
  return *period_us != 0;
}

static esp_err_t backlight_init(void) {
  const ledc_timer_config_t timer = {.speed_mode = LEDC_LOW_SPEED_MODE,
                                     .duty_resolution = LEDC_TIMER_13_BIT,
                                     .timer_num = BACKLIGHT_TIMER,
                                     .freq_hz = 5000,
                                     .clk_cfg = LEDC_AUTO_CLK};
  ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "LEDC timer");
  const ledc_channel_config_t channel = {.gpio_num = SUGARAT_ROUND_PIN_BACKLIGHT,
                                         .speed_mode = LEDC_LOW_SPEED_MODE,
                                         .channel = BACKLIGHT_CHANNEL,
                                         .timer_sel = BACKLIGHT_TIMER,
                                         .duty = 0,
                                         .hpoint = 0};
  return ledc_channel_config(&channel);
}

esp_err_t sugarat_round_backlight_set(uint8_t percent) {
  if (percent > 100)
    percent = 100;
  const uint32_t duty = (uint32_t)BACKLIGHT_MAX_DUTY * percent / 100;
  ESP_RETURN_ON_ERROR(
      ledc_set_duty(LEDC_LOW_SPEED_MODE, BACKLIGHT_CHANNEL, duty), TAG,
      "duty");
  ESP_RETURN_ON_ERROR(ledc_update_duty(LEDC_LOW_SPEED_MODE, BACKLIGHT_CHANNEL),
                      TAG, "duty update");
  s_backlight = percent;
  return ESP_OK;
}

uint8_t sugarat_round_backlight_get(void) { return s_backlight; }

static esp_err_t clear_black(esp_lcd_panel_handle_t panel, size_t max_bytes) {
  const size_t rows = max_bytes / (SUGARAT_ROUND_LCD_H_RES * 2);
  uint16_t *strip = heap_caps_calloc(SUGARAT_ROUND_LCD_H_RES * rows, 2,
                                     MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  ESP_RETURN_ON_FALSE(strip, ESP_ERR_NO_MEM, TAG, "clear strip");
  esp_err_t err = ESP_OK;
  for (int y = 0; y < SUGARAT_ROUND_LCD_V_RES && err == ESP_OK; y += (int)rows) {
    const int end = y + (int)rows > SUGARAT_ROUND_LCD_V_RES ? SUGARAT_ROUND_LCD_V_RES
                                                      : y + (int)rows;
    err = esp_lcd_panel_draw_bitmap(panel, 0, y, SUGARAT_ROUND_LCD_H_RES, end, strip);
    /* draw_bitmap queues the transfer; wait before the strip is reused. */
    vTaskDelay(pdMS_TO_TICKS(2));
  }
  vTaskDelay(pdMS_TO_TICKS(10));
  heap_caps_free(strip);
  return err;
}

esp_err_t sugarat_round_display_init(const sugarat_round_config_t *config,
                               sugarat_round_handles_t *out) {
  output_pin(SUGARAT_ROUND_PIN_LCD_POWER, 0);
  vTaskDelay(pdMS_TO_TICKS(10));
  output_pin(SUGARAT_ROUND_PIN_LCD_RST, 0);
  vTaskDelay(pdMS_TO_TICKS(10));
  gpio_set_level(SUGARAT_ROUND_PIN_LCD_RST, 1);
  vTaskDelay(pdMS_TO_TICKS(50));

  const size_t max_bytes = config->lcd_max_transfer_bytes
                               ? config->lcd_max_transfer_bytes
                               : SUGARAT_ROUND_LCD_H_RES * 32 * 2;
  const spi_bus_config_t bus = {.data0_io_num = SUGARAT_ROUND_PIN_LCD_D0,
                                .data1_io_num = SUGARAT_ROUND_PIN_LCD_D1,
                                .sclk_io_num = SUGARAT_ROUND_PIN_LCD_SCLK,
                                .data2_io_num = SUGARAT_ROUND_PIN_LCD_D2,
                                .data3_io_num = SUGARAT_ROUND_PIN_LCD_D3,
                                .data4_io_num = -1,
                                .data5_io_num = -1,
                                .data6_io_num = -1,
                                .data7_io_num = -1,
                                .max_transfer_sz = (int)max_bytes,
                                .flags = SPICOMMON_BUSFLAG_MASTER};
  ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO),
                      TAG, "QSPI bus");

  const esp_lcd_panel_io_spi_config_t io_cfg = {
      .cs_gpio_num = SUGARAT_ROUND_PIN_LCD_CS,
      .dc_gpio_num = -1,
      .spi_mode = 0,
      .pclk_hz = LCD_PCLK_HZ,
      .trans_queue_depth = 2,
      .lcd_cmd_bits = 32,
      .lcd_param_bits = 8,
      .flags = {.quad_mode = 1},
  };
  ESP_RETURN_ON_ERROR(
      esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_SPI_HOST, &io_cfg,
                               &out->lcd_io),
      TAG, "panel IO");

  const st77916_vendor_config_t vendor = {
      .init_cmds = vendor_specific_init_vendor,
      .init_cmds_size = sizeof(vendor_specific_init_vendor) /
                        sizeof(vendor_specific_init_vendor[0]),
      .flags = {.use_qspi_interface = 1, .init_madctl_valid = 1},
      .init_madctl = LCD_MADCTL,
  };
  const esp_lcd_panel_dev_config_t panel_cfg = {
      .reset_gpio_num = SUGARAT_ROUND_PIN_LCD_RST,
      .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
      .bits_per_pixel = 16,
      .vendor_config = (void *)&vendor,
  };
  ESP_RETURN_ON_ERROR(
      esp_lcd_new_panel_st77916(out->lcd_io, &panel_cfg, &out->lcd), TAG,
      "ST77916");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(out->lcd), TAG, "panel reset");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_init(out->lcd), TAG, "panel init");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_st77916_set_madctl(out->lcd, LCD_MADCTL),
                      TAG, "MADCTL");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_st77916_tx_param(out->lcd, 0x35,
                                                     (uint8_t[]){0x00}, 1),
                      TAG, "TE on");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(out->lcd, true), TAG,
                      "display on");
  ESP_RETURN_ON_ERROR(clear_black(out->lcd, max_bytes), TAG, "clear");
  ESP_RETURN_ON_ERROR(te_init(), TAG, "TE");
  ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");
  return sugarat_round_backlight_set(config->brightness);
}

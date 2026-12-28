/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Register values: SSD1677 data sheet rev. 1.0 and, for this panel, M5GFX
 * (lgfx/v1/panel/Panel_SSD1677.inl): booster, gate and source count, VGH, VCOM
 * and the 40 MHz clock. The source voltages are the +15 V and -15 V of its
 * "text" waveform.
 */
#include "epd_panel.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "m5_papermono/bsp.h"

static const char *TAG = "m5_papermono_epd";

#define SPI_HOST_ID SPI2_HOST
#define SPI_HZ (40 * 1000 * 1000)
#define SCAN_TIMEOUT_MS 4000

#define CMD_DRIVER_OUTPUT 0x01
#define CMD_GATE_VOLTAGE 0x03
#define CMD_SOURCE_VOLTAGE 0x04
#define CMD_SOFT_START 0x0c
#define CMD_DATA_ENTRY 0x11
#define CMD_SOFT_RESET 0x12
#define CMD_TEMPERATURE_SENSOR 0x18
#define CMD_ACTIVATE 0x20
#define CMD_UPDATE_1 0x21
#define CMD_UPDATE_2 0x22
#define CMD_WRITE_BW 0x24
#define CMD_WRITE_RED 0x26
#define CMD_VCOM 0x2c
#define CMD_WRITE_LUT 0x32
#define CMD_BORDER 0x3c
#define CMD_RAM_X_RANGE 0x44
#define CMD_RAM_Y_RANGE 0x45
#define CMD_RAM_X 0x4e
#define CMD_RAM_Y 0x4f

/* Steps of an activation. The waveform of 0x32 is used as it is: no step loads
 * a temperature or a waveform from the panel's own memory. Mode 2 is the one
 * that may run again and again with the supply on. */
#define UPDATE_POWER_ON 0xc0
#define UPDATE_SCAN 0x0c
#define UPDATE_POWER_OFF 0x03

#define VGH_20V 0x17
#define VSH1_15V 0x41
#define VSH2_5V 0xa8 /* no waveform uses it */
#define VSL_15V 0x32
#define VCOM_1V2 0x30

#define BORDER_REST 0x80 /* VCOM */
#define BORDER_DRIVE 0x00 /* as pixels of code 0 */

/* ---- Bus ------------------------------------------------------------------------ */

/* A column is 15 transfers. */
#define QUEUE 32u

static spi_device_handle_t s_spi;
static spi_transaction_t s_transfers[QUEUE];
static uint32_t s_queued, s_done;

static DMA_ATTR epd_panel_planes s_planes[2];
static uint32_t s_planes_sent[2]; /* s_done when the planes are free */
static unsigned s_planes_next;

static SemaphoreHandle_t s_idle; /* BUSY has ended */
static volatile int64_t s_idle_at;
static bool s_powered;

static void IRAM_ATTR before_transfer(spi_transaction_t *t) {
  gpio_set_level(M5_PAPERMONO_PIN_EPD_DC, (int)(intptr_t)t->user);
}

static void IRAM_ATTR busy_ended(void *arg) {
  (void)arg;
  BaseType_t woken = pdFALSE;
  s_idle_at = esp_timer_get_time();
  xSemaphoreGiveFromISR(s_idle, &woken);
  portYIELD_FROM_ISR(woken);
}

static void wait_done(uint32_t count) {
  while ((int32_t)(s_done - count) < 0) {
    spi_transaction_t *t;
    ESP_ERROR_CHECK(spi_device_get_trans_result(s_spi, &t, portMAX_DELAY));
    ++s_done;
  }
}

/* Data of more than 4 bytes stays valid until it is sent. */
static void send(bool data, const void *bytes, size_t length) {
  wait_done(s_queued + 1u - QUEUE);
  spi_transaction_t *const t = &s_transfers[s_queued % QUEUE];
  *t = (spi_transaction_t){.length = length * 8u, .user = (void *)(intptr_t)data};
  if (length <= sizeof(t->tx_data)) {
    t->flags = SPI_TRANS_USE_TXDATA;
    memcpy(t->tx_data, bytes, length);
  } else {
    t->tx_buffer = bytes;
  }
  ESP_ERROR_CHECK(spi_device_queue_trans(s_spi, t, portMAX_DELAY));
  ++s_queued;
}

static void command(uint8_t code) { send(false, &code, 1); }

static void write_register(uint8_t code, const uint8_t *data, size_t length) {
  command(code);
  send(true, data, length);
}

#define REGISTER(code, ...)                                                                        \
  write_register(code, (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))
#define U16(value) (uint8_t)((value) & 0xffu), (uint8_t)((value) >> 8)

void epd_panel_flush(void) { wait_done(s_queued); }

esp_err_t epd_panel_open(void) {
  s_idle = xSemaphoreCreateBinary();
  ESP_RETURN_ON_FALSE(s_idle != NULL, ESP_ERR_NO_MEM, TAG, "no semaphore");
  gpio_set_level(M5_PAPERMONO_PIN_EPD_DC, 0);
  const gpio_config_t dc = {.pin_bit_mask = 1ull << M5_PAPERMONO_PIN_EPD_DC,
                            .mode = GPIO_MODE_OUTPUT};
  ESP_RETURN_ON_ERROR(gpio_config(&dc), TAG, "DC");
  const gpio_config_t busy = {.pin_bit_mask = 1ull << M5_PAPERMONO_PIN_EPD_BUSY,
                              .mode = GPIO_MODE_INPUT,
                              .pull_up_en = GPIO_PULLUP_ENABLE,
                              .intr_type = GPIO_INTR_NEGEDGE};
  ESP_RETURN_ON_ERROR(gpio_config(&busy), TAG, "BUSY");
  const esp_err_t service = gpio_install_isr_service(0);
  if (service != ESP_OK && service != ESP_ERR_INVALID_STATE)
    return service;
  ESP_RETURN_ON_ERROR(gpio_isr_handler_add(M5_PAPERMONO_PIN_EPD_BUSY, busy_ended, NULL), TAG,
                      "BUSY");
  const spi_bus_config_t bus = {.mosi_io_num = M5_PAPERMONO_PIN_EPD_MOSI,
                                .miso_io_num = -1,
                                .sclk_io_num = M5_PAPERMONO_PIN_EPD_SCLK,
                                .quadwp_io_num = -1,
                                .quadhd_io_num = -1,
                                .max_transfer_sz = sizeof(s_planes[0].bw)};
  ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI_HOST_ID, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");
  const spi_device_interface_config_t device = {.mode = 0,
                                                .clock_speed_hz = SPI_HZ,
                                                .spics_io_num = M5_PAPERMONO_PIN_EPD_CS,
                                                .queue_size = QUEUE,
                                                .flags = SPI_DEVICE_HALFDUPLEX,
                                                .pre_cb = before_transfer};
  return spi_bus_add_device(SPI_HOST_ID, &device, &s_spi);
}

/* ---- RAM ------------------------------------------------------------------------- */

epd_panel_planes *epd_panel_planes_get(void) {
  const unsigned i = s_planes_next;
  s_planes_next ^= 1u;
  wait_done(s_planes_sent[i]);
  return &s_planes[i];
}

static void set_address(unsigned x, unsigned y) {
  REGISTER(CMD_RAM_X, U16(x));
  REGISTER(CMD_RAM_Y, U16(y));
}

void epd_panel_write(const epd_panel_planes *planes, unsigned column, unsigned first,
                     unsigned end) {
  /* RAM X are the source lines, the rows of the portrait screen, and RAM Y the
   * gate lines, its columns. */
  const unsigned x = first * DRIVE_SIDE, y = column * DRIVE_SIDE;
  const size_t bytes = (end - first) * sizeof(uint32_t) * DRIVE_SIDE;
  REGISTER(CMD_RAM_X_RANGE, U16(x), U16(end * DRIVE_SIDE - 1u));
  REGISTER(CMD_RAM_Y_RANGE, U16(y), U16(y + DRIVE_SIDE - 1u));
  set_address(x, y);
  write_register(CMD_WRITE_BW, (const uint8_t *)planes->bw, bytes);
  set_address(x, y);
  write_register(CMD_WRITE_RED, (const uint8_t *)planes->red, bytes);
  s_planes_sent[planes == &s_planes[1]] = s_queued;
}

/* ---- Scans ------------------------------------------------------------------------ */

static esp_err_t wait_idle(uint32_t timeout_ms) {
  const int64_t end = esp_timer_get_time() + timeout_ms * 1000ll;
  /* BUSY rises some time after the command; only its end gives the semaphore. */
  while (xSemaphoreTake(s_idle, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
    if (gpio_get_level(M5_PAPERMONO_PIN_EPD_BUSY) == 0)
      return ESP_OK;
    if (esp_timer_get_time() > end)
      break;
  }
  return ESP_ERR_TIMEOUT;
}

static esp_err_t activate(uint8_t steps, uint32_t *busy_us) {
  REGISTER(CMD_UPDATE_2, steps);
  epd_panel_flush();
  (void)xSemaphoreTake(s_idle, 0);
  const int64_t start = esp_timer_get_time();
  command(CMD_ACTIVATE);
  epd_panel_flush();
  const esp_err_t err = wait_idle(SCAN_TIMEOUT_MS);
  if (busy_us != NULL)
    *busy_us = (uint32_t)(s_idle_at - start);
  return err;
}

bool epd_panel_powered(void) { return s_powered; }

esp_err_t epd_panel_power(bool on) {
  if (on == s_powered)
    return ESP_OK;
  ESP_RETURN_ON_ERROR(activate(on ? UPDATE_POWER_ON : UPDATE_POWER_OFF, NULL), TAG,
                      "supply does not switch");
  s_powered = on;
  return ESP_OK;
}

esp_err_t epd_panel_scan(const uint8_t lut[DRIVE_LUT_BYTES], bool border, uint32_t *busy_us) {
  static DMA_ATTR uint8_t waveform[DRIVE_LUT_BYTES + 3];
  ESP_RETURN_ON_ERROR(epd_panel_power(true), TAG, "scan");
  epd_panel_flush();
  memcpy(waveform, lut, DRIVE_LUT_BYTES);
  REGISTER(CMD_BORDER, border ? BORDER_DRIVE : BORDER_REST);
  write_register(CMD_WRITE_LUT, waveform, DRIVE_LUT_BYTES);
  REGISTER(CMD_GATE_VOLTAGE, VGH_20V);
  REGISTER(CMD_SOURCE_VOLTAGE, VSH1_15V, VSH2_5V, VSL_15V);
  REGISTER(CMD_VCOM, VCOM_1V2);
  return activate(UPDATE_SCAN, busy_us);
}

esp_err_t epd_panel_reset(void) {
  s_powered = false;
  for (int i = 0; gpio_get_level(M5_PAPERMONO_PIN_EPD_BUSY) != 0; ++i) {
    ESP_RETURN_ON_FALSE(i < 200, ESP_ERR_TIMEOUT, TAG, "the controller stays busy");
    vTaskDelay(pdMS_TO_TICKS(5) + 1);
  }
  command(CMD_SOFT_RESET);
  epd_panel_flush();
  vTaskDelay(pdMS_TO_TICKS(10) + 1);
  for (int i = 0; gpio_get_level(M5_PAPERMONO_PIN_EPD_BUSY) != 0; ++i) {
    ESP_RETURN_ON_FALSE(i < 200, ESP_ERR_TIMEOUT, TAG, "the controller stays busy");
    vTaskDelay(pdMS_TO_TICKS(5) + 1);
  }
  static DMA_ATTR uint8_t soft_start[8] = {0xae, 0xc7, 0xc3, 0xc0, 0x80};
  REGISTER(CMD_TEMPERATURE_SENSOR, 0x80);
  write_register(CMD_SOFT_START, soft_start, 5);
  REGISTER(CMD_DRIVER_OUTPUT, U16(M5_PAPERMONO_WIDTH - 1), 0x02);
  REGISTER(CMD_DATA_ENTRY, 0x03); /* both addresses count up, X first */
  REGISTER(CMD_UPDATE_1, 0x00);
  REGISTER(CMD_BORDER, BORDER_REST);
  for (unsigned column = 0; column < DRIVE_COLUMNS; ++column) {
    epd_panel_planes *const planes = epd_panel_planes_get();
    memset(planes, 0, sizeof(*planes));
    epd_panel_write(planes, column, 0, DRIVE_ROWS);
  }
  epd_panel_flush();
  return ESP_OK;
}

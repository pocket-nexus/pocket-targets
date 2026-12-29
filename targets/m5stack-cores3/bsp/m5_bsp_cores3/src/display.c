// SPDX-License-Identifier: BSD-2-Clause AND MIT
//
// CoreS3 panel bring-up for ESP-IDF esp_lcd. Bus, pins and the way to tell an
// ILI9342C from an ILI9342E come from M5GFX src/board_detect/m5
// (generated/esp32s3_board_data.hpp specs::cores3, board_registry.inl
// probe_panel_variant).

#include "m5_cores3/display.h"

#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_log.h"
#include "m5_cores3/board.h"
#include "panel_ili9342.h"
#include <string.h>

static const char *TAG = "m5_cores3_lcd";

#define LCD_SPI_HOST SPI2_HOST
#define LCD_WRITE_HZ (40 * 1000 * 1000)
#define LCD_READ_HZ (8 * 1000 * 1000)

#define CMD_SPI_READ_INDEX 0xD9
#define CMD_E_EXTENDED 0xDD
#define CMD_E_POWER 0xCB

static esp_err_t new_io(uint32_t hz, bool readable,
                        esp_lcd_panel_io_handle_t *out) {
  const esp_lcd_panel_io_spi_config_t config = {
      .cs_gpio_num = M5_CORES3_LCD_CS,
      .dc_gpio_num = M5_CORES3_LCD_DC,
      .spi_mode = 0,
      .pclk_hz = hz,
      .trans_queue_depth = 10,
      .lcd_cmd_bits = 8,
      .lcd_param_bits = 8,
      .flags.sio_mode = readable,
  };
  return esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_SPI_HOST,
                                  &config, out);
}

static esp_err_t write1(esp_lcd_panel_io_handle_t io, int command,
                        uint8_t value) {
  return esp_lcd_panel_io_tx_param(io, command, &value, 1);
}

// The E keeps what is written to DDh and CBh and returns it through D9h. The C
// has no such registers.
static esp_err_t is_variant_e(bool *out) {
  esp_lcd_panel_io_handle_t io = NULL;
  ESP_RETURN_ON_ERROR(new_io(LCD_READ_HZ, true, &io), TAG, "panel IO");
  uint8_t extended = 0, power = 0;
  esp_err_t err = write1(io, CMD_SPI_READ_INDEX, 0x00);
  if (err == ESP_OK)
    err = write1(io, CMD_E_EXTENDED, 0x01);
  if (err == ESP_OK)
    err = write1(io, CMD_E_POWER, 0x1C);
  if (err == ESP_OK)
    err = write1(io, CMD_SPI_READ_INDEX, 0x11);
  if (err == ESP_OK)
    err = esp_lcd_panel_io_rx_param(io, CMD_E_EXTENDED, &extended, 1);
  if (err == ESP_OK)
    err = write1(io, CMD_SPI_READ_INDEX, 0x11);
  if (err == ESP_OK)
    err = esp_lcd_panel_io_rx_param(io, CMD_E_POWER, &power, 1);
  if (err == ESP_OK)
    err = write1(io, CMD_SPI_READ_INDEX, 0x00);
  esp_lcd_panel_io_del(io);
  // M5GFX compares the lower seven bits.
  *out = (extended & 0x7F) == 0x01 && (power & 0x7F) == 0x1C;
  ESP_LOGI(TAG, "panel ILI9342%c (DDh %02x, CBh %02x)", *out ? 'E' : 'C',
           extended, power);
  return err;
}

esp_err_t m5_cores3_display_init(size_t max_transfer_bytes,
                                 m5_cores3_display_t *out) {
  ESP_RETURN_ON_FALSE(out, ESP_ERR_INVALID_ARG, TAG, "out");
  memset(out, 0, sizeof(*out));
  const spi_bus_config_t bus = {
      .mosi_io_num = M5_CORES3_LCD_MOSI,
      .miso_io_num = GPIO_NUM_NC,
      .sclk_io_num = M5_CORES3_LCD_SCLK,
      .quadwp_io_num = GPIO_NUM_NC,
      .quadhd_io_num = GPIO_NUM_NC,
      .max_transfer_sz = (int)max_transfer_bytes,
  };
  ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO),
                      TAG, "SPI bus");
  bool variant_e = false;
  esp_err_t err = m5_cores3_lcd_reset();
  if (err == ESP_OK)
    err = is_variant_e(&variant_e);
  if (err == ESP_OK)
    err = new_io(LCD_WRITE_HZ, false, &out->io);
  if (err == ESP_OK)
    err = m5_cores3_new_panel_ili9342(out->io, variant_e, m5_cores3_lcd_reset,
                                      &out->panel);
  if (err == ESP_OK)
    err = esp_lcd_panel_reset(out->panel);
  if (err == ESP_OK)
    err = esp_lcd_panel_init(out->panel);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "panel init: %s", esp_err_to_name(err));
    if (out->panel)
      esp_lcd_panel_del(out->panel);
    if (out->io)
      esp_lcd_panel_io_del(out->io);
    spi_bus_free(LCD_SPI_HOST);
    memset(out, 0, sizeof(*out));
    return err;
  }
  out->width = M5_CORES3_LCD_WIDTH;
  out->height = M5_CORES3_LCD_HEIGHT;
  return ESP_OK;
}

esp_err_t m5_cores3_display_clear(const m5_cores3_display_t *display,
                                   uint16_t rgb565) {
  ESP_RETURN_ON_FALSE(display && display->panel, ESP_ERR_INVALID_STATE, TAG,
                      "display");
  enum { ROWS = 16 };
  const size_t pixels = (size_t)display->width * ROWS;
  uint16_t *strip = heap_caps_malloc(pixels * sizeof(uint16_t), MALLOC_CAP_DMA);
  ESP_RETURN_ON_FALSE(strip, ESP_ERR_NO_MEM, TAG, "clear strip");
  const uint16_t wire = (uint16_t)((rgb565 >> 8) | (rgb565 << 8));
  for (size_t i = 0; i < pixels; ++i) {
    strip[i] = wire;
  }
  esp_err_t err = ESP_OK;
  // Every queued transfer reads the same unchanged strip.
  for (uint32_t y = 0; err == ESP_OK && y < display->height; y += ROWS) {
    const uint32_t end =
        y + ROWS < display->height ? y + ROWS : display->height;
    err = esp_lcd_panel_draw_bitmap(display->panel, 0, (int)y,
                                    (int)display->width, (int)end, strip);
  }
  // A parameter transaction waits for the queued color transfers.
  const esp_err_t barrier =
      esp_lcd_panel_io_tx_param(display->io, 0x00 /* NOP */, NULL, 0);
  heap_caps_free(strip);
  return err != ESP_OK ? err : barrier;
}

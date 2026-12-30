/* SPDX-License-Identifier: MIT */
#include "m5_papers3/bsp.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "m5_bsp_papers3";

#define GT911_ADDR_ALT 0x14
#define GT911_ADDR_MAIN 0x5D
#define GT911_REG_PRODUCT_ID 0x8140
#define GT911_REG_STATUS 0x814E
#define GT911_REG_POINT1 0x814F

static esp_err_t gt911_read(i2c_master_dev_handle_t dev, uint16_t reg,
                            uint8_t *buf, size_t len) {
  uint8_t addr[2] = {(uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF)};
  return i2c_master_transmit_receive(dev, addr, 2, buf, len, 50);
}

static esp_err_t gt911_write_u8(i2c_master_dev_handle_t dev, uint16_t reg,
                                uint8_t val) {
  uint8_t tx[3] = {(uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF), val};
  return i2c_master_transmit(dev, tx, 3, 50);
}

static esp_err_t init_i2c_bus(i2c_master_bus_handle_t *out) {
  const i2c_master_bus_config_t cfg = {
      .i2c_port = I2C_NUM_0,
      .sda_io_num = M5_PAPERS3_I2C_SDA_GPIO,
      .scl_io_num = M5_PAPERS3_I2C_SCL_GPIO,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = 7,
      .flags.enable_internal_pullup = true,
  };
  return i2c_new_master_bus(&cfg, out);
}

static esp_err_t init_gt911(i2c_master_bus_handle_t bus,
                            i2c_master_dev_handle_t *out) {
  /* Configure INT as floating input so GT911 can drive it freely. */
  const gpio_config_t int_cfg = {
      .pin_bit_mask = 1ULL << M5_PAPERS3_TOUCH_INT_GPIO,
      .mode = GPIO_MODE_INPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  gpio_config(&int_cfg);

  uint8_t addr = GT911_ADDR_ALT;
  if (i2c_master_probe(bus, addr, 50) != ESP_OK) {
    addr = GT911_ADDR_MAIN;
    if (i2c_master_probe(bus, addr, 50) != ESP_OK) {
      ESP_LOGW(TAG, "GT911 not detected at 0x14 or 0x5D");
      return ESP_ERR_NOT_FOUND;
    }
  }

  const i2c_device_config_t dev_cfg = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = addr,
      .scl_speed_hz = M5_PAPERS3_I2C_FREQ_HZ,
  };
  esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, out);
  if (err != ESP_OK) {
    return err;
  }

  uint8_t id[4] = {0};
  if (gt911_read(*out, GT911_REG_PRODUCT_ID, id, 4) == ESP_OK) {
    ESP_LOGI(TAG, "GT911 ready at 0x%02X (ID=%c%c%c)", addr, id[0], id[1],
             id[2]);
  }
  /* Clear any stale ready flag. */
  (void)gt911_write_u8(*out, GT911_REG_STATUS, 0);
  return ESP_OK;
}

static void transform_touch(int rotation, uint16_t raw_x, uint16_t raw_y,
                            float *out_x, float *out_y) {
  /* GT911 reports native portrait coordinates: x in [0, 539], y in [0, 959]. */
  if (rotation == 270) {
    *out_x = (float)(M5_PAPERS3_WIDTH - 1 - (int)raw_x);
    *out_y = (float)(M5_PAPERS3_HEIGHT - 1 - (int)raw_y);
  } else if (rotation == 0) {
    *out_x = (float)raw_y;
    *out_y = (float)(M5_PAPERS3_WIDTH - 1 - (int)raw_x);
  } else if (rotation == 180) {
    *out_x = (float)(M5_PAPERS3_HEIGHT - 1 - (int)raw_y);
    *out_y = (float)raw_x;
  } else {
    *out_x = (float)raw_x;
    *out_y = (float)raw_y;
  }
}

bool m5_papers3_touch_read(m5_papers3_handles_t *handles, float *x, float *y) {
  if (!handles || !handles->touch_ready || !handles->touch_dev) {
    return false;
  }

  uint8_t status = 0;
  if (gt911_read(handles->touch_dev, GT911_REG_STATUS, &status, 1) != ESP_OK) {
    if (handles->touch_down && x && y) {
      *x = handles->touch_x;
      *y = handles->touch_y;
    }
    return handles->touch_down;
  }

  if ((status & 0x80u) == 0) {
    /* Buffer not ready yet. Do NOT clear 0x814E while GT911 is scanning;
     * if no fresh report arrives for 2 consecutive polls (~20ms), release. */
    if (handles->touch_down && ++handles->touch_not_ready_polls >= 2) {
      handles->touch_down = false;
    }
    if (handles->touch_down && x && y) {
      *x = handles->touch_x;
      *y = handles->touch_y;
    }
    return handles->touch_down;
  }

  handles->touch_not_ready_polls = 0;
  const uint8_t count = status & 0x0Fu;
  if (count > 0 && count <= 5) {
    uint8_t pt[8] = {0};
    if (gt911_read(handles->touch_dev, GT911_REG_POINT1, pt, 8) == ESP_OK) {
      const uint16_t raw_x = (uint16_t)pt[1] | ((uint16_t)pt[2] << 8);
      const uint16_t raw_y = (uint16_t)pt[3] | ((uint16_t)pt[4] << 8);
      transform_touch(handles->rotation, raw_x, raw_y, &handles->touch_x,
                      &handles->touch_y);
      handles->touch_down = true;
    }
  } else {
    handles->touch_down = false;
  }

  /* Acknowledge this sample so GT911 writes the next one. */
  (void)gt911_write_u8(handles->touch_dev, GT911_REG_STATUS, 0);

  if (handles->touch_down && x && y) {
    *x = handles->touch_x;
    *y = handles->touch_y;
  }
  return handles->touch_down;
}

esp_err_t m5_papers3_init(const m5_papers3_config_t *config,
                          m5_papers3_handles_t *out) {
  if (!out) {
    return ESP_ERR_INVALID_ARG;
  }
  memset(out, 0, sizeof(*out));
  const m5_papers3_config_t cfg =
      config ? *config : M5_PAPERS3_CONFIG_DEFAULT();
  out->rotation = cfg.rotation;

  esp_err_t err = m5_papers3_epd_init(cfg.rotation);
  if (err != ESP_OK) {
    return err;
  }
  out->epd_ready = true;

  err = init_i2c_bus(&out->i2c_bus);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(err));
    return err;
  }

  if (cfg.init_touch) {
    err = init_gt911(out->i2c_bus, &out->touch_dev);
    if (err == ESP_OK) {
      out->touch_ready = true;
    } else {
      ESP_LOGW(TAG, "GT911 init skipped/failed: %s", esp_err_to_name(err));
    }
  }
  return ESP_OK;
}

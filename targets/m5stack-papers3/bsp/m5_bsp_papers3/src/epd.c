/*
 * SPDX-FileCopyrightText: 2020 lovyan03 (LovyanGFX Bus_EPD / Panel_EPD)
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause AND MIT
 */
/* Pure-C streaming parallel E-Ink driver for M5Stack PaperS3 (ED047TC1,
 * 960x540 physical, 8-bit i80 bus over ESP32-S3 LCD_CAM at 16 MHz).
 *
 * Pinout and per-pixel waveform LUTs adapted from LovyanGFX / M5GFX
 * (Bus_EPD.inl, Panel_EPD.inl, m5papers3.json).
 */
#include "m5_papers3/bsp.h"

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "soc/gpio_struct.h"
#include <stdatomic.h>
#include <string.h>

static const char *TAG = "m5_papers3_epd";

/* M5Stack PaperS3 ED047TC1 8-bit parallel EPD bus pinout. */
#define EPD_PIN_D0 6
#define EPD_PIN_D1 14
#define EPD_PIN_D2 7
#define EPD_PIN_D3 12
#define EPD_PIN_D4 9
#define EPD_PIN_D5 11
#define EPD_PIN_D6 8
#define EPD_PIN_D7 10

#define EPD_PIN_PWR 46
#define EPD_PIN_SPH 13 /* Source start pulse (CS) */
#define EPD_PIN_SPV 17 /* Gate start pulse */
#define EPD_PIN_OE 45  /* Source output enable */
#define EPD_PIN_LE 15  /* Source latch enable */
#define EPD_PIN_CL 16  /* Source pixel clock (WR) */
#define EPD_PIN_CKV 18 /* Gate clock */

#define EPD_BUS_HZ 16000000
#define EPD_LINE_PADDING 8
#define EPD_DMA_LINE_BYTES ((M5_PAPERS3_PHYS_WIDTH / 4) + EPD_LINE_PADDING)
#define EPD_PAIRS_PER_ROW (M5_PAPERS3_PHYS_WIDTH / 2)
#define EPD_TOTAL_PAIRS (EPD_PAIRS_PER_ROW * M5_PAPERS3_PHYS_HEIGHT)
#define EPD_POWER_IDLE_MS 80

#define LUT_MAKE(d0, d1, d2, d3, d4, d5, d6, d7, d8, d9, da, db, dc, dd, de,   \
                 df)                                                           \
  ((uint32_t)(((uint32_t)(d0) << 0) | ((uint32_t)(d1) << 2) |                  \
              ((uint32_t)(d2) << 4) | ((uint32_t)(d3) << 6) |                  \
              ((uint32_t)(d4) << 8) | ((uint32_t)(d5) << 10) |                 \
              ((uint32_t)(d6) << 12) | ((uint32_t)(d7) << 14) |                \
              ((uint32_t)(d8) << 16) | ((uint32_t)(d9) << 18) |                \
              ((uint32_t)(da) << 20) | ((uint32_t)(db) << 22) |                \
              ((uint32_t)(dc) << 24) | ((uint32_t)(dd) << 26) |                \
              ((uint32_t)(de) << 28) | ((uint32_t)(df) << 30)))

/* 0=end, 1=black, 2=white, 3=nop. */
static const uint32_t LUT_ERASER[] = {
    LUT_MAKE(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 1, 1),
    LUT_MAKE(2, 2, 3, 3, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1),
    ~0u,
    0u,
};

static const uint32_t LUT_QUALITY[] = {
    LUT_MAKE(1, 1, 1, 1, 1, 1, 1, 2, 1, 2, 2, 1, 1, 1, 1, 1),
    LUT_MAKE(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2),
    LUT_MAKE(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2),
    LUT_MAKE(1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1),
    LUT_MAKE(1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1),
    LUT_MAKE(1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1),
    LUT_MAKE(1, 1, 2, 2, 1, 1, 1, 2, 1, 2, 1, 1, 1, 1, 1, 3),
    LUT_MAKE(1, 1, 1, 1, 1, 2, 1, 1, 2, 2, 1, 2, 1, 2, 2, 2),
    LUT_MAKE(1, 1, 3, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1, 1, 2, 2),
    LUT_MAKE(3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2),
    LUT_MAKE(3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2),
    LUT_MAKE(1, 1, 1, 1, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2),
    LUT_MAKE(1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 2, 2, 2, 2),
    LUT_MAKE(3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3),
    LUT_MAKE(3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 3),
    ~0u, ~0u, ~0u, ~0u,
    ~0u, ~0u, ~0u, ~0u,
    0u,
};

static const uint32_t LUT_FASTEST[] = {
    LUT_MAKE(2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 1),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    LUT_MAKE(1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2),
    ~0u,
    0u,
};

#define LUT_ERASER_STEPS (sizeof(LUT_ERASER) / sizeof(LUT_ERASER[0]))
#define LUT_QUALITY_STEPS (sizeof(LUT_QUALITY) / sizeof(LUT_QUALITY[0]))
#define LUT_FASTEST_STEPS (sizeof(LUT_FASTEST) / sizeof(LUT_FASTEST[0]))

enum {
  LUT_IDX_ERASER = 0,
  LUT_IDX_QUALITY = 1,
  LUT_IDX_FASTEST = 2,
};

static esp_lcd_i80_bus_handle_t s_i80_bus = NULL;
static esp_lcd_panel_io_handle_t s_io = NULL;
static volatile bool s_bus_busy = false;
static bool s_pwr_on = false;
static bool s_initialized = false;
static int s_rotation = 90;

static uint8_t *s_lut_2pixel = NULL;   /* internal RAM: expanded 2-px LUT */
static uint8_t *s_dma_bufs[2] = {NULL, NULL};
static uint8_t *s_nop_line = NULL;     /* internal DMA RAM: all-zero idle row */
static uint8_t s_row_active[M5_PAPERS3_PHYS_HEIGHT]; /* internal RAM: row has active pixels */
static uint8_t *s_target_buf = NULL;   /* PSRAM: 259,200 bytes (2 px/byte) */
static uint16_t *s_step_buf = NULL;    /* PSRAM: 259,200 * 2 uint16_t */
static size_t s_lut_offset[3];

static SemaphoreHandle_t s_lock = NULL;
static SemaphoreHandle_t s_wake = NULL;
static TaskHandle_t s_task = NULL;

/* Guarded by s_lock */
static m5_papers3_epd_mode_t s_mode = M5_PAPERS3_EPD_MODE_1BPP;
static bool s_dirty = false;
static int s_dirty_px0 = 0, s_dirty_py0 = 0, s_dirty_px1 = 0, s_dirty_py1 = 0;
static bool s_req_full = false;
static bool s_req_clean = false;

static atomic_uint s_scans = 0;
static atomic_uint s_last_scan_us = 0;

/* ---- Low-level i80 EPD bus -------------------------------------------------- */

static inline void IRAM_ATTR epd_gpio_hi(int pin) {
  if (pin < 32) {
    GPIO.out_w1ts = (1u << pin);
  } else {
    GPIO.out1_w1ts.val = (1u << (pin - 32));
  }
}
static inline void IRAM_ATTR epd_gpio_lo(int pin) {
  if (pin < 32) {
    GPIO.out_w1tc = (1u << pin);
  } else {
    GPIO.out1_w1tc.val = (1u << (pin - 32));
  }
}

static bool IRAM_ATTR notify_line_done(esp_lcd_panel_io_handle_t panel_io,
                                       esp_lcd_panel_io_event_data_t *edata,
                                       void *user_ctx) {
  (void)panel_io;
  (void)edata;
  (void)user_ctx;
  epd_gpio_lo(EPD_PIN_CKV);
  epd_gpio_hi(EPD_PIN_LE);
  s_bus_busy = false;
  return false;
}

static inline void bus_wait(void) {
  while (s_bus_busy) {
    /* 248 bytes @ 16 MHz completes in ~15.5 us; tight spin avoids 1 ms tick jitter. */
  }
}

static void bus_power_control(bool on) {
  if (s_pwr_on == on)
    return;
  s_pwr_on = on;
  bus_wait();
  if (on) {
    epd_gpio_hi(EPD_PIN_OE);
    esp_rom_delay_us(100);
    epd_gpio_hi(EPD_PIN_PWR);
    esp_rom_delay_us(100);
    epd_gpio_hi(EPD_PIN_SPV);
    vTaskDelay(pdMS_TO_TICKS(1));
  } else {
    vTaskDelay(pdMS_TO_TICKS(1));
    epd_gpio_lo(EPD_PIN_PWR);
    esp_rom_delay_us(10);
    epd_gpio_lo(EPD_PIN_OE);
    esp_rom_delay_us(100);
    epd_gpio_lo(EPD_PIN_SPV);
  }
}

static void bus_begin_frame(void) {
  bus_wait();
  epd_gpio_lo(EPD_PIN_SPV);
  esp_rom_delay_us(1);
  epd_gpio_lo(EPD_PIN_CKV);
  esp_rom_delay_us(3);
  epd_gpio_hi(EPD_PIN_CKV);
  esp_rom_delay_us(1);
  epd_gpio_hi(EPD_PIN_SPV);
  for (int i = 0; i < 3; ++i) {
    esp_rom_delay_us(3);
    epd_gpio_lo(EPD_PIN_CKV);
    esp_rom_delay_us(3);
    epd_gpio_hi(EPD_PIN_CKV);
  }
}

static void bus_write_scanline(const uint8_t *data, size_t len) {
  bus_wait();
  s_bus_busy = true;
  epd_gpio_lo(EPD_PIN_LE);
  epd_gpio_hi(EPD_PIN_CKV);
  (void)esp_lcd_panel_io_tx_color(s_io, -1, data, len);
}

static void bus_end_frame(void) {
  bus_wait();
  epd_gpio_lo(EPD_PIN_LE);
  epd_gpio_hi(EPD_PIN_CKV);
}

static void config_output_pin(int pin) {
  const gpio_config_t cfg = {
      .pin_bit_mask = 1ULL << pin,
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  (void)gpio_config(&cfg);
  epd_gpio_lo(pin);
}

static esp_err_t bus_init(void) {
  static const int ctrl_pins[] = {EPD_PIN_SPV, EPD_PIN_CKV, EPD_PIN_SPH,
                                  EPD_PIN_OE,  EPD_PIN_LE,  EPD_PIN_CL};
  for (size_t i = 0; i < sizeof(ctrl_pins) / sizeof(ctrl_pins[0]); ++i) {
    config_output_pin(ctrl_pins[i]);
  }

  static const int data_pins[8] = {EPD_PIN_D0, EPD_PIN_D1, EPD_PIN_D2,
                                   EPD_PIN_D3, EPD_PIN_D4, EPD_PIN_D5,
                                   EPD_PIN_D6, EPD_PIN_D7};
  esp_lcd_i80_bus_config_t bus_cfg;
  memset(&bus_cfg, 0, sizeof(bus_cfg));
  bus_cfg.max_transfer_bytes = 1024;
  bus_cfg.clk_src = LCD_CLK_SRC_PLL160M;
  bus_cfg.dc_gpio_num = (gpio_num_t)EPD_PIN_PWR; /* dummy DC, reconfigured below */
  bus_cfg.wr_gpio_num = (gpio_num_t)EPD_PIN_CL;
  bus_cfg.bus_width = 8;
  for (int i = 0; i < 8; ++i) {
    bus_cfg.data_gpio_nums[i] = (gpio_num_t)data_pins[i];
    /* ESP-IDF 5.4+ leaves some pins in OD mode unless explicitly configured. */
    config_output_pin(data_pins[i]);
  }

  esp_err_t err = esp_lcd_new_i80_bus(&bus_cfg, &s_i80_bus);
  if (err != ESP_OK)
    return err;

  config_output_pin(EPD_PIN_PWR);

  esp_lcd_panel_io_i80_config_t io_cfg;
  memset(&io_cfg, 0, sizeof(io_cfg));
  io_cfg.trans_queue_depth = 4;
  io_cfg.on_color_trans_done = notify_line_done;
  io_cfg.user_ctx = NULL;
  io_cfg.lcd_cmd_bits = 8;
  io_cfg.lcd_param_bits = 8;
  io_cfg.pclk_hz = EPD_BUS_HZ;
  io_cfg.flags.pclk_idle_low = 1;
  io_cfg.cs_gpio_num = (gpio_num_t)EPD_PIN_SPH;

  return esp_lcd_new_panel_io_i80(s_i80_bus, &io_cfg, &s_io);
}

/* ---- Streaming per-pixel waveform engine ------------------------------------ */

static inline void step_fast(uint_fast16_t s0, uint16_t *d) {
  if (d[1] != s0) {
    d[1] = (uint16_t)s0;
    d[0] = (uint16_t)(s0 - 0x8000u);
  }
}

static inline void step_quality(uint_fast16_t s0, uint16_t *d, bool force) {
  if (force || d[1] != s0) {
    const uint_fast16_t d0 = d[0];
    d[1] = (uint16_t)s0;
    if (force || d0 >= (LUT_ERASER_STEPS << 8)) {
      d[0] = (uint8_t)d0;
    }
  }
}

/* Pack 16 pixels (8 pairs) per iteration into 4 output bytes (1 uint32_t). */
static bool IRAM_ATTR blit_dmabuf(uint32_t *dst, uint16_t *src,
                                  const uint8_t *lut, size_t quads) {
  uint32_t any = 0;
  while (quads--) {
    uint32_t buf = 0;

    int_fast16_t s_0 = (int16_t)src[0];
    int_fast16_t s_1 = (int16_t)src[2];
    int_fast16_t s_2 = (int16_t)src[4];
    int_fast16_t s_3 = (int16_t)src[6];
    int_fast16_t s_4 = (int16_t)src[8];
    int_fast16_t s_5 = (int16_t)src[10];
    int_fast16_t s_6 = (int16_t)src[12];
    int_fast16_t s_7 = (int16_t)src[14];

    if (s_0 >= 0) {
      uint32_t t = lut[s_0];
      s_0 += 256;
      buf |= t << 4;
      if (t == 0) { s_0 = (int16_t)src[1]; src[1] = (uint16_t)(s_0 | 0x8000u); }
      src[0] = (uint16_t)s_0;
      any |= 1u;
    }
    if (s_1 >= 0) {
      uint32_t t = lut[s_1];
      s_1 += 256;
      buf |= t << 0;
      if (t == 0) { s_1 = (int16_t)src[3]; src[3] = (uint16_t)(s_1 | 0x8000u); }
      src[2] = (uint16_t)s_1;
      any |= 1u;
    }
    if (s_2 >= 0) {
      uint32_t t = lut[s_2];
      s_2 += 256;
      buf |= t << 12;
      if (t == 0) { s_2 = (int16_t)src[5]; src[5] = (uint16_t)(s_2 | 0x8000u); }
      src[4] = (uint16_t)s_2;
      any |= 1u;
    }
    if (s_3 >= 0) {
      uint32_t t = lut[s_3];
      s_3 += 256;
      buf |= t << 8;
      if (t == 0) { s_3 = (int16_t)src[7]; src[7] = (uint16_t)(s_3 | 0x8000u); }
      src[6] = (uint16_t)s_3;
      any |= 1u;
    }
    if (s_4 >= 0) {
      uint32_t t = lut[s_4];
      s_4 += 256;
      buf |= t << 20;
      if (t == 0) { s_4 = (int16_t)src[9]; src[9] = (uint16_t)(s_4 | 0x8000u); }
      src[8] = (uint16_t)s_4;
      any |= 1u;
    }
    if (s_5 >= 0) {
      uint32_t t = lut[s_5];
      s_5 += 256;
      buf |= t << 16;
      if (t == 0) { s_5 = (int16_t)src[11]; src[11] = (uint16_t)(s_5 | 0x8000u); }
      src[10] = (uint16_t)s_5;
      any |= 1u;
    }
    if (s_6 >= 0) {
      uint32_t t = lut[s_6];
      s_6 += 256;
      buf |= t << 28;
      if (t == 0) { s_6 = (int16_t)src[13]; src[13] = (uint16_t)(s_6 | 0x8000u); }
      src[12] = (uint16_t)s_6;
      any |= 1u;
    }
    if (s_7 >= 0) {
      uint32_t t = lut[s_7];
      s_7 += 256;
      buf |= t << 24;
      if (t == 0) { s_7 = (int16_t)src[15]; src[15] = (uint16_t)(s_7 | 0x8000u); }
      src[14] = (uint16_t)s_7;
      any |= 1u;
    }

    *dst++ = buf;
    src += 16;
  }
  return any != 0;
}

static void absorb_rect_locked(int px0, int py0, int px1, int py1,
                               m5_papers3_epd_mode_t mode, bool force_quality) {
  const int pair_x0 = px0 >> 1;
  const int pair_x1 = (px1 + 1) >> 1;
  const bool use_fast = !force_quality && (mode == M5_PAPERS3_EPD_MODE_1BPP);
  const uint_fast16_t lut_off =
      use_fast ? ((uint_fast16_t)(s_lut_offset[LUT_IDX_FASTEST] << 8) + 0x8000u)
               : (uint_fast16_t)(s_lut_offset[LUT_IDX_QUALITY] << 8);

  for (int py = py0; py < py1; ++py) {
    const uint8_t *src = s_target_buf + py * EPD_PAIRS_PER_ROW + pair_x0;
    uint16_t *dst = s_step_buf + (py * EPD_PAIRS_PER_ROW + pair_x0) * 2;
    const int n = pair_x1 - pair_x0;
    if (use_fast) {
      for (int i = 0; i < n; ++i) {
        /* Quantize each 4-bit nibble to 0 (black) or 15 (white) for fast 1bpp LUT. */
        const uint8_t b = src[i];
        const uint8_t q =
            (uint8_t)((((b >> 4) >= 8u) ? 0xF0u : 0x00u) |
                      (((b & 0x0Fu) >= 8u) ? 0x0Fu : 0x00u));
        step_fast(q + lut_off, dst + i * 2);
      }
    } else {
      for (int i = 0; i < n; ++i) {
        step_quality(src[i] + lut_off, dst + i * 2, force_quality);
      }
    }
    s_row_active[py] = 1;
  }
}

static void run_solid_scans(uint8_t action_2bit, int count) {
  const uint8_t fill =
      (uint8_t)((action_2bit << 6) | (action_2bit << 4) | (action_2bit << 2) |
                action_2bit);
  memset(s_dma_bufs[0], fill, M5_PAPERS3_PHYS_WIDTH / 4);
  memset(s_dma_bufs[0] + M5_PAPERS3_PHYS_WIDTH / 4, 0, EPD_LINE_PADDING);

  bus_power_control(true);
  for (int f = 0; f < count; ++f) {
    bus_begin_frame();
    for (int y = 0; y < M5_PAPERS3_PHYS_HEIGHT; ++y) {
      bus_write_scanline(s_dma_bufs[0], EPD_DMA_LINE_BYTES);
    }
    bus_end_frame();
    vTaskDelay(1);
  }
}

static void epd_scan_task(void *arg) {
  (void)arg;
  bool remain = false;
  int64_t idle_since = 0;

  for (;;) {
    const TickType_t wait_ticks =
        remain ? 0 : (s_pwr_on ? pdMS_TO_TICKS(EPD_POWER_IDLE_MS) : portMAX_DELAY);
    (void)xSemaphoreTake(s_wake, wait_ticks);

    bool do_clean = false;
    bool did_work = false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_req_clean) {
      do_clean = true;
      s_req_clean = false;
      s_req_full = false;
      s_dirty = false;
    } else if (s_req_full) {
      s_req_full = false;
      s_dirty = false;
      absorb_rect_locked(0, 0, M5_PAPERS3_PHYS_WIDTH, M5_PAPERS3_PHYS_HEIGHT,
                         M5_PAPERS3_EPD_MODE_4BPP, true);
      did_work = true;
    } else if (s_dirty) {
      absorb_rect_locked(s_dirty_px0, s_dirty_py0, s_dirty_px1, s_dirty_py1,
                         s_mode, false);
      s_dirty = false;
      did_work = true;
    }
    xSemaphoreGive(s_lock);

    if (do_clean) {
      /* Flash black then white to remove ghosting, then re-draw target frame. */
      run_solid_scans(1u, 4);
      run_solid_scans(2u, 6);
      run_solid_scans(3u, 1);
      xSemaphoreTake(s_lock, portMAX_DELAY);
      memset(s_step_buf, 0xFF, EPD_TOTAL_PAIRS * 2 * sizeof(uint16_t));
      absorb_rect_locked(0, 0, M5_PAPERS3_PHYS_WIDTH, M5_PAPERS3_PHYS_HEIGHT,
                         M5_PAPERS3_EPD_MODE_4BPP, true);
      xSemaphoreGive(s_lock);
      did_work = true;
    }

    if (!did_work && !remain) {
      if (s_pwr_on &&
          (esp_timer_get_time() - idle_since) >= (int64_t)EPD_POWER_IDLE_MS * 1000LL) {
        bus_power_control(false);
      }
      continue;
    }

    bus_power_control(true);
    const int64_t t0 = esp_timer_get_time();
    const size_t quads = M5_PAPERS3_PHYS_WIDTH / 16;
    remain = false;
    bus_begin_frame();
    for (int y = 0; y < M5_PAPERS3_PHYS_HEIGHT; ++y) {
      if (!s_row_active[y]) {
        bus_write_scanline(s_nop_line, EPD_DMA_LINE_BYTES);
        continue;
      }
      uint8_t *dma_buf = s_dma_bufs[y & 1];
      if (blit_dmabuf((uint32_t *)(void *)dma_buf,
                      s_step_buf + (size_t)y * EPD_PAIRS_PER_ROW * 2u,
                      s_lut_2pixel, quads)) {
        remain = true;
      } else {
        s_row_active[y] = 0;
      }
      bus_write_scanline(dma_buf, EPD_DMA_LINE_BYTES);
    }
    bus_end_frame();
    const uint32_t elapsed_us = (uint32_t)(esp_timer_get_time() - t0);
    atomic_fetch_add(&s_scans, 1u);
    atomic_store(&s_last_scan_us, elapsed_us);

    if (!remain) {
      idle_since = esp_timer_get_time();
    }
    /* Yield 1 tick so Core 0 touch/driver tasks and IDLE WDT run smoothly. */
    vTaskDelay(1);
  }
}

/* ---- Public BSP API --------------------------------------------------------- */

static void build_lut_table(void) {
  static const struct {
    const uint32_t *src;
    size_t steps;
  } tables[3] = {
      {LUT_ERASER, LUT_ERASER_STEPS},
      {LUT_QUALITY, LUT_QUALITY_STEPS},
      {LUT_FASTEST, LUT_FASTEST_STEPS},
  };
  size_t lindex = 0;
  for (int t = 0; t < 3; ++t) {
    s_lut_offset[t] = lindex >> 8;
    for (size_t step = 0; step < tables[t].steps; ++step) {
      const uint32_t lu = tables[t].src[step];
      for (int lv = 0; lv < 256; ++lv) {
        const uint32_t hi = (lu >> ((unsigned)(lv >> 4) << 1)) & 3u;
        const uint32_t lo = (lu >> ((unsigned)(lv & 15) << 1)) & 3u;
        s_lut_2pixel[lindex++] = (uint8_t)((hi << 2) | lo);
      }
    }
  }
}

esp_err_t m5_papers3_epd_init(int rotation) {
  if (s_initialized)
    return ESP_OK;

  s_rotation = rotation;
  esp_err_t err = bus_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "i80 EPD bus init failed: %s", esp_err_to_name(err));
    return err;
  }

  const size_t total_steps =
      LUT_ERASER_STEPS + LUT_QUALITY_STEPS + LUT_FASTEST_STEPS;
  s_lut_2pixel = (uint8_t *)heap_caps_malloc(total_steps * 256u, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  s_dma_bufs[0] = (uint8_t *)heap_caps_calloc(1, EPD_DMA_LINE_BYTES, MALLOC_CAP_DMA);
  s_dma_bufs[1] = (uint8_t *)heap_caps_calloc(1, EPD_DMA_LINE_BYTES, MALLOC_CAP_DMA);
  s_nop_line = (uint8_t *)heap_caps_calloc(1, EPD_DMA_LINE_BYTES, MALLOC_CAP_DMA);
  memset(s_row_active, 0, sizeof(s_row_active));
  s_target_buf = (uint8_t *)heap_caps_aligned_alloc(
      16, EPD_TOTAL_PAIRS, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  s_step_buf = (uint16_t *)heap_caps_aligned_alloc(
      16, EPD_TOTAL_PAIRS * 2u * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  s_lock = xSemaphoreCreateMutex();
  s_wake = xSemaphoreCreateBinary();
  if (!s_lut_2pixel || !s_dma_bufs[0] || !s_dma_bufs[1] || !s_nop_line ||
      !s_target_buf || !s_step_buf || !s_lock || !s_wake) {
    ESP_LOGE(TAG, "EPD buffer allocation failed");
    return ESP_ERR_NO_MEM;
  }

  build_lut_table();
  memset(s_target_buf, 0xFF, EPD_TOTAL_PAIRS);
  memset(s_step_buf, 0xFF, EPD_TOTAL_PAIRS * 2u * sizeof(uint16_t));
  s_mode = M5_PAPERS3_EPD_MODE_1BPP;
  s_req_clean = true;

  if (xTaskCreatePinnedToCore(epd_scan_task, "papers3_epd", 4096, NULL, 5,
                              &s_task, 0) != pdPASS) {
    return ESP_ERR_NO_MEM;
  }

  s_initialized = true;
  xSemaphoreGive(s_wake);
  ESP_LOGI(TAG, "Pure-C streaming ED047TC1 ready (%dx%d @ %d MHz, rot=%d)",
           M5_PAPERS3_PHYS_WIDTH, M5_PAPERS3_PHYS_HEIGHT, EPD_BUS_HZ / 1000000,
           s_rotation);
  return ESP_OK;
}

esp_err_t m5_papers3_epd_set_mode(m5_papers3_epd_mode_t mode) {
  if (!s_initialized)
    return ESP_ERR_INVALID_STATE;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_mode = mode;
  s_req_full = true;
  xSemaphoreGive(s_lock);
  xSemaphoreGive(s_wake);
  return ESP_OK;
}

m5_papers3_epd_mode_t m5_papers3_epd_get_mode(void) {
  if (!s_initialized)
    return M5_PAPERS3_EPD_MODE_1BPP;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const m5_papers3_epd_mode_t m = s_mode;
  xSemaphoreGive(s_lock);
  return m;
}

void m5_papers3_epd_clear_white(void) {
  if (!s_initialized)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_req_clean = true;
  xSemaphoreGive(s_lock);
  xSemaphoreGive(s_wake);
}

void m5_papers3_epd_full_update(void) {
  if (!s_initialized)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_req_full = true;
  xSemaphoreGive(s_lock);
  xSemaphoreGive(s_wake);
}

void m5_papers3_epd_get_stats(m5_papers3_epd_stats_t *out) {
  if (!out)
    return;
  out->scans = atomic_load(&s_scans);
  out->last_scan_us = atomic_load(&s_last_scan_us);
  out->mode = m5_papers3_epd_get_mode();
}

void m5_papers3_epd_write_rect_gray4(int x, int y, int w, int h,
                                     const uint8_t *gray4, int stride) {
  if (!s_initialized || !gray4 || w <= 0 || h <= 0)
    return;

  int min_px = M5_PAPERS3_PHYS_WIDTH;
  int min_py = M5_PAPERS3_PHYS_HEIGHT;
  int max_px = 0;
  int max_py = 0;
  bool any = false;

  xSemaphoreTake(s_lock, portMAX_DELAY);
  for (int row = 0; row < h; ++row) {
    const int ly = y + row;
    const uint8_t *src = gray4 + row * stride;
    for (int col = 0; col < w; ++col) {
      const int lx = x + col;
      int px, py;
      if (s_rotation == 270) {
        px = M5_PAPERS3_PHYS_WIDTH - 1 - ly;
        py = lx;
      } else if (s_rotation == 0) {
        px = lx;
        py = ly;
      } else if (s_rotation == 180) {
        px = M5_PAPERS3_PHYS_WIDTH - 1 - lx;
        py = M5_PAPERS3_PHYS_HEIGHT - 1 - ly;
      } else {
        /* Default portrait 90 deg (M5GFX rotation_offset=3): px=ly, py=539-lx */
        px = ly;
        py = M5_PAPERS3_PHYS_HEIGHT - 1 - lx;
      }
      if ((unsigned)px >= M5_PAPERS3_PHYS_WIDTH ||
          (unsigned)py >= M5_PAPERS3_PHYS_HEIGHT)
        continue;

      const uint8_t val = src[col] & 0x0Fu;
      uint8_t *pair = &s_target_buf[py * EPD_PAIRS_PER_ROW + (px >> 1)];
      const uint8_t old = *pair;
      const uint8_t neu = (px & 1) ? (uint8_t)((old & 0xF0u) | val)
                                   : (uint8_t)((old & 0x0Fu) | (val << 4));
      if (neu != old) {
        *pair = neu;
        if (px < min_px) min_px = px;
        if (px + 1 > max_px) max_px = px + 1;
        if (py < min_py) min_py = py;
        if (py + 1 > max_py) max_py = py + 1;
        any = true;
      }
    }
  }

  if (any) {
    if (!s_dirty) {
      s_dirty = true;
      s_dirty_px0 = min_px;
      s_dirty_py0 = min_py;
      s_dirty_px1 = max_px;
      s_dirty_py1 = max_py;
    } else {
      if (min_px < s_dirty_px0) s_dirty_px0 = min_px;
      if (min_py < s_dirty_py0) s_dirty_py0 = min_py;
      if (max_px > s_dirty_px1) s_dirty_px1 = max_px;
      if (max_py > s_dirty_py1) s_dirty_py1 = max_py;
    }
  }
  xSemaphoreGive(s_lock);

  if (any) {
    xSemaphoreGive(s_wake);
  }
}

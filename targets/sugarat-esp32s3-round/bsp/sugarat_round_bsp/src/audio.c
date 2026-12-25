/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * Speaker path: I2S0 master, Philips, 16 kHz, 16-bit stereo, MCLK 384 x fs
 * (6.144 MHz) on GPIO15, BCLK 48, WS 38, DOUT 47. No codec; the amplifier
 * enable is GPIO3, active high. Amplifier sequence of sdgoods_audio.c:
 * 80 ms of silence, PA on, 50 ms settle; at the end 60 ms of silence, PA off.
 */
#include "board.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "sugarat_round_audio";
static i2s_chan_handle_t s_tx;
static bool s_pa_on;

static esp_err_t write_silence(uint32_t ms) {
  static int16_t zeros[2 * 160]; /* 10 ms of stereo frames */
  for (uint32_t done = 0; done < ms; done += 10) {
    size_t written = 0;
    ESP_RETURN_ON_ERROR(i2s_channel_write(s_tx, zeros, sizeof(zeros),
                                          &written, 100),
                        TAG, "silence");
  }
  return ESP_OK;
}

esp_err_t sugarat_round_audio_init(void) {
  if (s_tx)
    return ESP_OK;
  const gpio_config_t pa = {.pin_bit_mask = 1ULL << SUGARAT_ROUND_PIN_SPK_PA,
                            .mode = GPIO_MODE_INPUT_OUTPUT};
  ESP_RETURN_ON_ERROR(gpio_config(&pa), TAG, "PA pin");
  gpio_set_level(SUGARAT_ROUND_PIN_SPK_PA, 0);

  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,
                                                      I2S_ROLE_MASTER);
  chan.dma_desc_num = 6;
  chan.dma_frame_num = 240;
  ESP_RETURN_ON_ERROR(i2s_new_channel(&chan, &s_tx, NULL), TAG, "channel");
  i2s_std_config_t std = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SUGARAT_ROUND_AUDIO_SAMPLE_RATE),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                      I2S_SLOT_MODE_STEREO),
      .gpio_cfg = {.mclk = SUGARAT_ROUND_PIN_SPK_MCLK,
                   .bclk = SUGARAT_ROUND_PIN_SPK_BCLK,
                   .ws = SUGARAT_ROUND_PIN_SPK_WS,
                   .dout = SUGARAT_ROUND_PIN_SPK_DOUT,
                   .din = I2S_GPIO_UNUSED},
  };
  std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;
  ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std), TAG, "std mode");
  return i2s_channel_enable(s_tx);
}

esp_err_t sugarat_round_audio_write(const int16_t *frames, size_t frame_count,
                              uint32_t timeout_ms) {
  ESP_RETURN_ON_FALSE(s_tx, ESP_ERR_INVALID_STATE, TAG, "not initialised");
  if (!s_pa_on) {
    ESP_RETURN_ON_ERROR(write_silence(80), TAG, "pre-roll");
    gpio_set_level(SUGARAT_ROUND_PIN_SPK_PA, 1);
    s_pa_on = true;
    ESP_RETURN_ON_ERROR(write_silence(50), TAG, "settle");
  }
  size_t written = 0;
  return i2s_channel_write(s_tx, frames, frame_count * 2 * sizeof(int16_t),
                           &written, timeout_ms);
}

esp_err_t sugarat_round_audio_idle(void) {
  if (!s_tx || !s_pa_on)
    return ESP_OK;
  ESP_RETURN_ON_ERROR(write_silence(60), TAG, "tail");
  gpio_set_level(SUGARAT_ROUND_PIN_SPK_PA, 0);
  s_pa_on = false;
  return ESP_OK;
}

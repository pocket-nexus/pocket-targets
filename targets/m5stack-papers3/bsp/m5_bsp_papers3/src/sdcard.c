/* SPDX-License-Identifier: MIT */
#include "m5_papers3/bsp.h"

#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "m5_papers3_sd";

static bool s_mounted = false;
static sdmmc_card_t *s_card = NULL;

esp_err_t m5_papers3_sdcard_init(void) {
  if (s_mounted) {
    return ESP_OK;
  }

  spi_bus_config_t bus_cfg = {
      .mosi_io_num = M5_PAPERS3_SD_MOSI_GPIO,
      .miso_io_num = M5_PAPERS3_SD_MISO_GPIO,
      .sclk_io_num = M5_PAPERS3_SD_SCK_GPIO,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
      .max_transfer_sz = 16384,
  };
  esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    ESP_LOGW(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(err));
    return err;
  }

  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI2_HOST;
  host.max_freq_khz = SDMMC_FREQ_DEFAULT;

  sdspi_device_config_t slot_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot_cfg.gpio_cs = M5_PAPERS3_SD_CS_GPIO;
  slot_cfg.host_id = SPI2_HOST;

  esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
      .format_if_mount_failed = false,
      .max_files = 8,
      .allocation_unit_size = 16 * 1024,
  };

  err = esp_vfs_fat_sdspi_mount(M5_PAPERS3_SD_MOUNT_POINT, &host, &slot_cfg,
                                &mount_cfg, &s_card);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "SD mount failed (%s) — continuing without SD card",
             esp_err_to_name(err));
    return err;
  }

  s_mounted = true;
  const uint64_t mb = ((uint64_t)s_card->csd.capacity) * s_card->csd.sector_size /
                      (1024ULL * 1024ULL);
  ESP_LOGI(TAG, "SD card mounted at %s (%llu MB)", M5_PAPERS3_SD_MOUNT_POINT,
           (unsigned long long)mb);
  return ESP_OK;
}

bool m5_papers3_sdcard_mounted(void) { return s_mounted; }

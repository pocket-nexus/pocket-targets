/*
 * SPDX-FileCopyrightText: 2026 pocket-targets contributors
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * The 480 x 800 e-paper panel. A task on core 0 drives the panel towards the
 * content the application writes. By default grays develop when a block is
 * still. CONFIG_M5_PAPERMONO_EPD_1BPP uses the black mask for every frame
 * and drives changes between pairs of committed images.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "m5_papermono/epd_block.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Called by m5_papermono_init. Clears the panel in the background. */
esp_err_t m5_papermono_epd_start(void);

/* Write blocks and commit them from a single task. */
void m5_papermono_epd_write(unsigned row, unsigned column, const m5_papermono_epd_block *content);
/* Call after the last block. In 1 bpp mode this publishes a complete frame. */
void m5_papermono_epd_commit(void);

/* Clear the screen and restore the latest image. Only grayscale mode also
 * cleans frequently changed blocks automatically when they are still. */
void m5_papermono_epd_clean(void);

/* Show gray patches or 1 bpp dot densities for `ms`, or until the next clean. */
void m5_papermono_epd_chart(uint32_t ms);

/* Wait until the panel shows what was written, grays included, and switch its
 * supply off: before the board sleeps or loses power. New content switches it on
 * again. ESP_ERR_TIMEOUT: the content still changes after `timeout_ms`. */
esp_err_t m5_papermono_epd_rest(uint32_t timeout_ms);

typedef struct {
  uint32_t scans;        /* activations since boot */
  uint32_t long_scans;   /* of them with 4 driving frames */
  uint32_t short_scans;  /* with 2 */
  uint32_t gray_scans;   /* that developed grays */
  uint32_t faults;       /* the controller did not finish a scan in time */
  uint32_t frame_us;     /* measured length of one frame, 0 before it is known */
  uint32_t overhead_us;  /* BUSY time of a scan besides its frames */
  uint32_t period_us;    /* time from the last scan's start to the one before it */
  uint32_t write_us;     /* time to compute and send the last scan's RAM contents */
  uint32_t write_bytes;
} m5_papermono_epd_stats;
void m5_papermono_epd_stats_get(m5_papermono_epd_stats *out);

#ifdef __cplusplus
}
#endif

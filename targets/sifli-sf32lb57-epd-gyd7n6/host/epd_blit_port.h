/* SPDX-License-Identifier: MIT */
/* The engine as epd_blit.c uses it. The host tests define EPD_BLIT_TEST and
 * implement the same functions with a model of the engine and of the data
 * cache. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One run: `width` by `height` texels through the palette over as many pixels.
 * A color of alpha 255 is written as RGB565; one of alpha 0 leaves its pixel. */
typedef struct {
  const uint8_t *texels; /* the first texel */
  uint32_t texel_stride; /* bytes from one row of texels to the next */
  uint8_t *pixels;       /* the first pixel */
  uint32_t stride;       /* bytes from one row of pixels to the next */
  uint32_t width, height;
} epd_blit_job;

/* The longest side of a run, and the longest row of a layer. */
#define EPD_BLIT_SIDE 504u
#define EPD_BLIT_STRIDE 0x7fffu

#ifdef EPD_BLIT_TEST

/* Turn the engine on. False: it has lost its palette. */
bool epd_blit_port_open(void);
void epd_blit_port_close(void);
/* The palette, 256 colors of 0xAARRGGBB. The SF32LB57 holds one. */
void epd_blit_port_table(const uint32_t *colors);
/* False: the run did not end, and the engine has lost its palette. */
bool epd_blit_port_run(const epd_blit_job *job);
/* Make bytes the CPU wrote visible to the engine. */
void epd_blit_port_clean(const uint8_t *data, size_t size);
/* Can the engine write to the address without the CPU reading old bytes? */
bool epd_blit_port_direct(const uint8_t *data);
uint32_t epd_blit_port_cycles(void);

#else

#include "bf0_hal.h"
#include "board.h"
#include "register.h"

/* The engine is this file's alone: the board has no other user of it, and its
 * interrupt stays off. A set EOF_IRQ_MASK lets the end of a run set the flag
 * that is polled, and tells that the engine has not been reset since. */
static inline bool epd_blit_port_open(void) {
  HAL_RCC_EnableModule(RCC_MOD_EPIC);
  if ((hwp_epic->SETTING & EPIC_SETTING_EOF_IRQ_MASK) != 0u)
    return true;
  NVIC_DisableIRQ(EPIC_IRQn);
  hwp_epic->SETTING |= EPIC_SETTING_EOF_IRQ_MASK;
  return false;
}

static inline void epd_blit_port_close(void) { HAL_RCC_DisableModule(RCC_MOD_EPIC); }

static inline void epd_blit_port_table(const uint32_t *colors) {
  volatile uint32_t *const to = (volatile uint32_t *)((uint32_t)hwp_epic + 0x400u);
  for (unsigned i = 0; i < 256u; ++i)
    to[i] = colors[i];
}

static inline uint32_t epd_blit_port_cycles(void) { return HAL_DBG_DWT_GetCycles(); }

static inline bool epd_blit_port_run(const epd_blit_job *job) {
  EPIC_TypeDef *const epic = hwp_epic;
  const uint32_t corner = (job->width - 1u) << EPIC_CANVAS_BR_POS_X1_Pos |
                          (job->height - 1u) << EPIC_CANVAS_BR_POS_Y1_Pos;
  /* The field positions of the canvas are those of every layer. */
  _Static_assert(EPIC_CANVAS_BR_POS_X1_Pos == EPIC_L0_BR_POS_X1_Pos &&
                     EPIC_CANVAS_BR_POS_Y1_Pos == EPIC_L0_BR_POS_Y1_Pos &&
                     EPIC_L1_CFG_ACTIVE == EPIC_L0_CFG_ACTIVE &&
                     EPIC_L1_CFG_ALPHA_Pos == EPIC_L0_CFG_ALPHA_Pos &&
                     EPIC_L1_CFG_WIDTH_Pos == EPIC_L0_CFG_WIDTH_Pos,
                 "layers");
  const uint32_t pixels = HCPU_MPI_SBUS_ADDR((uint32_t)job->pixels);
  epic->CANVAS_TL_POS = 0;
  epic->CANVAS_BR_POS = corner;
  epic->CANVAS_BG = 0;
  epic->VL_CFG = 0;
  epic->L2_CFG = 0;
  epic->COENG_CFG = 0;
  epic->DITHER_CONF = 0;
  /* The pixels themselves below, the texels over them. A palette without an
   * alpha of 0 covers every pixel, and the run is still shorter with the layer
   * below than without it: 21,100 against 24,400 cycles for 256 by 32. */
  epic->L0_TL_POS = 0;
  epic->L0_BR_POS = corner;
  epic->L0_SRC = pixels;
  epic->L0_FILL = 0;
  epic->L0_CFG = EPIC_L0_CFG_ACTIVE | EPIC_L0_CFG_FMT_RGB565 | 255u << EPIC_L0_CFG_ALPHA_Pos |
                 job->stride << EPIC_L0_CFG_WIDTH_Pos;
  epic->L1_TL_POS = 0;
  epic->L1_BR_POS = corner;
  epic->L1_SRC = HCPU_MPI_SBUS_ADDR((uint32_t)job->texels);
  epic->L1_FILL = 0;
  epic->L1_CFG = EPIC_L0_CFG_ACTIVE | EPIC_L0_CFG_FMT_L8 | 255u << EPIC_L0_CFG_ALPHA_Pos |
                 job->texel_stride << EPIC_L0_CFG_WIDTH_Pos;
  MODIFY_REG(epic->AHB_CTRL,
             EPIC_AHB_CTRL_DESTINATION_Msk | EPIC_AHB_CTRL_O_FORMAT_Msk | EPIC_AHB_CTRL_GREY_ORDER,
             EPIC_AHB_CTRL_DEST_RAM | EPIC_AHB_CTRL_O_FMT_RGB565);
  epic->AHB_MEM = pixels;
  epic->AHB_STRIDE = job->stride - 2u * job->width;
  const uint32_t ended = EPIC_EOF_IRQ_IRQ_CAUSE | EPIC_EOF_IRQ_IRQ_STATUS;
  epic->EOF_IRQ = ended;
  /* 2 to 4 cycles of the CPU per pixel. Other threads and the frame interrupt
   * take time from the wait, not from the engine. */
  const uint32_t limit = job->width * job->height * 64u + SystemCoreClock / 100u;
  const uint32_t started = HAL_DBG_DWT_GetCycles();
  epic->COMMAND = EPIC_COMMAND_START;
  while ((epic->EOF_IRQ & ended) == 0u)
    if (HAL_DBG_DWT_GetCycles() - started > limit) {
      if ((epic->EOF_IRQ & ended) != 0u)
        break; /* this thread was away for the whole of the limit */
      HAL_RCC_ResetModule(RCC_MOD_EPIC);
      return false;
    }
  epic->EOF_IRQ = ended;
  return true;
}

static inline void epd_blit_port_clean(const uint8_t *data, size_t size) {
  mpu_dcache_clean((void *)data, (uint32_t)size);
}

/* The data cache holds PSRAM and nothing below it. */
static inline bool epd_blit_port_direct(const uint8_t *data) { return !IS_DCACHED_RAM(data); }

#endif

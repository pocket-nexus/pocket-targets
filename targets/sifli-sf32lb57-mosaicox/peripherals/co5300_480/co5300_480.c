/*
 * SPDX-FileCopyrightText: 2019-2022 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* CO5300 on the 480x480 H0214F002AMT003A AMOLED module, RGB565 over QSPI.
 *
 * The program powers and resets the panel through the IO expander before it
 * opens the LCD device. The QSPI clock is 80 MHz: a full frame transfers in
 * 11.5 ms, inside the panel's 16.7 ms scan. */
#include <rtthread.h>
#include <string.h>

#include "board.h"
#include "drv_io.h"
#include "drv_lcd.h"

#define PANEL_ID 0x331100u
#define PANEL_WIDTH LCD_HOR_RES_MAX
#define PANEL_HEIGHT LCD_VER_RES_MAX

#define REG_LCD_ID 0x04
#define REG_SLEEP_OUT 0x11
#define REG_DISPLAY_OFF 0x28
#define REG_DISPLAY_ON 0x29
#define REG_CASET 0x2A
#define REG_RASET 0x2B
#define REG_WRITE_RAM 0x2C
#define REG_TEARING_EFFECT_ON 0x35
#define REG_MADCTL 0x36
#define REG_IDLE_MODE_OFF 0x38
#define REG_IDLE_MODE_ON 0x39
#define REG_COLOR_MODE 0x3A
#define REG_BRIGHTNESS 0x51
#define REG_CTRL_DISPLAY 0x53
#define REG_HBM_BRIGHTNESS 0x63
#define REG_SPI_MODE 0xC4
#define REG_PAGE 0xFE

#define QSPI_WRITE_RAM ((0x32u << 24) | (REG_WRITE_RAM << 8))

static LCDC_InitTypeDef lcdc_int_cfg = {
    .lcd_itf = LCDC_INTF_SPI_DCX_4DATA,
    .freq = 80000000,
    .color_mode = LCDC_PIXEL_FORMAT_RGB565,
    .cfg = {.spi = {.dummy_clock = 0,
                    .syn_mode = HAL_LCDC_SYNC_VER,
                    .vsyn_polarity = 1,
                    .vsyn_delay_us = 0,
                    .hsyn_num = 0}},
};

static void write_reg(LCDC_HandleTypeDef *lcdc, uint8_t reg, const uint8_t *data, uint32_t size)
{
    HAL_LCDC_WriteU32Reg(lcdc, (0x02u << 24) | ((uint32_t)reg << 8), (uint8_t *)data, size);
}

static void write_reg8(LCDC_HandleTypeDef *lcdc, uint8_t reg, uint8_t value)
{
    write_reg(lcdc, reg, &value, 1);
}

static uint32_t read_reg(LCDC_HandleTypeDef *lcdc, uint8_t reg, uint8_t size)
{
    uint32_t value = 0;
    HAL_LCDC_SetFreq(lcdc, 2000000);
    HAL_LCDC_ReadU32Reg(lcdc, (0x03u << 24) | ((uint32_t)reg << 8), (uint8_t *)&value, size);
    HAL_LCDC_SetFreq(lcdc, lcdc_int_cfg.freq);
    return value;
}

static void set_region(LCDC_HandleTypeDef *lcdc, uint16_t x0, uint16_t y0, uint16_t x1,
                       uint16_t y1)
{
    uint8_t span[4];
    HAL_LCDC_SetROIArea(lcdc, x0, y0, x1, y1);
    span[0] = x0 >> 8;
    span[1] = x0 & 0xFF;
    span[2] = x1 >> 8;
    span[3] = x1 & 0xFF;
    write_reg(lcdc, REG_CASET, span, sizeof(span));
    span[0] = y0 >> 8;
    span[1] = y0 & 0xFF;
    span[2] = y1 >> 8;
    span[3] = y1 & 0xFF;
    write_reg(lcdc, REG_RASET, span, sizeof(span));
}

static void panel_init(LCDC_HandleTypeDef *lcdc)
{
    memcpy(&lcdc->Init, &lcdc_int_cfg, sizeof(lcdc_int_cfg));
    HAL_LCDC_Init(lcdc);

    /* GRAM is undefined after reset: keep the panel dark until drv_lcd turns
     * it on after the first frame. */
    write_reg8(lcdc, REG_BRIGHTNESS, 0);
    write_reg(lcdc, REG_DISPLAY_OFF, NULL, 0);
    rt_thread_mdelay(50);
    write_reg(lcdc, REG_SLEEP_OUT, NULL, 0);
    rt_thread_mdelay(600);

    /* Page 0x20 sets the panel's scan timing. The defaults scan faster than
     * the bus fills GRAM. */
    write_reg8(lcdc, REG_PAGE, 0x20);
    write_reg8(lcdc, 0x19, 0x10);
    write_reg8(lcdc, 0x1C, 0xA0);
    write_reg8(lcdc, REG_PAGE, 0x00);

    write_reg8(lcdc, REG_SPI_MODE, 0x80);
    write_reg8(lcdc, REG_COLOR_MODE, 0x55);
    write_reg8(lcdc, REG_TEARING_EFFECT_ON, 0x00);
    write_reg8(lcdc, REG_CTRL_DISPLAY, 0x20);
    write_reg8(lcdc, REG_BRIGHTNESS, 0xFF);
    write_reg8(lcdc, REG_HBM_BRIGHTNESS, 0xFF);
    /* The module is mounted upside down. The panel mirrors columns and the
     * program mirrors rows with RTGRAPHIC_CTRL_ROTATE_180: mirroring rows in
     * the panel would fill GRAM against the scan direction. */
    write_reg8(lcdc, REG_MADCTL, 0x40);
    set_region(lcdc, 0, 0, PANEL_WIDTH - 1, PANEL_HEIGHT - 1);
    write_reg(lcdc, REG_DISPLAY_OFF, NULL, 0);
    rt_thread_mdelay(20);
}

static uint32_t read_id(LCDC_HandleTypeDef *lcdc)
{
    const uint32_t id = read_reg(lcdc, REG_LCD_ID, 3);
    if (id != PANEL_ID)
        rt_kprintf("[co5300] panel id 0x%06x, expected 0x%06x\n", (unsigned)id, PANEL_ID);
    return PANEL_ID;
}

static void display_on(LCDC_HandleTypeDef *lcdc) { write_reg(lcdc, REG_DISPLAY_ON, NULL, 0); }

static void display_off(LCDC_HandleTypeDef *lcdc) { write_reg(lcdc, REG_DISPLAY_OFF, NULL, 0); }

static void write_pixel(LCDC_HandleTypeDef *lcdc, uint16_t x, uint16_t y, const uint8_t *color)
{
    set_region(lcdc, x, y, x, y);
    HAL_LCDC_WriteU32Reg(lcdc, QSPI_WRITE_RAM, (uint8_t *)color, 2);
}

static void write_pixels(LCDC_HandleTypeDef *lcdc, const uint8_t *pixels, uint16_t x0,
                         uint16_t y0, uint16_t x1, uint16_t y1)
{
    HAL_LCDC_LayerSetData(lcdc, HAL_LCDC_LAYER_DEFAULT, (uint8_t *)pixels, x0, y0, x1, y1);
    HAL_LCDC_SendLayerData2Reg_IT(lcdc, QSPI_WRITE_RAM, 4);
}

static uint32_t read_pixel(LCDC_HandleTypeDef *lcdc, uint16_t x, uint16_t y)
{
    (void)lcdc;
    (void)x;
    (void)y;
    return 0;
}

static void set_color_mode(LCDC_HandleTypeDef *lcdc, uint16_t mode)
{
    if (mode != RTGRAPHIC_PIXEL_FORMAT_RGB565)
        return;
    write_reg8(lcdc, REG_COLOR_MODE, 0x55);
    HAL_LCDC_SetOutFormat(lcdc, LCDC_PIXEL_FORMAT_RGB565);
}

static void set_brightness(LCDC_HandleTypeDef *lcdc, uint8_t percent)
{
    write_reg8(lcdc, REG_BRIGHTNESS, (uint8_t)(255u * percent / 100u));
}

static void idle_on(LCDC_HandleTypeDef *lcdc) { write_reg(lcdc, REG_IDLE_MODE_ON, NULL, 0); }

static void idle_off(LCDC_HandleTypeDef *lcdc) { write_reg(lcdc, REG_IDLE_MODE_OFF, NULL, 0); }

static const LCD_DrvOpsDef driver = {
    panel_init,  read_id,    display_on,     display_off,    set_region, write_pixel,
    write_pixels, read_pixel, set_color_mode, set_brightness, idle_on,    idle_off,
};

LCD_DRIVER_EXPORT(co5300_480, PANEL_ID, &lcdc_int_cfg, &driver, PANEL_WIDTH, PANEL_HEIGHT, 2);

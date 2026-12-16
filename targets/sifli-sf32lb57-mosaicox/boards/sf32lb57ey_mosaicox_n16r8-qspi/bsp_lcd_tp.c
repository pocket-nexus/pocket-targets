/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "bsp_board.h"

#ifndef TOUCH_RESET_PIN
    #define TOUCH_RESET_PIN     (-1)
#endif

#define LCD_RESET_PIN           (-1)

/*
 * LCD power and reset are controlled by the TCA9555 IO expander:
 *   P17 = LCD_PWR_EN
 *   P16 = LCD_RESET
 *
 * The application sets both pins before opening the LCD.
 *
 * Do not drive PA00 here: PA00 is the boot-mode strap.
 */
extern void BSP_GPIO_Set(int pin, int val, int is_porta);

void BSP_LCD_Reset(uint8_t high1_low0)
{
#if (LCD_RESET_PIN >= 0)
    BSP_GPIO_Set(LCD_RESET_PIN, high1_low0, 1);
#else
    (void)high1_low0;
#endif
}


void BSP_LCD_PowerDown(void)
{
#if (LCD_RESET_PIN >= 0)
    BSP_LCD_Reset(0);
#endif
}

static void QSPI_PIN_Set(int pad, pin_function func, int flags, int hcpu)
{
    HAL_PIN_Set(pad, func, flags, hcpu);
    /* Use the 12 mA drive setting for the QSPI clock and data pins. */
    HAL_PIN_Set_DS0(pad, 1, 1);
    HAL_PIN_Set_DS1(pad, 1, 1);
}

void BSP_LCD_PowerUp(void)
{
#ifdef BSP_LCDC_USING_QADSPI

    QSPI_PIN_Set(PAD_PA48, LCDC1_MATRIX_SPI_CLK,  PIN_NOPULL, 1);
    HAL_PIN_Set(PAD_PA51, LCDC1_MATRIX_SPI_CS,     PIN_NOPULL, 1);
    QSPI_PIN_Set(PAD_PA47, LCDC1_MATRIX_SPI_DIO0, PIN_NOPULL, 1);
    QSPI_PIN_Set(PAD_PA52, LCDC1_MATRIX_SPI_DIO1, PIN_NOPULL, 1);
    QSPI_PIN_Set(PAD_PA49, LCDC1_MATRIX_SPI_DIO2, PIN_NOPULL, 1);
    QSPI_PIN_Set(PAD_PA53, LCDC1_MATRIX_SPI_DIO3, PIN_NOPULL, 1);
    HAL_PIN_Set(PAD_PA54, LCDC1_MATRIX_SPI_TE,     PIN_NOPULL, 1);

    /* LCD backlight is controlled by an external IO expander, not SoC PWM. */
#endif /* BSP_LCDC_USING_QADSPI */

    HAL_RCC_HCPU_ClockSelect(RCC_CLK_MOD_LCDC, RCC_CLK_LCDC_SYSCLK);
}

/*
 * Touch reset is controlled by the TCA9555 IO expander:
 *   P14 = TP_RST (active low)
 *
 * The expander driver lives in the application, so the board provides a
 * weak hook that the application overrides in panel.c.
 */
__WEAK void BSP_TP_ResetBoard(uint8_t high1_low0)
{
    (void)high1_low0;
}

void BSP_TP_PowerUp(void)
{
#if (TOUCH_RESET_PIN >= 0)
    HAL_PIN_Set(PAD_PA00 + TOUCH_RESET_PIN, GPIO_A0 + TOUCH_RESET_PIN, PIN_NOPULL, 1);
    BSP_GPIO_Set(TOUCH_RESET_PIN, 1, 1);
#else
    BSP_TP_Reset(1);
#endif

    // TP irq pin
    HAL_PIN_Set(PAD_PA00 + TOUCH_IRQ_PIN, GPIO_A0 + TOUCH_IRQ_PIN, PIN_PULLUP, 1);
}

void BSP_TP_PowerDown(void)
{
#if (TOUCH_RESET_PIN >= 0)
    BSP_GPIO_Set(TOUCH_RESET_PIN, 0, 1);
#else
    BSP_TP_Reset(0);
#endif
}

void BSP_TP_Reset(uint8_t high1_low0)
{
#if (TOUCH_RESET_PIN >= 0)
    BSP_GPIO_Set(TOUCH_RESET_PIN, high1_low0, 1);
#else
    BSP_TP_ResetBoard(high1_low0);
#endif
}

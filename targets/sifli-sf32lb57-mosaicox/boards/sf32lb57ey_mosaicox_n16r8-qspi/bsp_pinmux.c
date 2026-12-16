/*
 * SPDX-FileCopyrightText: 2019-2022 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "bsp_board.h"

/* Pins every program on this board needs. The SDK muxes UART1 itself and
 * bsp_lcd_tp.c muxes the display when the LCD device opens. */
void BSP_PIN_Init(void)
{
#ifdef SOC_BF0_HCPU
    /* Touch controller */
    HAL_PIN_Set(PAD_PA46, I2C1_SDA, PIN_PULLUP, 1);
    HAL_PIN_Set(PAD_PA50, I2C1_SCL, PIN_PULLUP, 1);

    /* TCA9555 IO expander, IMU and magnetometers */
    HAL_PIN_Set(PAD_PA24, I2C2_SCL, PIN_PULLUP, 1);
    HAL_PIN_Set(PAD_PA25, I2C2_SDA, PIN_PULLUP, 1);

#ifdef BSP_USING_SDMMC1
    HAL_PIN_Set(PAD_PA08, SD1_CLK,  PIN_NOPULL, 1);
    HAL_PIN_Set(PAD_PA09, SD1_CMD,  PIN_PULLUP, 1);
    HAL_PIN_Set(PAD_PA10, SD1_DIO0, PIN_PULLUP, 1);
    HAL_PIN_Set(PAD_PA11, SD1_DIO1, PIN_PULLUP, 1);
    HAL_PIN_Set(PAD_PA06, SD1_DIO2, PIN_PULLUP, 1);
    HAL_PIN_Set(PAD_PA07, SD1_DIO3, PIN_PULLUP, 1);
#endif
#endif
}

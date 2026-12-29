/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* TPS65185 e-paper PMIC on I2C1, address 0x68. Changed from epd_tps.{h,c} of
 * OpenSiFli/SiFli-EPD-Platform. Every call sleeps; call from one thread. */
#ifndef EPD_PMIC_H
#define EPD_PMIC_H

#include <rtthread.h>
#include <stdbool.h>
#include <stdint.h>

/* The panel's VCOM in mV below ground, in steps of 10. */
#define EPD_PMIC_VCOM_MIN_MV 1200u
#define EPD_PMIC_VCOM_MAX_MV 2800u
/* A value from here on in the EEPROM is a calibration. The chip leaves TI with
 * 1250. SiFli-EPD-Platform has the same limit. */
#define EPD_PMIC_CALIBRATED_MIN_MV 1300u

/* Checks the chip and leaves it asleep. VCOM is the calibration in the chip's
 * EEPROM, or `fallback_mv` when it has none. */
rt_err_t epd_pmic_init(uint16_t fallback_mv);
/* The VCOM of the next epd_pmic_on, which writes it to the chip's registers
 * unless it is the EEPROM's. Call it with the rails off. */
rt_err_t epd_pmic_set_vcom(uint16_t vcom_mv);
/* Writes the calibration to the EEPROM, reads it back after a reset of the chip
 * and uses it from the next epd_pmic_on. Nothing is written when the EEPROM has
 * the value. It takes up to 1 s with the rails off; power must not fail. The
 * EEPROM takes 100 writes. */
rt_err_t epd_pmic_burn_vcom(uint16_t vcom_mv);
/* These two may be called from any thread. */
uint16_t epd_pmic_vcom(void);
uint16_t epd_pmic_eeprom_vcom(void);
static inline bool epd_pmic_calibrated(uint16_t eeprom_mv)
{
    return eeprom_mv >= EPD_PMIC_CALIBRATED_MIN_MV && eeprom_mv <= EPD_PMIC_VCOM_MAX_MV;
}
/* Brings up VGL, VNEG, VGH and VPOS, then VCOM. On failure every rail is off. */
rt_err_t epd_pmic_on(void);
bool epd_pmic_good(void);
/* VCOM off, rails down in reverse order, 150 ms of discharge, then sleep. */
void epd_pmic_off(void);

#endif

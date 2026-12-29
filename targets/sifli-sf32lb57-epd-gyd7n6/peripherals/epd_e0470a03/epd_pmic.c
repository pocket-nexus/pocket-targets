/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Changed from epd_tps.c of OpenSiFli/SiFli-EPD-Platform at 9ecfa95c: power-up
 * and its wait are one call, and there is no standby state. Register values and
 * delays are the original's. The EEPROM code is changed from the same file at
 * 28b4cec0. Registers: TI SLVSAQ8G, section 8.6. */

#include "epd_pmic.h"

#include <rtdevice.h>

#include "board.h"

#define DBG_TAG "epd.pmic"
#define DBG_LVL DBG_WARNING
#include <rtdbg.h>

#define ADDRESS 0x68
#define REG_ENABLE 0x01
#define REG_VADJ 0x02
#define REG_VCOM1 0x03
#define REG_VCOM2 0x04
#define REG_INT1 0x07
#define REG_INT2 0x08
#define REG_UPSEQ0 0x09
#define REG_PG 0x0f
#define REG_REVID 0x10
#define PG_ALL_RAILS 0xfa
#define VCOM2_PROG 0x40
#define INT1_PRGC 0x01
#define WAKEUP_MS 10
#define VCOM_ON_MS 10
#define VCOM_OFF_MS 5
#define DISCHARGE_MS 150
#define RECOVERY_DISCHARGE_MS 40
/* WAKEUP low until the chip has discharged its rails and lost its registers. */
#define RESET_MS 200
#define BURN_TIMEOUT_MS 500
#define BURN_POLL_MS 5
#define POWERUP_ATTEMPT_MS 120
#define POWERUP_ATTEMPTS 3
#define PG_POLL_MS 2

static struct rt_i2c_bus_device *bus;
static uint16_t vcom, eeprom_vcom;

static rt_err_t read_reg(rt_uint8_t reg, rt_uint8_t *value)
{
    struct rt_i2c_msg msg[2] = {
        {.addr = ADDRESS, .flags = RT_I2C_WR, .len = 1, .buf = &reg},
        {.addr = ADDRESS, .flags = RT_I2C_RD, .len = 1, .buf = value},
    };
    return bus && rt_i2c_transfer(bus, msg, 2) == 2 ? RT_EOK : -RT_ERROR;
}

static rt_err_t write_reg(rt_uint8_t reg, rt_uint8_t value)
{
    rt_uint8_t data[2] = {reg, value};
    struct rt_i2c_msg msg = {.addr = ADDRESS, .flags = RT_I2C_WR, .len = 2, .buf = data};
    return rt_i2c_transfer(bus, &msg, 1) == 1 ? RT_EOK : -RT_ERROR;
}

static rt_err_t write_checked(rt_uint8_t reg, rt_uint8_t value)
{
    rt_uint8_t actual = 0;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (write_reg(reg, value) == RT_EOK && read_reg(reg, &actual) == RT_EOK &&
            actual == value)
            return RT_EOK;
        rt_thread_mdelay(2);
    }
    LOG_E("register 0x%02x: wrote %02x, read %02x", reg, value, actual);
    return -RT_ERROR;
}

static rt_err_t write_vcom(uint16_t mv)
{
    if (write_checked(REG_VCOM1, (mv / 10) & 0xff) != RT_EOK ||
        write_checked(REG_VCOM2, (mv / 10) >> 8) != RT_EOK)
        return -RT_ERROR;
    return RT_EOK;
}

/* WAKEUP low resets the registers. As the chip wakes it loads VCOM from its
 * EEPROM; only another one has to be written, to the registers. */
static rt_err_t configure(void)
{
    /* Power-up order VGL, VNEG, VGH, VPOS; power-down in reverse. */
    static const rt_uint8_t sequence[] = {0xb1, 0x00, 0x4e, 0x84};
    for (rt_uint8_t i = 0; i < sizeof(sequence); ++i)
        if (write_checked(REG_UPSEQ0 + i, sequence[i]) != RT_EOK) return -RT_ERROR;
    if (write_checked(REG_VADJ, 0x03) != RT_EOK) return -RT_ERROR;
    return vcom == eeprom_vcom ? RT_EOK : write_vcom(vcom);
}

static void sleep_chip(rt_uint32_t discharge_ms)
{
    rt_pin_write(EPD_TPS_PWRCOM_PIN, 0);
    rt_thread_mdelay(VCOM_OFF_MS);
    rt_pin_write(EPD_TPS_PWRUP_PIN, 0);
    /* WAKEUP stays high while the PMIC takes the rails down. */
    rt_thread_mdelay(discharge_ms);
    rt_pin_write(EPD_TPS_WAKEUP_PIN, 0);
    rt_thread_mdelay(WAKEUP_MS);
}

static rt_err_t wake_chip(void)
{
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        rt_pin_write(EPD_TPS_WAKEUP_PIN, 1);
        rt_thread_mdelay(WAKEUP_MS);
        if (configure() == RT_EOK) return RT_EOK;
        rt_pin_write(EPD_TPS_WAKEUP_PIN, 0);
        rt_thread_mdelay(WAKEUP_MS);
    }
    return -RT_ERROR;
}

/* What the chip loads as it wakes from a reset. Call it with the rails off, and
 * nothing written since. Leaves the chip asleep. */
static rt_err_t read_eeprom(uint16_t *mv)
{
    rt_uint8_t low = 0, high = 0;
    rt_pin_write(EPD_TPS_WAKEUP_PIN, 0);
    rt_thread_mdelay(RESET_MS);
    rt_pin_write(EPD_TPS_WAKEUP_PIN, 1);
    rt_thread_mdelay(WAKEUP_MS);
    const rt_err_t err = read_reg(REG_VCOM1, &low) == RT_EOK && read_reg(REG_VCOM2, &high) == RT_EOK
                             ? RT_EOK : -RT_ERROR;
    rt_pin_write(EPD_TPS_WAKEUP_PIN, 0);
    rt_thread_mdelay(WAKEUP_MS);
    if (err == RT_EOK) *mv = (uint16_t)((low | (high & 1u) << 8) * 10u);
    return err;
}

/* TI SLVSAQ8G, 8.3.7.2: VCOM to the registers, PROG, then wait for PRGC. The
 * registers are zero before the reset, so what comes back is the EEPROM's. */
static rt_err_t program_eeprom(uint16_t mv)
{
    rt_uint8_t int1 = 0, vcom2 = VCOM2_PROG;
    bool done = false;
    if (write_vcom(mv) != RT_EOK || read_reg(REG_INT1, &int1) != RT_EOK ||
        write_reg(REG_VCOM2, (rt_uint8_t)((mv / 10) >> 8 | VCOM2_PROG)) != RT_EOK)
        return -RT_ERROR;
    const rt_tick_t started = rt_tick_get();
    do
    {
        rt_thread_mdelay(BURN_POLL_MS);
        /* Reading INT1 clears it. */
        if (read_reg(REG_INT1, &int1) == RT_EOK && (int1 & INT1_PRGC)) done = true;
        if (done && read_reg(REG_VCOM2, &vcom2) == RT_EOK && !(vcom2 & VCOM2_PROG))
            return write_vcom(0);
    } while (rt_tick_get() - started < rt_tick_from_millisecond(BURN_TIMEOUT_MS));
    LOG_E("EEPROM: no end of programming, INT1=%02x VCOM2=%02x", int1, vcom2);
    return -RT_ERROR;
}

rt_err_t epd_pmic_burn_vcom(uint16_t vcom_mv)
{
    uint16_t stored = 0;
    if (!epd_pmic_calibrated(vcom_mv) || vcom_mv % 10u != 0) return -RT_EINVAL;
    if (!bus || read_eeprom(&stored) != RT_EOK) return -RT_ERROR;
    if (stored != vcom_mv)
    {
        rt_pin_write(EPD_TPS_WAKEUP_PIN, 1);
        rt_thread_mdelay(WAKEUP_MS);
        const rt_err_t err = program_eeprom(vcom_mv);
        /* Also after a failure: the EEPROM may have changed. */
        if (read_eeprom(&stored) != RT_EOK) return -RT_ERROR;
        eeprom_vcom = stored;
        if (err != RT_EOK || stored != vcom_mv)
        {
            LOG_E("EEPROM: %u mV wanted, %u mV read back", vcom_mv, stored);
            return -RT_ERROR;
        }
    }
    eeprom_vcom = stored;
    vcom = stored;
    return RT_EOK;
}

uint16_t epd_pmic_vcom(void) { return vcom; }
uint16_t epd_pmic_eeprom_vcom(void) { return eeprom_vcom; }

rt_err_t epd_pmic_set_vcom(uint16_t vcom_mv)
{
    if (vcom_mv < EPD_PMIC_VCOM_MIN_MV || vcom_mv > EPD_PMIC_VCOM_MAX_MV) return -RT_EINVAL;
    vcom = vcom_mv;
    return RT_EOK;
}

rt_err_t epd_pmic_init(uint16_t fallback_mv)
{
    static const rt_base_t pins[] = {EPD_TPS_PWRCOM_PIN, EPD_TPS_PWRUP_PIN, EPD_TPS_WAKEUP_PIN};
    struct rt_i2c_configuration cfg = {.mode = 0, .addr = 0, .timeout = 500, .max_hz = 400000};
    rt_uint8_t id = 0;
    if (epd_pmic_set_vcom(fallback_mv) != RT_EOK) return -RT_EINVAL;
    for (unsigned i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i)
    {
        rt_pin_mode(pins[i], PIN_MODE_OUTPUT);
        rt_pin_write(pins[i], 0);
    }
    bus = (struct rt_i2c_bus_device *)rt_device_find(EPD_TPS_I2C_DEVICE_NAME);
    if (!bus ||
        rt_device_open((rt_device_t)bus, RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_TX |
                                             RT_DEVICE_FLAG_INT_RX) != RT_EOK ||
        rt_i2c_configure(bus, &cfg) != RT_EOK)
    {
        LOG_E("no bus %s", EPD_TPS_I2C_DEVICE_NAME);
        bus = RT_NULL;
        return -RT_ERROR;
    }
    /* Before anything writes the registers. A reset of the SoC can come with the
     * rails up and the last VCOM in them. */
    rt_err_t err = -RT_ERROR;
    for (int attempt = 0; attempt < 3 && err != RT_EOK; ++attempt) err = read_eeprom(&eeprom_vcom);
    if (err == RT_EOK && epd_pmic_calibrated(eeprom_vcom)) vcom = eeprom_vcom;
    if (err == RT_EOK) err = wake_chip();
    if (err == RT_EOK) err = read_reg(REG_REVID, &id);
    /* TI SLVSAQ8G, table 19: the low nibble is 5 for TPS65185, 6 for TPS651851. */
    if (err == RT_EOK && (id & 0x0f) != 5 && (id & 0x0f) != 6)
    {
        LOG_E("unsupported REVID 0x%02x", id);
        err = -RT_ERROR;
    }
    rt_pin_write(EPD_TPS_WAKEUP_PIN, 0);
    rt_thread_mdelay(WAKEUP_MS);
    if (err == RT_EOK && !epd_pmic_calibrated(eeprom_vcom))
        LOG_W("VCOM is not calibrated (EEPROM %u mV): %u mV from the configuration", eeprom_vcom,
              vcom);
    return err;
}

rt_err_t epd_pmic_on(void)
{
    rt_uint8_t pg = 0, int1 = 0, int2 = 0, enable = 0;
    if (!bus) return -RT_ERROR;
    for (int attempt = 0; attempt < POWERUP_ATTEMPTS; ++attempt)
    {
        if (wake_chip() != RT_EOK) break;
        /* A latched fault keeps the rails off; reading clears it. */
        (void)read_reg(REG_INT1, &int1);
        (void)read_reg(REG_INT2, &int2);
        rt_pin_write(EPD_TPS_PWRUP_PIN, 1);
        const rt_tick_t started = rt_tick_get();
        do
        {
            if (read_reg(REG_PG, &pg) == RT_EOK && (pg & PG_ALL_RAILS) == PG_ALL_RAILS)
            {
                rt_pin_write(EPD_TPS_PWRCOM_PIN, 1);
                rt_thread_mdelay(VCOM_ON_MS);
                return RT_EOK;
            }
            rt_thread_mdelay(PG_POLL_MS);
        } while (rt_tick_get() - started < rt_tick_from_millisecond(POWERUP_ATTEMPT_MS));
        (void)read_reg(REG_INT1, &int1);
        (void)read_reg(REG_INT2, &int2);
        (void)read_reg(REG_ENABLE, &enable);
        LOG_W("power-up %d: PG=%02x INT1=%02x INT2=%02x ENABLE=%02x", attempt + 1, pg, int1,
              int2, enable);
        sleep_chip(RECOVERY_DISCHARGE_MS);
    }
    sleep_chip(DISCHARGE_MS);
    return -RT_ERROR;
}

bool epd_pmic_good(void)
{
    rt_uint8_t pg = 0;
    return read_reg(REG_PG, &pg) == RT_EOK && (pg & PG_ALL_RAILS) == PG_ALL_RAILS;
}

void epd_pmic_off(void) { sleep_chip(DISCHARGE_MS); }

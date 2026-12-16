/*
 * SPDX-FileCopyrightText: 2026 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Hynitron CST9220 / CST92xx capacitive touch controller.
 *
 * The controller uses 16-bit register addresses on I2C address 0x5A.
 * Touch reports are read from 0xD000 after switching the controller to
 * the 0xD101 report page.  Current firmware must be acknowledged with
 * 0xAB after each report; the confirmed legacy project (0x542F) reports
 * in normal mode (0xD109) and does not use the acknowledge.
 */

#include <rtthread.h>
#include "board.h"
#include "cst9220.h"
#include "drv_touch.h"
#include "drv_io.h"

#define DBG_LEVEL            DBG_INFO
#define LOG_TAG              "drv.cst9220"
#include <drv_log.h>

#define CST9220_SLAVE_ADDRESS        (0x5A)

#define CST9220_REG_REPORT           (0xD000)
#define CST9220_REG_DEBUG_MODE       (0xD101)
#define CST9220_REG_SLEEP_MODE       (0xD105)
#define CST9220_REG_NORMAL_MODE      (0xD109)
#define CST9220_REG_CHECKCODE        (0xD1FC)
#define CST9220_REG_RESOLUTION       (0xD1F8)
#define CST9220_REG_PROJECT_ID       (0xD204)

#define CST9220_CHIP_ID              (0x9220)
#define CST9220_PROJECT_ID_LEGACY    (0x542F)
#define CST9220_REPORT_ACK           (0xAB)

#define CST9220_MAX_POINTS           (2)
#define CST9220_POINT_LEN            (5)
#define CST9220_HEADER_LEN           (7)
#define CST9220_REPORT_LEN           (CST9220_MAX_POINTS * CST9220_POINT_LEN + 5)

static struct rt_i2c_bus_device *cst9220_bus;
static struct touch_drivers cst9220_driver;
static uint8_t cst9220_legacy;
static uint16_t cst9220_x_max = 480;
static uint16_t cst9220_y_max = 480;
static uint16_t cst9220_last_x;
static uint16_t cst9220_last_y;

static rt_err_t cst9220_write(uint16_t reg, const uint8_t *data, uint16_t len)
{
    uint8_t buf[3];
    struct rt_i2c_msg msg;

    if (len > 1)
    {
        return -RT_ERROR;
    }

    buf[0] = (uint8_t)(reg >> 8);
    buf[1] = (uint8_t)(reg & 0xFF);
    if (len != 0)
    {
        buf[2] = data[0];
    }

    msg.addr  = CST9220_SLAVE_ADDRESS;
    msg.flags = RT_I2C_WR;
    msg.len   = (rt_uint16_t)(2 + len);
    msg.buf   = buf;

    return (rt_i2c_transfer(cst9220_bus, &msg, 1) == 1) ? RT_EOK : -RT_ERROR;
}

static rt_err_t cst9220_write_cmd(uint16_t reg)
{
    return cst9220_write(reg, RT_NULL, 0);
}

static rt_err_t cst9220_read_reg(uint16_t reg, uint8_t *data, uint16_t len)
{
    uint8_t reg_buf[2];
    struct rt_i2c_msg msg;

    reg_buf[0] = (uint8_t)(reg >> 8);
    reg_buf[1] = (uint8_t)(reg & 0xFF);

    msg.addr  = CST9220_SLAVE_ADDRESS;
    msg.flags = RT_I2C_WR;
    msg.len   = sizeof(reg_buf);
    msg.buf   = reg_buf;

    if (rt_i2c_transfer(cst9220_bus, &msg, 1) != 1)
    {
        return -RT_ERROR;
    }

    /* The CST92xx expects the register-address write and the data read to
       be two separate transfers. */
    rt_thread_mdelay(2);

    msg.addr  = CST9220_SLAVE_ADDRESS;
    msg.flags = RT_I2C_RD;
    msg.len   = len;
    msg.buf   = data;

    return (rt_i2c_transfer(cst9220_bus, &msg, 1) == 1) ? RT_EOK : -RT_ERROR;
}

static rt_err_t cst9220_report_ack(void)
{
    uint8_t ack = CST9220_REPORT_ACK;

    return cst9220_write(CST9220_REG_REPORT, &ack, 1);
}

static void cst9220_hw_reset(void)
{
    BSP_TP_Reset(0);
    rt_thread_mdelay(10);
    BSP_TP_Reset(1);
    rt_thread_mdelay(100);
}

static void cst9220_transform(uint16_t *x, uint16_t *y)
{
#if CST9220_SWAP_XY
    {
        uint16_t tmp = *x;
        *x = *y;
        *y = tmp;
    }
#endif

#if CST9220_MIRROR_X
    if (*x < cst9220_x_max)
    {
        *x = cst9220_x_max - 1 - *x;
    }
#endif

#if CST9220_MIRROR_Y
    if (*y < cst9220_y_max)
    {
        *y = cst9220_y_max - 1 - *y;
    }
#endif

    if (*x >= cst9220_x_max)
    {
        *x = cst9220_x_max - 1;
    }
    if (*y >= cst9220_y_max)
    {
        *y = cst9220_y_max - 1;
    }
}

static rt_err_t cst9220_identify(void)
{
    uint8_t data[4];
    uint16_t project_id;
    uint16_t chip_id;
    uint16_t xres;
    uint16_t yres;

    cst9220_hw_reset();

    /* Wake the controller and select the report page. */
    cst9220_write_cmd(CST9220_REG_NORMAL_MODE);
    rt_thread_mdelay(10);
    cst9220_write_cmd(CST9220_REG_DEBUG_MODE);
    rt_thread_mdelay(10);

    if (cst9220_read_reg(CST9220_REG_CHECKCODE, data, sizeof(data)) == RT_EOK)
    {
        LOG_I("checkcode 0x%02x%02x%02x%02x",
              data[0], data[1], data[2], data[3]);
    }

    if (cst9220_read_reg(CST9220_REG_RESOLUTION, data, sizeof(data)) == RT_EOK)
    {
        xres = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
        yres = (uint16_t)data[2] | ((uint16_t)data[3] << 8);
        LOG_I("resolution %ux%u", xres, yres);
        if ((xres != 0) && (yres != 0))
        {
            cst9220_x_max = xres;
            cst9220_y_max = yres;
        }
    }

    if (cst9220_read_reg(CST9220_REG_PROJECT_ID, data, sizeof(data)) != RT_EOK)
    {
        LOG_E("read chip info failed");
        return -RT_ERROR;
    }

    project_id = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
    chip_id = (uint16_t)data[2] | ((uint16_t)data[3] << 8);
    LOG_I("chip 0x%04x, project 0x%04x", chip_id, project_id);

    if (chip_id != CST9220_CHIP_ID)
    {
        LOG_E("unsupported chip id 0x%04x", chip_id);
        return -RT_ERROR;
    }

    cst9220_legacy = (project_id == CST9220_PROJECT_ID_LEGACY) ? 1 : 0;
    if (cst9220_legacy)
    {
        /* Legacy firmware reports in normal mode and has no report ACK. */
        cst9220_write_cmd(CST9220_REG_NORMAL_MODE);
        rt_thread_mdelay(10);
    }

    return RT_EOK;
}

static void cst9220_irq_handler(void *arg)
{
    rt_err_t ret;

    (void)arg;

    rt_touch_irq_pin_enable(0);

    ret = rt_sem_release(cst9220_driver.isr_sem);
    RT_ASSERT(RT_EOK == ret);
}

static rt_err_t read_point(touch_msg_t p_msg)
{
    uint8_t report[CST9220_REPORT_LEN] = {0};
    uint8_t count;
    uint8_t i;
    uint8_t empty = 1;

    rt_touch_irq_pin_enable(1);

    if (cst9220_read_reg(CST9220_REG_REPORT, report, sizeof(report)) != RT_EOK)
    {
        p_msg->event = TOUCH_EVENT_NONE;
        return RT_EEMPTY;
    }

    if (!cst9220_legacy)
    {
        if (cst9220_report_ack() != RT_EOK)
        {
            LOG_D("report ack failed");
        }
    }

    for (i = 0; i < CST9220_HEADER_LEN; i++)
    {
        if (report[i] != 0)
        {
            empty = 0;
            break;
        }
    }

    if (empty)
    {
        p_msg->event = TOUCH_EVENT_UP;
        p_msg->x = cst9220_last_x;
        p_msg->y = cst9220_last_y;
        return RT_EEMPTY;
    }

    if ((report[0] == CST9220_REPORT_ACK) ||
            (report[CST9220_HEADER_LEN - 1] != CST9220_REPORT_ACK))
    {
        /* ACK-only or malformed report: keep the previous state. */
        p_msg->event = TOUCH_EVENT_NONE;
        return RT_EEMPTY;
    }

    count = report[5] & 0x7F;
    if (count > CST9220_MAX_POINTS)
    {
        count = CST9220_MAX_POINTS;
    }

    for (i = 0; i < count; i++)
    {
        const uint8_t *point = &report[(i == 0) ? 0 : (i * CST9220_POINT_LEN + 2)];
        uint8_t status = point[0] & 0x0F;

        if ((status >> 1) == 3)     /* 0x06 / 0x07: touch down */
        {
            uint16_t x = ((uint16_t)point[1] << 4) | (point[3] >> 4);
            uint16_t y = ((uint16_t)point[2] << 4) | (point[3] & 0x0F);

            cst9220_transform(&x, &y);

            cst9220_last_x = x;
            cst9220_last_y = y;

            p_msg->event = TOUCH_EVENT_DOWN;
            p_msg->x = x;
            p_msg->y = y;
            return RT_EEMPTY;
        }
    }

    p_msg->event = TOUCH_EVENT_UP;
    p_msg->x = cst9220_last_x;
    p_msg->y = cst9220_last_y;

    return RT_EEMPTY;
}

static rt_err_t init(void)
{
    /* Wake the controller and make sure it is on the report page. */
    cst9220_write_cmd(CST9220_REG_NORMAL_MODE);
    rt_thread_mdelay(10);
    if (!cst9220_legacy)
    {
        cst9220_write_cmd(CST9220_REG_DEBUG_MODE);
        rt_thread_mdelay(10);
    }

    rt_touch_irq_pin_attach(PIN_IRQ_MODE_FALLING, cst9220_irq_handler, RT_NULL);
    rt_touch_irq_pin_enable(1);

    LOG_I("cst9220 init OK");
    return RT_EOK;
}

static rt_err_t deinit(void)
{
    rt_touch_irq_pin_enable(0);
    cst9220_write_cmd(CST9220_REG_SLEEP_MODE);

    LOG_I("cst9220 deinit");
    return RT_EOK;
}

static rt_bool_t probe(void)
{
    struct rt_i2c_configuration configuration =
    {
        .mode = 0,
        .addr = 0,
        .timeout = 5000,
        .max_hz = 400000,
    };

    cst9220_bus = (struct rt_i2c_bus_device *)rt_device_find(TOUCH_DEVICE_NAME);
    if (cst9220_bus == RT_NULL)
    {
        LOG_I("bus %s not found", TOUCH_DEVICE_NAME);
        return RT_FALSE;
    }

    if (cst9220_bus->parent.type != RT_Device_Class_I2CBUS)
    {
        LOG_I("%s is not an I2C bus", TOUCH_DEVICE_NAME);
        cst9220_bus = RT_NULL;
        return RT_FALSE;
    }

    if (rt_device_open((rt_device_t)cst9220_bus, RT_DEVICE_FLAG_RDWR) != RT_EOK)
    {
        LOG_I("open %s failed", TOUCH_DEVICE_NAME);
        cst9220_bus = RT_NULL;
        return RT_FALSE;
    }

    rt_i2c_configure(cst9220_bus, &configuration);

    if (cst9220_identify() != RT_EOK)
    {
        LOG_E("cst9220 not found");
        rt_device_close((rt_device_t)cst9220_bus);
        cst9220_bus = RT_NULL;
        return RT_FALSE;
    }

    LOG_I("cst9220 probe OK");
    return RT_TRUE;
}

static struct touch_ops ops =
{
    read_point,
    init,
    deinit
};

static int rt_cst9220_init(void)
{
    cst9220_driver.probe = probe;
    cst9220_driver.ops = &ops;
    cst9220_driver.user_data = RT_NULL;
    cst9220_driver.isr_sem = rt_sem_create("cst9220", 0, RT_IPC_FLAG_FIFO);
    if (cst9220_driver.isr_sem == RT_NULL)
    {
        LOG_E("sem create failed");
        return -RT_ENOMEM;
    }

    rt_touch_drivers_register(&cst9220_driver);

    return 0;
}
INIT_COMPONENT_EXPORT(rt_cst9220_init);

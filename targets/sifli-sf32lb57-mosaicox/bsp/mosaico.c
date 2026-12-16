/* The TCA9555 at 0x20 on I2C2 switches the panel, touch and sensor rails. */
#include <rtdevice.h>
#include <rthw.h>
#include <stdlib.h>
#include <rtthread.h>

#include "mosaico.h"
#include "board.h"
#include "drv_io.h"
#include "drv_lcd.h"
#include "drv_touch.h"

#define EXPANDER 0x20u
#define REG_OUTPUT0 0x02u
#define REG_CONFIG0 0x06u

#define P0_SENSOR_POWER (1u << 7)
#define P1_PANEL_VCI (1u << 3)
#define P1_TOUCH_RESET (1u << 4) /* active low */
#define P1_PANEL_RESET (1u << 6) /* active low */
#define P1_PANEL_POWER (1u << 7)

/* Output latches of both ports; every other rail stays off. */
static uint8_t g_ports[2] = {P0_SENSOR_POWER,
                             P1_PANEL_VCI | P1_TOUCH_RESET | P1_PANEL_RESET | P1_PANEL_POWER};

static struct rt_i2c_bus_device *expander;

static bool expander_write(uint8_t reg, const uint8_t *data, uint16_t size) {
  return rt_i2c_mem_write(expander, EXPANDER, reg, 8, (void *)data, size) == size;
}

static bool outputs(void) { return expander_write(REG_OUTPUT0, g_ports, sizeof(g_ports)); }

bool mosaico_power_on(void) {
  expander = (struct rt_i2c_bus_device *)rt_device_find("i2c2");
  if (!expander || rt_device_open(&expander->parent, RT_DEVICE_FLAG_RDWR) != RT_EOK)
    return false;
  struct rt_i2c_configuration config = {.timeout = 100, .max_hz = 400000};
  rt_i2c_configure(expander, &config);
  /* TF_DET and the two unconnected pins stay inputs. Latches load first, so
   * switching the pins to outputs starts from their final levels. */
  const uint8_t inputs[2] = {1u << 2, (1u << 0) | (1u << 1)};
  if (!outputs() || !expander_write(REG_CONFIG0, inputs, sizeof(inputs)))
    return false;
  rt_thread_mdelay(20);
  g_ports[1] &= (uint8_t)~P1_PANEL_RESET;
  if (!outputs())
    return false;
  rt_thread_mdelay(10);
  g_ports[1] |= P1_PANEL_RESET;
  if (!outputs())
    return false;
  rt_thread_mdelay(120);
  return true;
}

/* The touch driver resets its controller through this board hook. */
void BSP_TP_ResetBoard(uint8_t high);
void BSP_TP_ResetBoard(uint8_t high) {
  if (!expander)
    return;
  g_ports[1] = high ? g_ports[1] | P1_TOUCH_RESET : g_ports[1] & (uint8_t)~P1_TOUCH_RESET;
  (void)outputs();
}

void mosaico_rotate_panel(void) {
  rt_device_t lcd = rt_device_find("lcd");
  rt_device_t touch = rt_device_find("touch");
  struct rt_device_rect_info panel = {0, 0, LCD_HOR_RES_MAX, LCD_VER_RES_MAX};
  if (lcd != RT_NULL)
    (void)rt_device_control(lcd, RTGRAPHIC_CTRL_ROTATE_180, RT_NULL);
  if (touch != RT_NULL)
    (void)rt_device_control(touch, RTGRAPHIC_CTRL_ROTATE_180, &panel);
}

/* SPDX-License-Identifier: MIT */
/* Console command: show the panel's VCOM, or calibrate the board with it. */
#include <rtthread.h>
#include <stdlib.h>
#include <string.h>

#include "epd_panel.h"
#include "epd_pmic.h"

#ifdef RT_USING_FINSH
static void epd_vcom(int argc, char **argv) {
  if (argc == 1) {
    const uint16_t eeprom = epd_pmic_eeprom_vcom();
    rt_kprintf("VCOM %u mV below ground, EEPROM %u mV (%s)\n", (unsigned)epd_pmic_vcom(),
               (unsigned)eeprom, epd_pmic_calibrated(eeprom) ? "calibrated" : "not calibrated");
    return;
  }
  if (argc == 3 && strcmp(argv[1], "burn") == 0) {
    char *end = argv[2];
    const unsigned long mv = strtoul(argv[2], &end, 10);
    switch (*end == '\0' ? epd_panel_burn_vcom((uint32_t)mv) : EPD_BURN_REFUSED) {
    case EPD_BURN_DONE:
      rt_kprintf("EEPROM holds %u mV\n", (unsigned)epd_pmic_eeprom_vcom());
      return;
    case EPD_BURN_BUSY:
      rt_kprintf("the panel is busy, nothing was written\n");
      return;
    case EPD_BURN_FAILED:
      rt_kprintf("failed, EEPROM holds %u mV\n", (unsigned)epd_pmic_eeprom_vcom());
      return;
    case EPD_BURN_REFUSED:
      break;
    }
  }
  /* The console holds 127 characters of a call. */
  rt_kprintf("epd_vcom            show the VCOM in use and the one in the EEPROM\n");
  rt_kprintf("epd_vcom burn <mV>  write it to the EEPROM, which takes 100 writes:\n");
  rt_kprintf("                    %u to %u in steps of 10, 2100 for -2.10 V\n",
             EPD_PMIC_CALIBRATED_MIN_MV, EPD_PMIC_VCOM_MAX_MV);
}
/* The macro stores every command as a function without arguments. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
MSH_CMD_EXPORT(epd_vcom, show or calibrate the VCOM of the panel);
#pragma GCC diagnostic pop
#endif

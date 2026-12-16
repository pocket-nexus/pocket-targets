import { defineNativeModule } from "../../core/index.ts";
import { createEspIdfBoardTarget } from "../../kits/esp-idf/adapter.ts";

/** Pure ESP-IDF board support component (`m5_bsp_atoms3`, runtime AtomS3/AtomS3R detection). */
export const m5stackAtomS3Bsp = defineNativeModule({
  id: "m5-bsp-atoms3",
  root: import.meta.dir,
  description: "M5Stack AtomS3 & AtomS3R BSP (GC9107 display, GPIO41 button, MPU6886/BMI270 IMU, IR NEC, Port A)",
  espIdf: {
    components: ["bsp/m5_bsp_atoms3"],
    requires: ["m5_bsp_atoms3", "heap", "log"],
  },
});

/**
 * Optional composable AtomS3 peripheral bridge (button click/hold, IMU, IR NEC,
 * I2C scan, Wi-Fi scan, UART monitor, PWM, ADC, USB Serial/JTAG).
 */
export const m5stackAtomS3Peripherals = defineNativeModule({
  id: "m5-atoms3-peripherals",
  root: import.meta.dir,
  depends: [m5stackAtomS3Bsp],
  espIdf: {
    components: ["modules/m5_atoms3_peripherals"],
    requires: ["m5_atoms3_peripherals"],
    sdkconfig: [
      "CONFIG_ESP_WIFI_IRAM_OPT=n",
      "CONFIG_ESP_WIFI_RX_IRAM_OPT=n",
      "CONFIG_LWIP_IRAM_OPTIMIZATION=n",
      "CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM=4",
      "CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM=8",
      "CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM=8",
      "CONFIG_ESP_WIFI_AMPDU_TX_ENABLED=n",
      "CONFIG_ESP_WIFI_AMPDU_RX_ENABLED=n",
    ],
  },
  hooks: {
    headers: ["m5_atoms3_peripherals.h"],
    init: "m5_atoms3_peripherals_init",
    buttons: "m5_atoms3_peripherals_buttons",
    beforeFrame: "m5_atoms3_peripherals_before_frame",
    onRequest: "m5_atoms3_peripherals_on_request",
  },
  bridge: {
    fields: ["attached", "irAddress", "imu", "wifiRssi", "i2cAddresses", "adc"],
    events: [
      { event: "i2cDone", field: "i2cDone", op: "increment" },
      { event: "uartRx", field: "uartRx", op: "push" },
      { event: "uartTx", field: "uartTx", op: "push" },
      { event: "usbRx", field: "usbRx", op: "push" },
    ],
  },
});

/**
 * Composable M5Stack AtomS3 / AtomS3R target (ESP32-S3FN8, 128x128 IPS, no PSRAM).
 * Builds MicroTS AOT mode only (QuickJS does not fit in internal RAM).
 */
export const m5stackAtomS3 = createEspIdfBoardTarget({
  id: "m5stack-atoms3",
  title: "M5Stack AtomS3 / AtomS3R (ESP32-S3, 128x128 IPS, AOT)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "aot",
  supportedModes: ["aot"],
  baseModules: [m5stackAtomS3Bsp],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "host/main.c",
  defaultAotImages: "in-place",
  defaultAotTextureBudget: 128 * 128 * 2,
});

export default m5stackAtomS3;

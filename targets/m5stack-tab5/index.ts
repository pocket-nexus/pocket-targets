import { createEsp32Target } from "../../kit/esp32/index.ts";

/** Default published release manifest URL for M5Stack Tab5 generic runtimes. */
export const M5STACK_TAB5_RELEASE_URL =
  "https://github.com/pocket-nexus/pocket-targets/releases/download/v0.1.0/pocket-runtime-release.json";

export const M5STACK_TAB5_FLASH_SIZE = 16 * 1024 * 1024;
export const M5STACK_TAB5_APP_PARTITION_OFFSET = 0x410000;
export const M5STACK_TAB5_APP_PARTITION_SIZE = 8 * 1024 * 1024;

export const m5stackTab5 = createEsp32Target({
  id: "m5stack-tab5",
  title: "M5Stack Tab5 (ESP32-P4, 1280x720 MIPI-DSI, Touch)",
  root: import.meta.dir,
  flashSizeBytes: M5STACK_TAB5_FLASH_SIZE,
  appPartitionOffset: M5STACK_TAB5_APP_PARTITION_OFFSET,
  appPartitionSize: M5STACK_TAB5_APP_PARTITION_SIZE,
  release: {
    manifestUrl: M5STACK_TAB5_RELEASE_URL,
  },
});

export default m5stackTab5;

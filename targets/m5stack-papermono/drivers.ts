// The e-paper panel's own functions, for `useDriver(epaper)` in an application.
import { defineDriverInterface } from "../../core/driver.ts";

/** Ghosting, and what the panel is doing. */
export const epaper = defineDriverInterface({
  id: "m5stack.epaper",
  version: 1,
  description: "E-paper panel: cleaning, scan rate, gray measuring chart",
  state: {
    /** Scans per second over the last half second; 0 while nothing changes. */
    rate: "i32",
    /** Microseconds it took to compute and send the last scan's changes. */
    writeUs: "i32",
  },
  methods: {
    /**
     * Clear the whole screen and restore the latest image. In grayscale mode this takes
     * about 3 s. Only grayscale mode also cleans frequently changed blocks automatically.
     */
    clean: [],
    /** Show gray patches or 1 bpp dot densities for `ms`, or until the next `clean`. */
    chart: ["ms:i32"],
  },
});

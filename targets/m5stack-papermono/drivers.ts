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
     * Take ghosting off the whole screen: black, six quick turns, white and the content again,
     * about 3 s.
     * Blocks that have changed often are cleaned without it, and without the turns, once they
     * have been still for 5 s.
     */
    clean: [],
    /** Show the chart for measuring the grays (BSP README) for `ms`, or until the next `clean`. */
    chart: ["ms:i32"],
  },
});

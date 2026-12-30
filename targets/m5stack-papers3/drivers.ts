// PaperS3-specific E-Ink panel driver interface, for `useDriver(epaper)` in an app.
import { defineDriverInterface } from "../../core/driver.ts";

/** E-Ink panel refresh and mode controls for M5Stack PaperS3. */
export const epaper = defineDriverInterface({
  id: "m5stack.papers3.epaper",
  version: 1,
  description: "PaperS3 E-Ink panel: full refresh, ghosting clean, 1bpp/4bpp mode, and scan rate",
  state: {
    /** 0 = 4bpp grayscale, 1 = 1bpp fast streaming. */
    mode: "i32",
    /** Panel scans per second over the last 500 ms (0 while idle). */
    scanRate: "i32",
    /** Duration of the last full-panel scan in microseconds. */
    scanUs: "i32",
  },
  methods: {
    /** Run a 16-level grayscale full refresh of the current frame. */
    fullRefresh: [],
    /** Flash the panel to remove ghosting and redraw the current frame. */
    clean: [],
    /** Set refresh mode: 0 = 4bpp grayscale, 1 = 1bpp fast streaming. */
    setMode: ["mode:i32"],
  },
});

// SiFli SF32LB57 e-paper board (SF32LB57GYD7N6, 16 MB flash, 16 MB PSRAM).
//
// Display: 4.7 inch 684x1216 E0470A03 e-paper on LCDC1's EPD interface, TPS65185
//          power, scanned at 85 Hz while pixels change (`epd_e0470a03`)
// Drawing: PocketJS software rasterizer in Gray8Class (`epd_display.c`)
// Touch:   FT5446 capacitive touch over I2C2
// Button:  KEY1 mapped to `POCKET_BTN_CROSS`
// Sound:   NS4150B amplifier on the SoC's DAC (`bsp_audio.c`)
// Light:   AW99703 frontlight, cool and warm, over I2C1 (`aw99703`)
// SDK:     SiFli / RT-Thread SDK (SCons)
import { defineNativeModule } from "../../core/index.ts";
import { createSifliBoardTarget } from "../../kits/sifli/index.ts";
import { SIFLI_SF32LB57_EPD_GYD7N6_BOARD } from "./board.ts";

export {
  SIFLI_SF32LB57_EPD_GYD7N6_BOARD,
  SIFLI_SF32LB57_EPD_GYD7N6_BOARD_SEARCH_PATH,
  SIFLI_SF32LB57_EPD_GYD7N6_PERIPHERALS_DIR,
  SIFLI_SF32LB57_EPD_GYD7N6_PTAB,
  SIFLI_SF32LB57_EPD_GYD7N6_ROOT,
} from "./board.ts";

/** PocketJS display output of the e-paper panel (`epd_display.h`, `sifli_epd_host.h`). */
export const sifliSf32lb57EpdGyd7n6Host = defineNativeModule({
  id: "sifli-sf32lb57-epd-gyd7n6-host",
  root: import.meta.dir,
  description: "E0470A03 e-paper display output: tone mapping, grayscale convergence, full refresh",
  sifli: {
    sources: [
      "host/epd_blit.c",
      "host/epd_display.c",
      "host/epd_hold.c",
      "host/epd_page.c",
      "host/epd_tone.c",
    ],
    includeDirs: ["host"],
    linkerScripts: ["host/psram_code.lds"],
  },
});

/**
 * Optional: the frontlight, the full refresh and a clock for JavaScript, the
 * functions of `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6/controls`.
 */
export const sifliSf32lb57EpdGyd7n6Controls = defineNativeModule({
  id: "sifli-sf32lb57-epd-gyd7n6-controls",
  root: import.meta.dir,
  description: "Frontlight, full refresh and clock as globalThis.epaper",
  depends: [sifliSf32lb57EpdGyd7n6Host],
  sifli: { sources: ["modules/controls/epd_controls.c"], includeDirs: ["modules/controls"] },
  hooks: { headers: ["epd_controls.h"], onGuestReady: "epd_controls_guest_ready" },
});

/**
 * Optional: a track through the speaker, started at a given time, the functions of
 * `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6/speaker`. The application brings
 * the track with a module of its own that calls `epd_speaker_set_track`.
 */
export const sifliSf32lb57EpdGyd7n6Speaker = defineNativeModule({
  id: "sifli-sf32lb57-epd-gyd7n6-speaker",
  root: import.meta.dir,
  description: "ADPCM playback on the SDK's audio server as globalThis.epaperSpeaker",
  sifli: {
    sources: ["modules/speaker/epd_speaker.c"],
    includeDirs: ["modules/speaker"],
    projConf: [
      "CONFIG_AUDIO=y",
      "CONFIG_AUDIO_PATH_USING_HCPU=y",
      "CONFIG_AUDIO_USING_AUDPROC=y",
      "CONFIG_AUDIO_USING_MANAGER=y",
      "CONFIG_AUDIO_SPEAKER_USING_CODEC=y",
      "# CONFIG_AUDIO_BT_AUDIO is not set",
      "CONFIG_BSP_ENABLE_AUD_PRC=y",
      "CONFIG_BSP_AUDPRC_TX0_DMA=y",
      "CONFIG_BSP_AUDPRC_RX0_DMA=y",
      "CONFIG_BSP_ENABLE_AUD_CODEC=y",
    ],
  },
  hooks: { headers: ["epd_speaker.h"], onGuestReady: "epd_speaker_guest_ready" },
});

const KCONFIG_PROJ = `config CUSTOM_MEM_MAP
    bool
    select custom_mem_map
    default y if !SOC_SIMULATOR

# The touch reader sleeps 1000 / this many ms after each report.
config BSP_TOUCH_SAMPLE_HZ
    int
    default 500

# PocketJS's draw list code takes 55 KB of SRAM.
config POCKETJS_SRAM_CODE
    bool
    default y

# Images drawn one texel per pixel go through the chip's 2D engine.
config EPD_EPIC_BLIT
    bool "Draw images with EPIC"
    default y

config EPD_PROFILE
    bool "Print the time of each stage of a frame, once per second"
    default n`;

/** Composable SiFli SF32LB57 e-paper board target (SiFli SDK / SCons). */
export const sifliSf32lb57EpdGyd7n6 = createSifliBoardTarget({
  id: "sifli-sf32lb57-epd-gyd7n6",
  title: "SiFli SF32LB57 e-paper (E0470A03)",
  board: SIFLI_SF32LB57_EPD_GYD7N6_BOARD,
  chip: "SF32LB57",
  memory: "nor",
  root: import.meta.dir,
  host: "pocket.host.json",
  boardSearchPath: "boards",
  hostMain: "host/main.c",
  projConf: ["proj.conf"],
  kconfigProj: KCONFIG_PROJ,
  baseModules: [sifliSf32lb57EpdGyd7n6Host],
  defaultBaud: 1000000,
  nativeTextures: false,
});

export default sifliSf32lb57EpdGyd7n6;

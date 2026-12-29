/* SPDX-License-Identifier: MIT */
#include "epd_panel.h"

#include <rthw.h>
#include <rtthread.h>
#include <string.h>

#include "board.h"
#include "epd_pmic.h"
#include "epd_stream_port.h"
#include "epd_timing.h"
#include "epd_waveform.h"
#include "mem_section.h"

#define DBG_TAG "epd"
#define DBG_LVL DBG_INFO
#include <rtdbg.h>

#define FRAME_CODE(name) L1_RET_CODE_SECT(epd_panel, name)
#define LOOKUP ((volatile uint32_t *)(LCDC1_BASE + 0x400u))

#define GMODE_PIN 39
#define SOURCE_OE_PIN 26

#define FRAME_TIMEOUT_MS 100
#define FAILED_FRAMES_MAX 20u
#define RETRY_MS 1000
#define BURN_WAIT_MS 3000
/* Spread retirement across scans to avoid long interruptions of drawing.
 * The 27-scan grace period plus 42 passes for 836 blocks fits in 81 scans. */
#define RETIRE_BLOCKS 20u

extern void BSP_EPD_BusIdle(void);

/* The controller reads the state buffer from PSRAM; the target plane stays in
 * SRAM. */
L2_NON_RET_BSS_SECT(epd_state, ALIGN(64) static uint8_t state_buffer[EPD_PIXELS]);
static uint32_t target_plane[EPD_HEIGHT * EPD_BLOCK_COLUMNS];

/* The panel vendor's fast black and white waveform. */
static const epd_stream_wave wave = {.black = 12, .white = 14, .pre = 2, .delay_max = 4};

static struct rt_semaphore wake, burned;
static LCDC_HandleTypeDef lcdc = {.Instance = hwp_lcdc1};
static epd_panel_config config;
static volatile epd_panel_state status;
static volatile uint16_t vcom_wanted; /* epd_pmic_vcom is the one in use */
static volatile uint16_t burn_wanted; /* 0: none */
static volatile bool burn_done;
static bool powered;
static rt_tick_t idle_since;
static uint8_t (*converge_drive)[EPD_CONVERGE_CODES];
static uint32_t converge_frames;

/* Shared with the frame interrupt. */
static volatile bool start_wanted, refresh_wanted;
static volatile bool scanning, scan_failed, streaming;
static volatile uint32_t frame_count;
static uint32_t failures, last_end;
static bool overflowed;
static const uint8_t (*pair_frames)[EPD_WAVEFORM_FRAME_BYTES];
static uint32_t pair_frame, pair_count;
static epd_panel_stats stats;

void epd_port_start(void) {
  start_wanted = true;
  rt_sem_release(&wake);
}

/* ---- Frame interrupt ------------------------------------------------------ */

static void FRAME_CODE(load_stream)(void) {
  const uint32_t *const table = epd_stream_lut();
  for (unsigned i = 0; i < 256u; ++i)
    LOOKUP[i] = table[i];
}

static void FRAME_CODE(load_hold)(void) {
  for (unsigned i = 0; i < 256u; ++i)
    LOOKUP[i] = EPD_LUT_ENTRY(EPD_CODE_HOLD);
}

static void FRAME_CODE(load_pairs)(void) {
  const uint8_t *const packed = pair_frames[pair_frame];
  for (unsigned i = 0; i < 256u; ++i)
    LOOKUP[i] = EPD_LUT_ENTRY(packed[i / 4u] >> (2u * (i % 4u)) & 3u);
}

static bool FRAME_CODE(launch)(void) {
  /* GMODE resets the gate driver before each frame. */
  HAL_GPIO_WritePin(hwp_gpio1, GMODE_PIN, GPIO_PIN_RESET);
  HAL_Delay_us(1);
  HAL_GPIO_WritePin(hwp_gpio1, GMODE_PIN, GPIO_PIN_SET);
  if (!epd_timing_arm())
    return false;
  overflowed = false;
  hwp_lcdc1->IRQ = hwp_lcdc1->IRQ;
  hwp_lcdc1->SETTING |= LCD_IF_SETTING_EOF_MASK;
  __DSB();
  epd_timing_launch();
  return true;
}

static void FRAME_CODE(frame_end)(void) {
  const uint32_t now = HAL_DBG_DWT_GetCycles();
  const bool ok = epd_timing_complete() && !overflowed;
  bool more = true;
  ++frame_count;
  stats.period_cycles = now - last_end;
  last_end = now;
  if (ok) {
    failures = 0;
  } else {
    ++stats.failed_frames;
    if (++failures > FAILED_FRAMES_MAX)
      more = false;
  }
  if (!more) {
    scan_failed = true;
    if (streaming)
      epd_stream_abort();
  } else if (streaming) {
    switch (epd_stream_frame_done(ok)) {
    case EPD_FRAME_NEXT:
      load_stream();
      break;
    case EPD_FRAME_STALL:
      load_hold();
      break;
    case EPD_FRAME_REPEAT:
      break;
    case EPD_FRAME_STOP:
      more = false;
      break;
    }
  } else if (ok) {
    if (++pair_frame == pair_count)
      more = false;
    else
      load_pairs();
  }
  if (more && !launch()) {
    scan_failed = true;
    if (streaming)
      epd_stream_abort();
    more = false;
  }
  if (!more)
    scanning = false;
  const uint32_t cycles = HAL_DBG_DWT_GetCycles() - now;
  if (cycles > stats.interrupt_cycles_max)
    stats.interrupt_cycles_max = cycles;
  rt_sem_release(&wake);
}

void FRAME_CODE(LCDC1_IRQHandler)(void) {
  rt_interrupt_enter();
  const uint32_t raised = hwp_lcdc1->IRQ;
  hwp_lcdc1->IRQ = raised;
  if (raised & LCD_IF_IRQ_ICB_OF_RAW_STAT) {
    overflowed = true;
    ++stats.overflows;
  }
  if (raised & LCD_IF_IRQ_EOF_STAT) {
    hwp_lcdc1->SETTING &= ~LCD_IF_SETTING_EOF_MASK;
    if (scanning)
      frame_end();
  }
  rt_interrupt_leave();
}

/* ---- Power ---------------------------------------------------------------- */

static void source_output(bool enable) {
  if (enable) {
    GPIO_InitTypeDef input = {.Pin = SOURCE_OE_PIN, .Mode = GPIO_MODE_INPUT,
                              .Pull = GPIO_NOPULL};
    HAL_GPIO_Init(hwp_gpio1, &input);
    HAL_PIN_Set(PAD_PA26, LCDC1_TCON_SDOE, PIN_NOPULL, 1);
  } else {
    HAL_PIN_Set(PAD_PA26, GPIO_A26, PIN_NOPULL, 1);
    BSP_GPIO_Set(SOURCE_OE_PIN, 0, 1);
  }
}

/* The panel's outputs rest while the rails stay up. */
static void quiesce(void) {
  epd_timing_stop();
  source_output(false);
  HAL_GPIO_WritePin(hwp_gpio1, GMODE_PIN, GPIO_PIN_RESET);
  HAL_Delay_us(20);
}

static void configure_controller(void) {
  lcdc.Init = epd_timing_lcdc_config;
  HAL_LCDC_Init(&lcdc);
  hwp_lcdc1->CANVAS_TL_POS = 0;
  hwp_lcdc1->CANVAS_BR_POS = ((EPD_WIDTH - 1u) << LCD_IF_CANVAS_BR_POS_X1_Pos) |
                             ((EPD_HEIGHT - 1u) << LCD_IF_CANVAS_BR_POS_Y1_Pos);
  hwp_lcdc1->CANVAS_BG = LCD_IF_CANVAS_BG_LB_BYPASS;
  uint32_t layer = LCD_IF_LAYER0_CONFIG_FORMAT_L8 | LCD_IF_LAYER0_CONFIG_ALPHA |
                   LCD_IF_LAYER0_CONFIG_ACTIVE | (EPD_WIDTH << LCD_IF_LAYER0_CONFIG_WIDTH_Pos);
#ifdef LCD_IF_LAYER0_CONFIG_PREFETCH_EN
  layer |= LCD_IF_LAYER0_CONFIG_PREFETCH_EN;
#endif
  hwp_lcdc1->LAYER0_CONFIG = layer;
  hwp_lcdc1->LAYER0_TL_POS = hwp_lcdc1->CANVAS_TL_POS;
  hwp_lcdc1->LAYER0_BR_POS = hwp_lcdc1->CANVAS_BR_POS;
  hwp_lcdc1->LAYER0_FILTER = 0;
  hwp_lcdc1->LAYER0_FILL = 0;
  hwp_lcdc1->LAYER0_SRC = HCPU_MPI_SBUS_ADDR(state_buffer);
  hwp_lcdc1->LAYER1_CONFIG &= ~LCD_IF_LAYER1_CONFIG_ACTIVE;
}

static bool power_on(void) {
  const uint32_t started = HAL_DBG_DWT_GetCycles();
  if (powered) {
    if (epd_pmic_good()) {
      source_output(true);
      return true;
    }
    ++stats.power_faults;
    epd_pmic_off();
  } else {
    BSP_LCD_PowerUp();
    BSP_LCD_GMODE_Set(0);
    if (!epd_timing_prepare()) {
      ++stats.scan_faults;
      BSP_EPD_BusIdle();
      return false;
    }
  }
  source_output(true);
  powered = epd_pmic_on() == RT_EOK;
  if (powered) {
    ++stats.power_ups;
    stats.power_up_cycles = HAL_DBG_DWT_GetCycles() - started;
    return true;
  }
  ++stats.power_faults;
  quiesce();
  epd_timing_release();
  BSP_EPD_BusIdle();
  return false;
}

static void power_off(void) {
  if (!powered)
    return;
  quiesce();
  epd_pmic_off();
  epd_timing_release();
  BSP_EPD_BusIdle();
  powered = false;
}

/* The thread takes the request to run it, the caller to give it up. */
static uint16_t take_burn(void) {
  const rt_base_t level = rt_hw_interrupt_disable();
  const uint16_t mv = burn_wanted;
  burn_wanted = 0;
  rt_hw_interrupt_enable(level);
  return mv;
}

/* The PMIC takes a VCOM as it wakes, so the rails go down for a new one. */
static void update_vcom(void) {
  const uint16_t burn = take_burn();
  if (burn != 0u) {
    power_off();
    burn_done = epd_pmic_burn_vcom(burn) == RT_EOK;
    if (burn_done)
      vcom_wanted = burn;
    rt_sem_release(&burned);
  }
  const uint16_t wanted = vcom_wanted;
  if (wanted == epd_pmic_vcom())
    return;
  power_off();
  (void)epd_pmic_set_vcom(wanted); /* epd_panel_set_vcom checked the range */
}

/* ---- Scanning -------------------------------------------------------------- */

static bool first_frame(void) {
  failures = 0;
  scan_failed = false;
  scanning = true;
  last_end = HAL_DBG_DWT_GetCycles();
  const rt_base_t level = rt_hw_interrupt_disable();
  const bool launched = launch();
  rt_hw_interrupt_enable(level);
  if (!launched) {
    scanning = false;
    scan_failed = true;
  }
  return launched;
}

/* A frame that never ends leaves the controller and PTM1 in an unknown state. */
static void recover(void) {
  const rt_base_t level = rt_hw_interrupt_disable();
  scanning = false;
  hwp_lcdc1->SETTING &= ~LCD_IF_SETTING_EOF_MASK;
  if (streaming)
    epd_stream_abort();
  rt_hw_interrupt_enable(level);
  ++stats.scan_faults;
  LOG_E("scan failed: frames=%u overflows=%u", (unsigned)frame_count,
        (unsigned)stats.overflows);
  power_off();
  configure_controller();
}

static bool start_stream(void) {
  if (scanning)
    return true;
  if (!power_on())
    return false;
  streaming = true;
  if (!epd_stream_begin())
    return true;
  load_stream();
  if (first_frame())
    return true;
  epd_stream_abort();
  recover();
  return false;
}

/* Run a vendor waveform over the whole panel, in this thread. */
static bool run_pairs(epd_waveform_mode mode) {
  const uint32_t frames = epd_waveform_select(mode, config.celsius);
  uint8_t(*const packed)[EPD_WAVEFORM_FRAME_BYTES] =
      frames > 0u ? rt_malloc(frames * EPD_WAVEFORM_FRAME_BYTES) : RT_NULL;
  if (packed == RT_NULL) {
    LOG_E("waveform %d: %u frames", (int)mode, (unsigned)frames);
    return false;
  }
  for (uint32_t frame = 0; frame < frames; ++frame)
    epd_waveform_frame(frame, packed[frame]);
  bool done = false;
  if (power_on()) {
    streaming = false;
    pair_frames = (const uint8_t(*)[EPD_WAVEFORM_FRAME_BYTES])packed;
    pair_frame = 0;
    pair_count = frames;
    load_pairs();
    if (first_frame()) {
      uint32_t seen = frame_count;
      while (scanning) {
        (void)rt_sem_take(&wake, rt_tick_from_millisecond(FRAME_TIMEOUT_MS));
        if (scanning && frame_count == seen) {
          scan_failed = true;
          break;
        }
        seen = frame_count;
      }
    }
    done = !scan_failed;
    if (!done)
      recover();
  }
  rt_free(packed);
  return done;
}

static bool prepare_converge(void) {
  const uint32_t frames = epd_waveform_select(EPD_WAVEFORM_GL16, config.celsius);
  if (frames == 0u)
    return false;
  converge_drive = rt_malloc(frames * EPD_CONVERGE_CODES);
  if (converge_drive == RT_NULL)
    return false;
  converge_frames = epd_waveform_converge(frames, converge_drive);
  return converge_frames > 0u;
}

static void engine(void *parameter) {
  (void)parameter;
  bool remain = false;
  while (!run_pairs(EPD_WAVEFORM_INIT)) {
    status = EPD_PANEL_FAULT;
    rt_thread_mdelay(RETRY_MS);
  }
  epd_stream_init(&wave, state_buffer, target_plane, 15);
  quiesce();
  idle_since = rt_tick_get();
  status = EPD_PANEL_READY;

  uint32_t seen = frame_count;
  for (;;) {
    rt_int32_t timeout = RT_WAITING_FOREVER;
    if (scanning) {
      timeout = rt_tick_from_millisecond(FRAME_TIMEOUT_MS);
    } else if (remain || refresh_wanted) {
      timeout = 1;
    } else if (powered) {
      const rt_tick_t keep = rt_tick_from_millisecond(config.keep_alive_ms);
      const rt_tick_t gone = rt_tick_get() - idle_since;
      timeout = gone < keep ? (rt_int32_t)(keep - gone) : RT_WAITING_NO;
    }
    const bool was_scanning = scanning;
    const rt_err_t woken = rt_sem_take(&wake, timeout);

    if (woken == RT_EOK || remain) {
      const uint32_t started = HAL_DBG_DWT_GetCycles();
      remain = epd_stream_retire(RETIRE_BLOCKS);
      const uint32_t cycles = HAL_DBG_DWT_GetCycles() - started;
      stats.retire_cycles += cycles;
      if (cycles > stats.retire_cycles_max)
        stats.retire_cycles_max = cycles;
    }
    if (scan_failed || (was_scanning && scanning && woken != RT_EOK && frame_count == seen)) {
      recover();
      scan_failed = false;
      status = EPD_PANEL_FAULT;
      rt_thread_mdelay(RETRY_MS);
      start_wanted = true;
    }
    seen = frame_count;
    if (was_scanning && !scanning) {
      quiesce();
      idle_since = rt_tick_get();
    }
    if (!scanning)
      update_vcom();
    if (start_wanted) {
      start_wanted = false;
      if (start_stream()) {
        if (status == EPD_PANEL_FAULT)
          status = EPD_PANEL_READY;
      } else {
        status = EPD_PANEL_FAULT;
        rt_thread_mdelay(RETRY_MS);
        start_wanted = true;
        rt_sem_release(&wake);
      }
      continue;
    }
    if (refresh_wanted && !scanning && epd_stream_quiet()) {
      epd_stream_to_pairs();
      const bool done = run_pairs(EPD_WAVEFORM_GC16);
      epd_stream_from_pairs();
      quiesce();
      idle_since = rt_tick_get();
      if (done) {
        ++stats.refreshes;
        refresh_wanted = false;
        status = EPD_PANEL_READY;
      } else {
        rt_thread_mdelay(RETRY_MS);
      }
      continue;
    }
    if (!scanning && !remain && powered &&
        rt_tick_get() - idle_since >= rt_tick_from_millisecond(config.keep_alive_ms))
      power_off();
  }
}

/* ---- API ------------------------------------------------------------------- */

bool epd_panel_start(const epd_panel_config *with) {
  if (status != EPD_PANEL_OFF)
    return false;
  config = *with;
  HAL_DBG_DWT_Init();
  rt_sem_init(&wake, "epd", 0, RT_IPC_FLAG_FIFO);
  rt_sem_init(&burned, "epd_burn", 0, RT_IPC_FLAG_FIFO);
  if (!epd_waveform_init() || !prepare_converge()) {
    LOG_E("no waveform");
    return false;
  }
  /* INIT ignores the image it starts from. */
  memset(state_buffer, 0xff, sizeof(state_buffer));
  mpu_dcache_clean(state_buffer, sizeof(state_buffer));
  BSP_LCD_PowerUp();
  configure_controller();
  BSP_EPD_BusIdle();
  if (epd_pmic_init(config.fallback_vcom_mv) != RT_EOK)
    return false;
  vcom_wanted = epd_pmic_vcom();
  HAL_NVIC_SetPriority(LCDC1_IRQn, 2, 0);
  HAL_NVIC_EnableIRQ(LCDC1_IRQn);
  status = EPD_PANEL_CLEARING;
  rt_thread_t thread = rt_thread_create("epd", engine, RT_NULL, 3072,
                                        RT_THREAD_PRIORITY_HIGH, 10);
  return thread != RT_NULL && rt_thread_startup(thread) == RT_EOK;
}

epd_panel_state epd_panel_status(void) { return status; }

void epd_panel_refresh(void) {
  if (status != EPD_PANEL_READY)
    return;
  status = EPD_PANEL_REFRESHING;
  refresh_wanted = true;
  rt_sem_release(&wake);
}

bool epd_panel_set_vcom(uint32_t mv) {
  if (status == EPD_PANEL_OFF || mv < EPD_PMIC_VCOM_MIN_MV || mv > EPD_PMIC_VCOM_MAX_MV)
    return false;
  vcom_wanted = (uint16_t)mv;
  rt_sem_release(&wake);
  return true;
}

epd_burn_result epd_panel_burn_vcom(uint32_t mv) {
  if (status == EPD_PANEL_OFF || mv < EPD_PMIC_CALIBRATED_MIN_MV || mv > EPD_PMIC_VCOM_MAX_MV ||
      mv % 10u != 0u)
    return EPD_BURN_REFUSED;
  burn_wanted = (uint16_t)mv;
  rt_sem_release(&wake);
  if (rt_sem_take(&burned, rt_tick_from_millisecond(BURN_WAIT_MS)) != RT_EOK) {
    if (take_burn() != 0u)
      return EPD_BURN_BUSY;
    /* The thread is at it. */
    (void)rt_sem_take(&burned, RT_WAITING_FOREVER);
  }
  return burn_done ? EPD_BURN_DONE : EPD_BURN_FAILED;
}

const uint8_t (*epd_panel_converge_drive(uint32_t *frames))[EPD_CONVERGE_CODES] {
  *frames = status == EPD_PANEL_READY ? converge_frames : 0u;
  return (const uint8_t(*)[EPD_CONVERGE_CODES])converge_drive;
}

void epd_panel_stats_get(epd_panel_stats *out) { *out = stats; }

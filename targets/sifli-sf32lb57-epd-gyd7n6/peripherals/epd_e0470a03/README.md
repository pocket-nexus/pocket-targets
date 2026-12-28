# epd_e0470a03

Driver of the 4.7 inch E0470A03 e-paper panel on LCDC1 of an SF32LB57, with its
TPS65185 supply. RT-Thread and the SiFli SDK are its only dependencies.

## API

| Header | Content |
| --- | --- |
| `epd_panel.h` | `epd_panel_start`, `epd_panel_status`, `epd_panel_refresh`, `epd_panel_converge_drive`, `epd_panel_stats_get`: power, scan frames, full-panel waveforms |
| `epd_stream.h` | `epd_stream_write` and the convergence calls: changes pixels while the panel scans |
| `epd_stream_port.h` | Lock, interrupt mask and memory sections of the streaming core |
| `epd_waveform.h` | Drive codes from the vendor's table |
| `epd_timing.h` | TCON and PTM1 timing of one scan frame |
| `epd_pmic.h` | TPS65185 |

`epd_panel_start` creates the thread `epd` (priority 12, 3 KB stack). It brings
the rails up when a pixel has to be driven, clears the panel once, retires ended
drives and takes the rails down after the keep-alive. One other thread may
write.

## Coordinates

The panel is 1216 source columns by 684 gate rows. Blocks are 32 columns by 32
rows. Block rows start at row -20, so the first one has 12 rows and the last one
ends at row 683. The portrait screen is the panel turned by 90 degrees: screen
pixel (x, y) is gate row 683 - x, column y.

## Streaming core

LCDC1 reads one byte per pixel and turns it into a drive code through its
256-entry lookup table. **The byte is the time at which the pixel's drive
ends.** The interrupt of each frame rewrites the table; the CPU writes a pixel
once per change.

| Byte | Meaning |
| --- | --- |
| 0–104 | To black, ends in frame `byte` modulo 105 |
| 105–209 | To white, ends in frame `byte - 105` modulo 105 |
| 210–237 | Converging: 14 grays, from black or from white |
| 240–255 | At rest at gray 0–15 |

- Drives: 12 frames to black, 14 to white, of which the first 2 are black when
  the pixel was at rest on black. A pixel that turns around gets a full drive to
  the new rail.
- An ended byte returns to its rest value within 81 frames, before the ring of
  105 comes round. The thread checks 32 blocks per frame.
- A failed frame is scanned again with the same table. A frame that would find
  bytes too old drives nothing.
- The state buffer (831744 bytes) is in PSRAM, one target bit per pixel (103968
  bytes) in SRAM. Code of the interrupt and of `epd_stream_write` runs from
  SRAM.
- The thread that draws and the one that retires bytes exclude each other with
  RT-Thread's scheduler lock, for one block or for up to 8 at a time. Interrupts
  stay on.

## Timing

| | |
| --- | --- |
| Source clock | 24 MHz, 4 pixels per clock, 408 clocks per line |
| Lines | 689, of which 684 are visible |
| Frame | 85.38 Hz nominal; 11.73 ms measured |
| PTM1 core 0 | Starts LCDC1, generates SPV |
| PTM1 core 1 | Generates XLE, 0.83 µs wide, from gate line 4 |

Measured on the board at 240 MHz: the frame interrupt takes at most 45 µs, or
80 µs while a list is dragged and other interrupts come between; one call of the
retire pass takes at most 3.8 ms, and writing a 32×32 block 44 µs on
average in an animation.

## Power

Up: WAKEUP, registers, PWRUP; the TPS65185 raises VGL, VNEG, VGH and VPOS; when
all are good, PWRCOM and 10 ms for VCOM. 53 ms in all. Down: PWRCOM, 5 ms,
PWRUP, 150 ms of discharge, WAKEUP. Three attempts of 120 ms; then every rail is
off and the thread tries again after a second. Only volatile registers are
written, never the EEPROM.

## Pins

| Signal | Pin |
| --- | --- |
| SDCLK (XCL), SDLE (XLE), SDOE (XOE), SDSTL (XSTL) | PA24, PA25, PA26, PA27 |
| SDAT0–SDAT7 | PA28–PA33, PA37, PA38 |
| GMODE | PA39 |
| GDCLK (CKV), GDSP (SPV) | PA40, PA41 |
| TPS65185 WAKEUP, PWRCOM, PWRUP | PA42, PA43, PA44 |
| TPS65185 I2C1, address 0x68 | SCL PA20, SDA PA21 |
| Touch I2C2, address 0x38 | SCL PA04, SDA PA03 |
| Touch reset, interrupt, supply enable | PA01, PA02, PA05 |
| KEY1, active high | PA34 |

The panel's inputs are driven low while the rails are off.

## Sources and licences

| File | Source | Licence |
| --- | --- | --- |
| `epd_timing.{h,c}` | `epd_e0470a03_timing.{h,c}` of [OpenSiFli/SiFli-EPD-Platform](https://github.com/OpenSiFli/SiFli-EPD-Platform) at `9ecfa95c`. Changed: the scan starts from `epd_timing_launch` instead of a hook in a forked HAL; LCDC1 only; interrupt code in SRAM | Apache-2.0 |
| `epd_pmic.{h,c}` | `epd_tps.{h,c}` of the same revision. Changed: one call powers up and waits; no standby state. Registers: TI SLVSAQ8G | Apache-2.0 |
| `epd_panel`, `epd_stream`, `epd_stream_port`, `epd_waveform` | Written for this repository | MIT |

`epd_waveform.bin` and `libepd_waveform_bin_reader_gcc.a` are linked from the
SiFli SDK (`customer/peripherals/display/epd_e0470a03/waveform`); this
repository has no copy.

In `../../boards/sf32lb57-epd-gyd7n6/`, `bsp_init.c`, `bsp_power.c`,
`bsp_board.h`, `board.h` and `hcpu/rtconfig.py` are unchanged files of the SiFli
SDK's `customer/boards/sf32lb57-epd_n16r16`; `bsp_pinmux.c` and `bsp_lcd_tp.c`
are changed from `boards/sf32lb57-epd-gyd7n6` of SiFli-EPD-Platform. All are
Apache-2.0 ([text](../../../../licenses/Apache-2.0.txt)).

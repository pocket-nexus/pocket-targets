# ArtInChip D125CxR-DEMO-V1.0 (`demo132-nor`) BSP

Standalone Luban-Lite RT-Thread board support unit for the ArtInChip **D125CxR-DEMO-V1.0** (`d12p` / `demo132-nor`) development board. No PocketJS headers are required to compile `aic_d125_bsp.c`.

## API

| Symbol | Purpose |
| --- | --- |
| `aic_d125_demo132_bsp_init()` | Applies the board `ULOG_OUTPUT_LVL` filter when `ULOG_USING_FILTER` is enabled. |
| `aic_d125_demo132_get_info(out)` | Populates static board name, panel driver (`panel-ek79007ad`), native resolution (`1024×600`), and touch controller (`gt911`, 5 contacts). |

## Board Facts

All pins, memory sizes, and partition boundaries match ArtInChip Luban-Lite 1.3.3 (`target/d12p/demo132-nor/`):

| Subsystem | Hardware / Setting |
| --- | --- |
| SoC | ArtInChip D125EDS (XuanTie E907F RISC-V `rv32imafc` / `ilp32f`, 480 MHz) |
| PSRAM | 32 MB SiP PSRAM (`0x2000000` bytes at 252 MHz, `PLL_FRA0 = 504 MHz`) |
| SPI NOR | 16 MB QSPI0 NOR flash (`42 MHz` bus clock, `norflash0`) |
| Display | 7" 1024×600 @ 60 Hz MIPI-DSI (`panel-ek79007ad`, `pclk = 52 MHz`, RGB565, double-buffered `CONFIG_AIC_PAN_DISPLAY=y`, enable GPIO `PE.16`) |
| Touch | Goodix GT911 capacitive touch on `i2c0` (`RST = PA.10`, `INT = PA.11`, up to 5 contacts) |
| 2D GPU | ArtInChip GE2D in 16 KB DMA CMDQ mode (`CONFIG_AIC_GE_CMDQ=y`, `CONFIG_AIC_GE_CMDQ_BUF_LENGTH=16384`; requires `# CONFIG_RT_USING_PM is not set`) |
| Console | UART0 (`uart0`, 115200 8N1) |

### SPI NOR Partition Layout (`target/d12p/demo132-nor/pack/image_cfg.json`)

| Partition | Offset | Size | Purpose |
| --- | --- | --- | --- |
| `spl` | `0x000000` | 512 KB | `bootloader.aic` (tinySPL + USB upgrader) |
| `env` / `env_r` | `0x080000` | 128 KB × 2 | Environment blocks |
| `userid` | `0x0c0000` | 256 KB | User ID storage |
| `os` | `0x100000` | 3 MiB | `d12p_os.itb` (RT-Thread kernel + PocketJS runtime + embedded `.pkb`) |
| `rodata` | `0x400000` | 10 MiB | Optional read-only filesystem image |
| `data` | `0xe00000` | 1 MiB | Optional LittleFS partition |

## Upstream Origin and Licenses

- Board profile, display panel driver (`panel-ek79007ad`), GT911 touch driver, and SPI NOR partition map come from **ArtInChip Luban-Lite 1.3.3** (commit `8e0607f7`, `target/d12p/demo132-nor/`, `target/configs/d12p_demo132-nor_rt-thread_helloworld_defconfig`, Apache-2.0).
- Files in this directory (`aic_d125_bsp.h`, `aic_d125_bsp.c`) are MIT-licensed.

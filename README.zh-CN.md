# @pocketjs/targets

[English](./README.md) · **简体中文**

**让 [PocketJS](https://github.com/pocket-nexus/pocketjs) 应用跑在真实的开发板上。**
`@pocketjs/targets` 打包了从 PocketJS 应用到可烧录固件之间的全部环节：板级支持包（BSP）、
以 **JS（QuickJS）** 或 **AOT（MicroTS → Rust）** 模式运行应用的固件宿主、可选的外设模块，
以及驱动厂商 SDK（`idf.py`、`scons`）和烧录工具（`esptool`、`sftool`、`upgcmd`）的适配器。

在 `pocket.host.config.ts` 里导入一个板子目标，`pocket build --deploy` 就会生成原生工程、
调用厂商 SDK 编译并烧录到板子上。你的仓库只保留 UI 代码，以及确有需要时自己的原生插件：
不需要 fork SDK 工程，也不需要复制 `main.c`、分区表或 AOT crate。

[![npm](https://img.shields.io/npm/v/%40pocketjs%2Ftargets?label=%40pocketjs%2Ftargets)](https://www.npmjs.com/package/@pocketjs/targets)
[![CI](https://github.com/pocket-nexus/pocket-targets/actions/workflows/ci.yml/badge.svg)](https://github.com/pocket-nexus/pocket-targets/actions/workflows/ci.yml)
[![PocketJS](https://img.shields.io/badge/%40pocketjs%2Fframework-%E2%89%A50.18-34d399)](https://github.com/pocket-nexus/pocketjs)
[![license: MIT](https://img.shields.io/badge/license-MIT-blue)](./LICENSE)

## 支持的板子

| 板子 | SoC | 屏幕 | 应用可用的输入 | JS | AOT | SDK |
| --- | --- | --- | --- | :-: | :-: | --- |
| [M5Stack Tab5](./targets/m5stack-tab5/) | ESP32-P4 | 5" 720×1280 MIPI-DSI，按 2× 绘制为 640×360 横屏 | 触摸 | ✅ 默认 | ✅ | ESP-IDF |
| [M5Stack CoreP4X (C157)](./targets/m5stack-corep4x/) | ESP32-P4 rev 3 | 2.64" 480×480 MIPI-DSI，双缓冲 | 触摸 | ✅ 默认 | ✅ | ESP-IDF |
| [M5Stack StopWatch (C152)](./targets/m5stack-stopwatch/) | ESP32-S3 | 1.75" 466×466 圆形 AMOLED，TE 同步 | 触摸 | ✅ 默认 | ✅ | ESP-IDF |
| [M5Stack StickS3 (K150)](./targets/m5stack-sticks3/) | ESP32-S3 + 8 MB PSRAM | 1.14" 135×240 IPS | 正面与侧面按键（需外设模块） | ✅ 默认 | ✅ | ESP-IDF |
| [M5Stack CoreS3、CoreS3 SE、CoreS3 Lite](./targets/m5stack-cores3/) | ESP32-S3 + 8 MB PSRAM | 2" 320×240 IPS | 触摸 | ✅ 默认 | ✅ | ESP-IDF |
| [M5Stack AtomS3R](./targets/m5stack-atoms3r/) | ESP32-S3 + 8 MB PSRAM | 0.85" 128×128 IPS | 屏幕按键 | ✅ 默认 | ✅ | ESP-IDF |
| [M5Stack PaperMono (C153、C153-Lite)](./targets/m5stack-papermono/) | ESP32-S3R8 | 3.97" 480×800 墨水屏（SSD1677），16 级灰阶（每秒约 47 次扫描）或 1 bpp 差分刷新，软件渲染 | 触摸、KEY1、KEY2 | ✅ 默认（[需要 PocketJS 源码检出](./targets/m5stack-papermono/README.md#build-and-flash)） | ✅（同左） | ESP-IDF |
| [Sugarat 圆屏徽章](./targets/sugarat-esp32s3-round/)（SDGOODS ESP32-S3） | ESP32-S3R8 | 1.85" 360×360 圆形 ST77916 QSPI LCD，TE 同步 | 触摸、按键（驱动实例 `key`） | ✅ 默认 | ✅ | ESP-IDF |
| [M5Stack AtomS3 / AtomS3R](./targets/m5stack-atoms3/) | ESP32-S3，不使用 PSRAM | 0.85" 128×128 IPS | 屏幕按键（需外设模块） | — | ✅ 仅 AOT | ESP-IDF |
| [SiFli SF32LB57 MosaicoX](./targets/sifli-sf32lb57-mosaicox/) | SF32LB57 | 480×480 AMOLED，EPIC GPU | 触摸、KEY1 | ✅ 仅 JS | — | SiFli SDK（SCons） |
| [SiFli SF32LB57 墨水屏](./targets/sifli-sf32lb57-epd-gyd7n6/) | SF32LB57 | 4.7" 684×1216 E0470A03 墨水屏，16 级灰阶，85 Hz 扫描，按 342×608 以 2× 绘制，软件渲染 | 触摸、KEY1、前光、扬声器 | ✅ 仅 JS（[需要 PocketJS 源码检出](./targets/sifli-sf32lb57-epd-gyd7n6/README.md#build-and-flash)） | — | SiFli SDK（SCons） |
| [ArtInChip D125CxR-DEMO-V1.0](./targets/aic-d125-demo132/) | D125EDS | 7" 1024×600 MIPI-DSI（`ek79007ad`），按 2× 绘制为 512×300，GE2D GPU | 5 点触摸（GT911） | ✅ 仅 JS | — | Luban-Lite（SCons） |
| [Amazon Kindle Paperwhite 5](./targets/kindle-kpw5/) | MediaTek MT8110 | 6.8" 1236×1648 300 PPI Carta 1200 墨水屏（`hwtcon_v2`），按 2× 绘制为 618×824 | 5 点触摸（`pt_mt`）、电源键 | ✅ 仅 JS | — | Kindle Linux（Zig CC + Cargo） |
| [PocketBook 电子书阅读器](./targets/pocketbook/) | ARM Linux，glibc 2.23 | 墨水屏，经固件的 inkview 库输出；按 2× 绘制 480×272，居中显示，超出屏幕时缩小 | 触摸、按键 | ✅ 仅 JS | — | inkview（cargo-zigbuild） |
| [M5Stack CardputerZero，HDMI](./targets/m5stack-cardputer-zero/) | RP3A0（Raspberry Pi CM0） | 720×1280 HDMI 触摸屏，按 2× 绘制 360×640，KMS 上的 GLES 2 | 5 点触摸（USB） | ✅ 仅 JS | — | Raspberry Pi OS（cargo-zigbuild、SSH） |
| [Garmin nüvi 250](./targets/garmin-nuvi250/) | ARM926（ARMv5TE） | 3.5" 320×240 LCD，软件渲染 | 触摸 | — | ✅ 仅 AOT | 打过补丁的原厂固件中的一个程序（Cargo + clang） |
| [TrimUI Brick](./targets/trimui-brick/) | 全志 A133P | 1024×768 屏幕，按 2× 绘制 512×384，经 SDL2 使用 GLES 2 | 按键 | ✅ 默认 | ✅ | NextUI（cargo-zigbuild、adb） |

**同一个 AtomS3 固件可同时运行在 AtomS3 和 AtomS3R 上**：BSP 在启动时从 eFuse 读取芯片封装，
据此选择对应板子的引脚和芯片。AtomS3 目标只支持 AOT，因为 QuickJS guest 放不进内部 RAM。

<details>
<summary><b>导入路径、Host ID 与可选模块</b></summary>

| 板子 | 导入路径 | 目标导出名 | Host ID（`--target`） | 逻辑视口 | 可选模块 |
| --- | --- | --- | --- | --- | --- |
| Tab5 | `@pocketjs/targets/m5stack-tab5` | `m5stackTab5` | `m5stack-tab5` | 640×360，密度 2 | `m5stackTab5Peripherals` |
| CoreP4X | `@pocketjs/targets/m5stack-corep4x` | `m5stackCoreP4X` | `m5stack-corep4x` | 480×480 | — |
| PaperMono | `@pocketjs/targets/m5stack-papermono` | `m5stackPaperMono` | `m5stack-papermono` | 480×800 | —（基础目标自带驱动：`battery`、`backlight`、`tone`、`power`、`epaper`） |
| StopWatch | `@pocketjs/targets/m5stack-stopwatch` | `m5stackStopwatch` | `m5stack-stopwatch` | 466×466 | — |
| StickS3 | `@pocketjs/targets/m5stack-sticks3` | `m5stackStickS3` | `m5-sticks3` | 135×240 | `m5stackStickS3Peripherals` |
| CoreS3、SE、Lite | `@pocketjs/targets/m5stack-cores3` | `m5stackCoreS3` | `m5stack-cores3` | 320×240 | `m5stackCoreS3Bus`（CoreS3）、`m5stackCoreS3SEBus`（SE、Lite） |
| AtomS3R | `@pocketjs/targets/m5stack-atoms3r` | `m5stackAtomS3R` | `m5stack-atoms3r` | 128×128 | `m5stackAtomS3RBus` |
| AtomS3 / AtomS3R | `@pocketjs/targets/m5stack-atoms3` | `m5stackAtomS3` | `m5stack-atoms3` | 128×128 | `m5stackAtomS3Peripherals` |
| Sugarat 圆屏徽章 | `@pocketjs/targets/sugarat-esp32s3-round` | `sugaratRound` | `sugarat-esp32s3-round` | 360×360 | `espIdfWifi`（`wifi`）、`espIdfPeer`（`peer`）；基础目标自带驱动：`battery`、`backlight`、`tone`、`power`、`imu`、`key` |
| MosaicoX | `@pocketjs/targets/sifli-sf32lb57-mosaicox` | `sifliSf32lb57MosaicoX` | `sifli-sf32lb57-mosaicox` | 480×480 | — |
| SF32LB57 墨水屏 | `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6` | `sifliSf32lb57EpdGyd7n6` | `sifli-sf32lb57-epd-gyd7n6` | 342×608，density 2 | — |
| D125CxR-DEMO-V1.0 | `@pocketjs/targets/aic-d125-demo132` | `aicD125Demo132` | `aic-d125-demo132` | 512×300，密度 2 | — |
| Kindle Paperwhite 5 | `@pocketjs/targets/kindle-kpw5` | `kindleKpw5` | `kindle-kpw5` | 618×824，密度 2 | `kindleKpw5Peripherals` |
| PocketBook | `@pocketjs/targets/pocketbook` | `pocketBook` | `pocketbook` | 480×272，密度 2 | —（没有 `compose()`） |
| CardputerZero（HDMI） | `@pocketjs/targets/m5stack-cardputer-zero` | `m5stackCardputerZeroHdmi` | `m5stack-cardputer-zero-hdmi` | 360×640，密度 2 | —（`compose()` 接受程序，不接受模块） |
| nüvi 250 | `@pocketjs/targets/garmin-nuvi250` | `garminNuvi250` | `garmin-nuvi250` | 320×240 | —（没有 `compose()`） |
| TrimUI Brick | `@pocketjs/targets/trimui-brick` | `trimuiBrick` | `trimui-brick` | 512×384，密度 2 | —（`compose()` 接受模式和主机名，不接受模块） |

每块 M5Stack 板子还把自己的 BSP 导出为原生模块（`m5stackTab5Bsp`、`m5stackStickS3Bsp` 等）；
外设代码需要屏幕或触摸句柄的板子，还会导出宿主模块（`m5stackTab5Host`、`m5stackStopwatchHost`、
`m5stackCoreP4XHost`）。你自己的模块在 `depends` 中声明其中之一即可。MosaicoX 的板级模块导出为
`sifliSf32lb57MosaicoXBoard`；D125CxR-DEMO-V1.0 的 BSP 模块导出为 `aicD125Demo132Bsp`。

| 可选模块 | 写入设备桥（device bridge）的内容 |
| --- | --- |
| `m5stackTab5Peripherals` | INA226 总线电压与电流、RX8130CE RTC、BMI270 IMU、CPU 温度、USB-C / USB-A / 耳机插入检测、屏幕面板型号、SD 卡目录、RS485 文本、I2C 扫描；以及开关、背光、休眠、关机等请求 |
| `m5stackStickS3Peripherals` | 带中断时间戳的正面/侧面按键、PM1 电量、充电状态与电源键点击、BMI270 IMU、麦克风电平、扬声器音调、亮度、NVS 持久化数值 |
| `m5stackAtomS3Peripherals` | 按键单击 / 长按映射为 `POCKET_BTN_CIRCLE` / `POCKET_BTN_CROSS`、MPU6886 或 BMI270 IMU、红外 NEC 发射、I2C 扫描、Wi-Fi 扫描、UART 监视、PWM、ADC、USB Serial/JTAG |
| `kindleKpw5Peripherals` | 电量/充电/电压/温度/循环次数、EPDC 面板温度/VCOM/波形、墨水屏刷新次数/耗时/波形模式/抖动/反色状态、双色温冷暖前光（`frontlight` / `warmth` 请求）、触摸压力与接触面积、系统时钟 |
| `sifliSf32lb57EpdGyd7n6Controls` | 不经过设备桥（SiFli 没有设备桥）：由 `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6/controls` 提供 `setFrontlight`（冷光、暖光或混合）、`refreshPanel`、`setVcom` 与 `milliseconds` |
| `sifliSf32lb57EpdGyd7n6Speaker` | 同样不经过设备桥：由 `@pocketjs/targets/sifli-sf32lb57-epd-gyd7n6/speaker` 提供 `playTrack`（在指定时刻用扬声器播放应用自带的音轨）与 `stopTrack` |

</details>

新增一块板子就是在 `targets/` 下加一个目录，再在 `package.json` 和 `index.ts` 中导出；
详见[参与贡献](#参与贡献)。

## 它能做什么

- **一条命令为板子构建并烧录应用。** `pocket build` 生成 ESP-IDF 或 SiFli SCons 工程，
  调用厂商构建并输出一个 `<output>.bin`；`pocket build --deploy` 在此基础上完成烧录。
- **每次构建都可以在 JS 与 AOT 之间切换。** `compose({ mode: "aot" })` 用 MicroTS 把同一份
  TypeScript 源码编译成 Rust 静态库，并自动生成对应的 Cargo 工作区；`mode: "js"` 则嵌入
  QuickJS bundle。
- **不改动板子本身就能加入外设和你自己的 C 代码。** 外设服务和产品插件都是 `PocketNativeModule`。
  模块声明 ESP-IDF 组件或 SCons 源文件、Kconfig 配置、组件仓库依赖、生命周期钩子（`init`、
  `beforeFrame`、`onRequest` 等）以及它写入的设备桥字段；`compose({ modules })` 会把这些全部接入固件。
- **把硬件数据以类型化字段交给应用。** C 代码调用 `pocket_bridge_set_number("batteryLevel", 87)`，
  应用读取 `device.batteryLevel`。JS 模式下由 `connectDevice()` 每帧投递；AOT 模式下由生成的
  Rust 宿主写入同样的字段。
- **保留已有的原生工程。** `pocket-targets-sync` 生成自动链接文件（`autolink.cmake`、
  `autolink_scons.py`、合并后的 `sdkconfig.defaults` / `proj.conf`、C 钩子分发器），
  `idf.py`、`scons`、`cmake`、`west` 或 `cargo` 工程只需一行 include 即可接入。
- **脱离 PocketJS 单独使用 BSP。** 每个 `targets/*/bsp/*` 目录都是不依赖 PocketJS 的普通
  ESP-IDF 组件，并逐个引脚记录了移植来源的上游代码。

## 工作原理

```mermaid
flowchart TB
  app["你的应用<br/>main.tsx · pocket.host.config.ts"]
  plugin["你的原生模块<br/>（可选）"]
  subgraph pkg["@pocketjs/targets"]
    target["targets/#lt;board#gt;<br/>BSP · 宿主 main.c · pocket.host.json<br/>分区表 · sdkconfig / proj.conf"]
    core["core/<br/>模块依赖图 · 钩子分发器 · autolink 生成器"]
    kit["kits/esp-idf · kits/sifli · kits/aic<br/>工程生成 · AOT 工作区 · 烧录"]
  end
  cli["pocket build / pocket build --deploy<br/>（@pocketjs/cli）"]
  sdk["厂商 SDK 与烧录工具<br/>idf.py + esptool · scons + sftool · scons + upgcmd"]
  fw["板子上的 #lt;output#gt;.bin"]

  app --> cli
  plugin --> target
  target --> core --> kit
  cli --> kit --> sdk --> fw
```

| 层 | 目录 | 职责 |
| --- | --- | --- |
| 模块模型 | [`core/`](./core/) | `defineNativeModule()`、按 `depends` 做拓扑排序、生成 `pocket_modules_gen.{h,c}`（C 钩子分发器），以及为 `esp-idf`、`sifli`、`cmake`、`zephyr`、`cargo` 生成 autolink 文件 |
| SDK 套件 | [`kits/esp-idf/`](./kits/esp-idf/)、[`kits/sifli/`](./kits/sifli/)、[`kits/aic/`](./kits/aic/) | 把板子描述转换成兼容 `defineHostTarget()` 的对象，提供 `.compose()` 与 `.syncAutolink()`；生成原生工程和 AOT Cargo 工作区，执行 SDK 构建，合并并烧录二进制 |
| ESP-IDF 应用宿主 | [`kits/esp-idf/components/pocket_app`](./kits/esp-idf/components/pocket_app/) | 在板子的屏幕和输入上以 JS 或 AOT 模式运行应用的 ESP-IDF 组件，并提供设备桥 |
| 板子 | [`targets/`](./targets/) | 每块板子一个目录：BSP、宿主 `main.c`、宿主契约、默认配置、可选外设模块、`index.ts` |

板子目标本身就是一个 PocketJS host target（`kind: "pocket-host-target/1"`），并带有 `build`
构建配方，因此 `pocket check`、`pocket compile`、`pocket build` 按内置宿主的方式处理它。
**宿主契约（`pocket.host.json`）描述设备是什么**（视口、刷新节奏、输入能力）；
**构建配方描述固件如何产出。** 当组合进来的模块新增了能力（capabilities），适配器会派生出
一份包含这些能力的新宿主契约。

## 快速开始

### 环境要求

| 适用于 | 需要安装 |
| --- | --- |
| 所有构建 | [Bun](https://bun.sh) 1.2 及以上、[`@pocketjs/cli`](https://www.npmjs.com/package/@pocketjs/cli)（`bun add -g @pocketjs/cli`）、应用中的 `@pocketjs/framework` 0.18 及以上、通过 `rustup` 安装的 Rust |
| ESP32 系列板子 | [ESP-IDF](https://docs.espressif.com/projects/esp-idf/) `>=6.0,<6.3`（设置 `IDF_PATH`，或安装在 `~/esp/esp-idf`）、`esptool`（随 ESP-IDF 提供） |
| ESP32-S3 板子 | 乐鑫 Xtensa Rust 工具链 `esp`，用 [`espup`](https://github.com/esp-rs/espup) 安装 |
| ESP32-P4 板子 | PocketJS `rust-toolchain.toml` 固定的 Rust 工具链，并安装 `riscv32imafc-unknown-none-elf` target |
| SiFli 板子 | [SiFli SDK](https://github.com/OpenSiFli/SiFli-SDK)（设置 `SIFLI_SDK`，或已 source 其 `export.sh`）、`scons`、Rust target `thumbv8m.main-none-eabihf`、[`sftool`](https://github.com/OpenSiFli/sftool) |
| ArtInChip D125 板子 | ArtInChip Luban-Lite 1.3.3（设置 `LUBAN_LITE_ROOT`，或安装在 `~/luban-lite`）、`scons`、Rust target `riscv32imafc-unknown-none-elf`、`upgcmd`（位于 `$LUBAN_LITE_ROOT/tools/scripts/upgcmd`） |
| Kindle Paperwhite 5 | [Zig](https://ziglang.org/)（`zig` 在 `PATH` 中）、Rust target `armv7-unknown-linux-gnueabihf`、已获取 root SSH 访问权限的 Kindle（`ssh kindle`） |
| PocketBook | [Zig](https://ziglang.org/)、[`cargo-zigbuild`](https://github.com/rust-cross/cargo-zigbuild)、`libclang`、Rust target `armv7-unknown-linux-gnueabi` |
| CardputerZero（HDMI） | [Zig](https://ziglang.org/)、[`cargo-zigbuild`](https://github.com/rust-cross/cargo-zigbuild)、Rust target `aarch64-unknown-linux-gnu`、开发板的 root SSH 访问 |
| nüvi 250 | `clang`、`ld.lld`、`llvm-objcopy`、PocketJS 所用 Rust 工具链的 `rust-src`；打过 [nuvi-kit](https://github.com/vuksavic/nuvi-kit) `apps` 补丁的设备 |
| TrimUI Brick | [Zig](https://ziglang.org/)、[`cargo-zigbuild`](https://github.com/rust-cross/cargo-zigbuild)、Rust target `aarch64-unknown-linux-gnu`、`adb`、高于 0.18.0 的 PocketJS |

两种模式都需要 Rust：JS 构建会从源码编译 PocketJS 运行时静态库，AOT 构建还会编译应用库。
当 `idf.py` 或 `scons` 不在 `PATH` 中时，构建适配器会自行 source `$IDF_PATH/export.sh`
或 SiFli SDK 的 `export.sh`。SiFli 构建会通过 PocketJS 获取 QuickJS-NG 源码，
除非 `POCKETJS_QUICKJS_SOURCE` 指定了一个目录。SiFli 构建还会把 bundle 中的图片烘焙成
`<output>.epic`（EPIC 可直接读取的副本表）并链接进固件。bundle 仍保留每张图片自己的副本。

#### PocketJS 源码

原生构建要编译 PocketJS 源码树（`platforms/<sdk>/`、`engine/`、Cargo workspace），
npm 包 `@pocketjs/framework` 不包含这些内容。某个 framework 版本第一次构建时，适配器从
PocketJS 的 GitHub Release `v<version>` 下载 `pocketjs-<version>.tar.gz`（0.18.0 为 52.8 MB），
按该 Release 的 `pocket-release.json` 核对大小和 SHA-256，解压到
`~/.cache/pocketjs/sources/pocketjs-<version>`。之后的构建直接读缓存。
以 PocketJS 源码检出形式安装的 `@pocketjs/framework`（`bun link`、`file:` 依赖）会被直接使用，
不下载。

| 变量 | 作用 |
| --- | --- |
| `POCKETJS_ROOT` | 改用这份 PocketJS 源码检出构建，不下载 |
| `POCKETJS_CACHE_DIR` | 代替 `~/.cache/pocketjs` 的缓存目录（设置了 `XDG_CACHE_HOME` 时默认为 `$XDG_CACHE_HOME/pocketjs`） |
| `POCKETJS_RELEASE_BASE_URL` | 代替 `https://github.com/pocket-nexus/pocketjs/releases/download` 的下载地址，例如镜像；其下的路径为 `v<version>/pocket-release.json` |

### 1. 安装

```sh
bun add @pocketjs/framework @pocketjs/targets
```

想使用尚未发布的改动时，可以改从 Git 安装：`bun add github:pocket-nexus/pocket-targets`。

### 2. 让应用指向一块板子

```ts
// pocket.host.config.ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackTab5 } from "@pocketjs/targets/m5stack-tab5";

export default defineHostConfig({
  host: m5stackTab5,
  app: {
    id: "com.example.tab5.hello",
    title: "Tab5 Hello",
    version: "0.1.0",
    entry: "main.tsx",
    output: "tab5-hello",
    framework: "solid",
    viewport: { fixed: { logical: [640, 360], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
    tickHz: 60,
  },
});
```

[`examples/tab5-hello`](./examples/tab5-hello/) 是一个完整的 Tab5 触摸示例应用；[`examples/kindle-ink-studio`](./examples/kindle-ink-studio/) 是面向 Kindle Paperwhite 5 的墨水屏交互创意工作室示例。

### 3. 构建与烧录

```sh
pocket check                                         # 用板子的宿主契约校验应用
pocket build                                         # -> dist/runtime/tab5-hello.bin
pocket build --deploy -- --port /dev/cu.usbmodem101  # 构建后通过 USB 烧录
```

`pocket build` 默认输出到配置文件旁的 `dist/runtime/`，可用 `--out` 指定其他目录。
生成的原生工程保留在该目录下便于排查：ESP-IDF 为 `idf-project/`、`idf-build/`，AOT 模式还有
`aot-workspace/`；SiFli 为 `sifli-project/`；ArtInChip Luban-Lite 为 `aic-app/`；Kindle Linux 为 `kindle-project/`；PocketBook 为 `pocketbook-project/`；Linux KMS 为 `linux-project/`；nüvi 为 `nuvi-project/`。`sdkconfig.defaults`、`proj.conf` 或 `defconfig` 发生变化时，
`aot-workspace/`；SiFli 为 `sifli-project/`；ArtInChip Luban-Lite 为 `aic-app/`；Kindle Linux 为 `kindle-project/`；PocketBook 为 `pocketbook-project/`；Linux KMS 为 `linux-project/`；NextUI 为 `nextui-project/`。`sdkconfig.defaults`、`proj.conf` 或 `defconfig` 发生变化时，
下一次构建会清除旧配置并重新配置。

`--` 之后的参数传给烧录工具：

| ESP-IDF（`esptool`） | SiFli（`sftool`） | ArtInChip（`upgcmd`） | Kindle Linux（`ssh` / `scp`） |
| --- | --- | --- | --- |
| `--port <dev>` / `-p`（默认 `$ESPPORT`，否则由 esptool 自动探测） | `--port <dev>` / `-p`（必填；默认 `$SIFLI_PORT` 或 `$SFTOOL_PORT`） | `--port <dev>` / `-p`（可选 UART0，用于触发 `aicupg`；默认 `$AIC_PORT`） | `--host <ssh-host>` / `-H`（默认 `$KINDLE_HOST` 或 `kindle`） |
| `--baud <rate>` / `-b`（默认 460800） | `--baud <rate>` / `-b`（默认 1000000） | `--baud <rate>` / `-b`（默认 115200） | `--dir <remote-dir>`（默认 `/mnt/us/pocketjs/<output>`） |
| `--merged`：把合并镜像写到 `0x0`（会擦除 NVS） | `--with-bootloader`：同时烧录 bootloader | `--no-trigger`：跳过 UART0 `aicupg` 触发；`--no-reset`：跳过复位 | `--library` / `--no-library`（默认开启：写入 `/mnt/us/documents/<Title>.sh` 及 `--icon <png>`），`--kual` |
| `--esptool <cmd>`（或 `$POCKET_ESPTOOL`） | `--sftool <cmd>`（或 `$POCKET_SFTOOL`） | `--upgcmd <cmd>`（或 `$POCKET_AIC_UPGCMD`） | `--no-run`、`--background` / `-d` |
| `--dry-run`：只打印命令 | `--dry-run`：只打印命令 | `--dry-run`：只打印命令 | `--dry-run`：只打印命令 |

不加 `--merged` 时，ESP-IDF 烧录按 `flasher_args.json` 把每个分段写到各自偏移，NVS 数据保持不变。

PocketBook 部署到通过 USB 挂载的设备：`--mount <dir>` / `-m` 指定设备存储的根目录
（默认取第一个含有 `applications` 目录的已挂载卷），`--dry-run` 只打印要复制的文件。

Linux KMS 开发板经 SSH 部署：`--host <ssh-host>` / `-H`（默认
`$POCKET_LINUX_HOST`）、`--ssh-config <file>`、`--dir <remote-dir>`（默认
`/opt/pocketjs/<output>`）、`--enable`（同时设为开机启动）、`--no-run` 和
`--dry-run`。部署会安装一个 systemd 单元；如果目录不是 `pocket build`
安装的，部署会拒绝替换它。

nüvi 部署到通过 USB 挂载的设备存储或 SD 卡：`--mount <dir>` / `-m` 指定存储的根目录
（默认取唯一含有 `Garmin` 目录的已挂载卷），`--dry-run` 只打印要复制的文件。
NextUI 设备经 `adb` 部署：`--serial <id>` / `-s` 指定设备，`--dry-run` 只打印命令。
部署会替换 SD 卡上的 `Tools/<platform>/<output>.pak` 并保留其中的 `args.txt`；
如果该 pak 不是 `pocket build` 安装的，部署会拒绝替换它。

## 组合模块

### 板载外设与 AOT 模式

```ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { m5stackStickS3, m5stackStickS3Peripherals } from "@pocketjs/targets/m5stack-sticks3";

export default defineHostConfig({
  host: m5stackStickS3.compose({
    mode: "aot",                          // StickS3 默认 "js"，也可选 "aot"
    modules: [m5stackStickS3Peripherals], // 按键、电池、IMU、麦克风、扬声器接入设备桥
  }),
  app: {
    id: "com.example.sticks3.app",
    title: "StickS3 App",
    version: "0.1.0",
    entry: "main.tsx",
    output: "sticks3-app",
    framework: "solid",
    viewport: { fixed: { logical: [135, 240], presentation: "native" } },
    features: ["input.buttons", "text.glyphs.baked"],
    tickHz: 30,
    aot: true,
    model: "compiled",
  },
});
```

`compose()` 返回一个新目标，原目标保持不变；可以链式调用，`extend()` 是它的别名。

| ESP-IDF `compose()` 选项 | 作用 |
| --- | --- |
| `mode` | `"js"` 或 `"aot"`；目标会拒绝它不支持的模式（AtomS3 仅支持 AOT） |
| `modules` | 额外的 `PocketNativeModule`，连同其 `depends` 一起解析 |
| `sdkconfig` | 在板子和模块默认值之后应用的 `CONFIG_…` 配置行 |
| `partitions` | 替换板子默认分区表的 CSV（模块的 `espIdf.partitions` 也可以替换） |
| `host` | 改用另一份 `pocket.host.json` |
| `bridge` | 供 AOT 代码生成使用的应用级桥字段与事件 |
| `aot.images` | `"preload"`、`"in-place"` 或 `"none"`：AOT 图片的加载方式 |
| `aot.textureBudget` | `"in-place"` 图片的纹理预算（字节） |
| `aot.customCrate` | 用手写的 AOT crate 替代自动生成的工作区 |
| `aot.customValueRust`、`aot.customEventRust` | 插入到生成的 value / event 处理函数中的 Rust 语句 |

| SiFli `compose()` 选项 | 作用 |
| --- | --- |
| `modules` | 额外的 `PocketNativeModule` |
| `projConf` | 最后合并进 `proj.conf` 的 `CONFIG_…` 配置行 |
| `host` | 改用另一份 `pocket.host.json` |
| `linkerOrderFile` | 链接段排序文件（`-Wl,--section-ordering-file=`） |
| `nativeTextures` | 设为 `false` 时不链接 EPIC 格式的图片表：节省 flash，EPIC 无法从 bundle 直接读取的图片改由 CPU 绘制。默认 `true`；墨水屏板用软件绘制，默认 `false`，并声明 `display.grayscale` 以预烘焙灰度纹理 |

| Kindle `compose()` 选项 | 作用 |
| --- | --- |
| `modules` | 额外的 `PocketNativeModule`（如 `kindleKpw5Peripherals` 或自定义 C 像素画布模块） |
| `cflags`、`ldflags`、`defines` | 额外的编译/链接参数与宏定义 |
| `host` | 改用另一份 `pocket.host.json` |
| `sshHost` | 覆盖 `--deploy` 默认的 SSH 主机别名 |

| Linux KMS `compose()` 选项 | 作用 |
| --- | --- |
| `program` | `{ root }`：用自己的 Cargo 包替换 kit 的单应用程序，基于 `pocket-linux-panel` 编写 |
| `host` | 另一个 `pocket.host.json` |
| `service` | systemd 单元的字段：`user`、`groups`、`conflicts`、`after`、`minFreeKbytes`、`polkit`、`description` |

| NextUI `compose()` 选项 | 作用 |
| --- | --- |
| `mode` | `js`（默认）或 `aot` |
| `allowHosts` | 包的 worker 可以通过 HTTPS 访问的主机（JS 模式）。默认：无 |

### Kindle 墨水屏刷新

Kindle 运行时根据发生变化的像素决定每次刷新的矩形、波形和时机，应用只负责绘制，不需要管理刷新。
相互接触的、有变化的 16×16 格子组成一组：

| 内容 | 刷新方式 |
| --- | --- |
| 只有黑白变化的一组 | `DU`，只驱动变化的像素 |
| 含灰色变化的一组 | `GL16`，只驱动变化的像素 |
| 280 ms 内持续变化的一组（书写、滚动、动画） | 对变化的像素做黑白预览：同一批像素反复翻转时用 `A2`，否则用 `DU` |
| 预览过的像素：周围内容停止变化 0.5 秒后；若旁边的内容一直在变，则为 1 秒后 | `GL16`，恢复灰度 |
| 有残影的格子：连续变化停止 0.5 秒后，其他变化 3 秒后，最迟在残影出现 10 秒后 | `GLR16`，驱动这些格子的全部像素 |
| 一帧内变化达到屏幕的 30% | 对变化区域做一次 `GLR16`，驱动全部像素 |
| 同一区域的每第六次 `GLR16` | 改用会闪烁的 `GC16` |

深色模式下用 `GLKW16` 和 `GCK16` 代替 `GLR16` 和 `GC16`。提交刷新和等待完成都在独立线程中进行，
面板忙碌时应用继续运行；面板完成之前又发生变化的内容只会以最新像素再发送一次。

| 请求 | 作用 |
| --- | --- |
| `eink.refresh full` | 用 `GC16` 刷新整个屏幕 |
| `eink.refresh partial` | 用 `GLR16` 刷新整个屏幕，不闪烁 |
| `eink.mode auto` | 使用上述规则（默认） |
| `eink.mode a2`、`eink.mode du` | 所有变化都用该波形以黑白绘制；切换模式之前，灰度和残影保持不变 |
| `eink.mode glr16`、`eink.mode gc16` | 用该波形驱动变化格子的全部像素 |
| `eink.dither none`、`bayer`、`atkinson` | 灰度转换方式 |
| `eink.invert 0`、`eink.invert 1` | 深色模式 |
| `eink.swipe left`、`right`、`up`、`down` | 为下一次内容刷新或请求的刷新加上滑动动画 |

### 你自己的原生插件

```ts
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "@pocketjs/targets/core";
import { m5stackStopwatch, m5stackStopwatchHost } from "@pocketjs/targets/m5stack-stopwatch";

const badge = defineNativeModule({
  id: "stopwatch-badge",
  root: import.meta.dir,
  depends: [m5stackStopwatchHost],           // 可以访问 m5_target/stopwatch.h
  espIdf: {
    components: ["./native/badge"],           // ESP-IDF 组件目录
    requires: ["badge"],
    idfDependencies: { "espressif/esp_jpeg": "1.3.2" },
    sdkconfig: ["CONFIG_ESP_WIFI_ENABLED=y"],
  },
  hooks: {
    headers: ["badge_plugin.h"],
    init: "badge_plugin_init",
    beforeFrame: "badge_plugin_before_frame",
    onRequest: "badge_plugin_on_request",
  },
  bridge: {
    fields: ["badgeSlots", "badgeActive"],
    events: [{ event: "badgeClosed", field: "badgeClosed", op: "increment" }],
  },
});

export default defineHostConfig({
  host: m5stackStopwatch.compose({ mode: "aot", modules: [badge] }),
  app: { /* … */ },
});
```

生成的 `pocket_modules_gen.c` 按依赖顺序调用各模块的钩子；板子的 `host/main.c` 在固件生命周期的
固定位置调用这个分发器：

| 钩子 | C 签名 | 调用时机 |
| --- | --- | --- |
| `init` | `void fn(void)` | 一次，在屏幕和输入初始化之后、应用启动之前 |
| `onAppStart` | `void fn(pocket_app *app)` | 一次，在 `pocket_app_start` 成功之后 |
| `onGuestReady` | `void fn(void *context, struct JSContext *js_ctx)` | JS 模式：QuickJS 上下文创建之后、bundle 执行之前 |
| `beforeFrame` | `void fn(void *context)` | 每帧，在应用 tick 之前 |
| `beforePresent` | `int32_t fn(void *context, pocket_runtime *runtime)` | JS 模式：每帧在运行时推进之后、present 之前；返回非零会跳过 present 并作为该帧状态 |
| `afterFrame` | `void fn(void *context, int32_t status)` | 每帧，在 present 之后 |
| `onRequest` | `void fn(void *context, const pocket_app_request *request)` | 应用每发出一条请求字符串调用一次 |
| `buttons` | `uint32_t fn(void *context)` | 每帧；所有模块返回的 `POCKET_BTN_*` 掩码按位或 |

`hooks.headers` 里的头文件负责声明这些函数，并自行 include 用到的类型
（`pocket_app/app.h`、`pocket_app/bridge.h`、`pocket_runtime.h`）。生成的 `pocket_modules_gen.h`
在所有平台上内容相同，只前向声明 `struct pocket_app`、`struct pocket_app_request` 和
`struct pocket_runtime`。

模块还可以贡献宿主能力（`capabilities`）、构建期 `.pak` 资源烘焙器（`assets`），以及其他构建系统的
挂载点（`sifli`、`cmake`、`zephyr`、`cargo`）。完整定义见 [`core/module.ts`](./core/module.ts)。

### 设备桥

设备桥把数值从原生代码传给应用，并把请求字符串从应用传回原生代码。

```c
#include "pocket_app/bridge.h"

pocket_bridge_set_number("batteryLevel", 87);
pocket_bridge_set_bool("charging", true);
pocket_bridge_set_text("rs485Text", "OK");
pocket_bridge_post_event("powerKey", 1);   // 进入队列，只投递一次
```

- **JS 模式**：在 `mount()` 中调用 `@pocketjs/targets/bridge` 的 `connectDevice(host)`。
  它每帧把变化的数值交给 `hostNumber` / `hostText` / `hostArray`，把事件交给 `hostEvent`，
  并把 `takeRequests()` 返回的字符串传给原生请求处理函数。
- **AOT 模式**：`main.tsx` 不会执行。适配器扫描 MicroTS 输出中的 `device_<field>_mut()` 访问器，
  生成写入每个已声明字段、执行每条事件绑定（`increment`、`add`、`set`、`push`）的 Rust 代码。
  只有应用设置了 `model: "compiled"` 才会有这些访问器；没有设置的应用照样能构建，但它和板子之间
  不会传递任何 bridge 数值、事件或请求。

槽位数量、事件队列深度、文本 / 数组长度上限都是 `pocket_app` 的 Kconfig 选项
（`CONFIG_POCKET_BRIDGE_*`）。

### 驱动接口

驱动接口建立在设备桥之上，是某一项设备功能（电池、背光、蜂鸣、按键……）的类型化契约。应用代码导入接口，
不出现板子的名字；由原生模块或 JS 代码提供实现。完整说明见 [drivers/README.md](./drivers/README.md)。

```ts
// 板级或产品模块：原生实现
defineNativeModule({ id: "myboard-drivers", root: import.meta.dir,
  drivers: [provideDriver(std.battery), provideDriver(std.button, { name: "keyA" })], … });

// 应用（JS 模式）
const battery = useDriver(std.battery);          // @pocketjs/targets/drivers/runtime
<Text>{battery.available() ? `${battery.level()}%` : "--"}</Text>
```

- 组合时生成 `pocket_drivers_gen.h`：类型化的发布函数（`pocket_drv_battery_set_level(87)`）和模块需要定义的
  方法原型（`void pocket_drv_backlight_setLevel(int32_t level, bool persist)`）；生成的分发器把
  `backlight.setLevel 80 1` 请求转换为对这些函数的调用。模块的 C 代码只通过这个头文件与应用交互，
  头文件再包含所在平台的设备桥头文件（ESP-IDF、Kindle Linux）。
- 每个被提供的接口会给目标加上能力 `driver.<id>`；`app.features: ["driver.battery"]` 会让
  `pocket check` 拒绝没有该实现的目标。
- `provideJsDriver(iface, factory)` 在客户端用 JS 实现接口：可作为固件没有原生实现时的回退
  （桌面预览、模拟器），也可作为覆盖（基于 `io.i2c` / `io.uart` worker 资源的驱动、组合其他驱动）。
- `drivers/std.ts` 定义了 `battery`、`backlight`、`tone`、`haptics`、`button`、`power`、`imu`、`wifi` 和 `peer`。
  其他接口使用带命名空间的 id，例如 `sugarat.mic`（能力 `driver.sugarat.mic`，默认实例名 `mic`）。

### 用 TypeScript 驱动 Grove 接口（ESP-IDF，JS 模式）

板子的总线模块会安装 `globalThis.pocketBus`（[drivers/bus.ts](./drivers/bus.ts)），
`@pocketjs/targets/drivers/m5stack` 里的驱动都跑在它上面：Grove 接口上的 I2C、普通电平、ADC、PWM 和 WS2812 灯。

```ts
host: m5stackCoreS3.compose({ modules: [m5stackCoreS3Bus] }),
```

| 模块 | 接口（黄线、白线） |
| --- | --- |
| `m5stackTab5Bus` | A（G53、G54） |
| `m5stackStopwatchBus` | A（G10、G11） |
| `m5stackStickS3Bus` | A（G9、G10），M5Stack 称为 PORT.CUSTOM |
| `m5stackCoreS3Bus` | A（G2、G1）、B（G9、G8）、C（G17、G18） |
| `m5stackCoreS3SEBus` | A（G2、G1），CoreS3 Lite 也用它 |
| `m5stackAtomS3RBus` | A（G2、G1），M5Stack 称为 PORT.CUSTOM |

- 模块会打开接口的 5 V。没有电池的 CoreS3 在外部已经给接口供 5 V 时不会打开。
- 单独的任务操作引脚，不占用应用任务：`submit` 只把事务拷进队列，结果随之后的某一帧返回。最多 32 个事务排队。
- 所有接口共用一个 I2C 控制器（100 kHz），谁用就切到谁。引脚操作会从 I2C 手里拿走接口，I2C 再用时拿回。脚本的每一步都以 STOP 结束，读寄存器用重复 START。
- 同时最多两根线输出 PWM，5 Hz 到 1 MHz。
- 其他板子用 `@pocketjs/targets/kits/esp-idf/bus` 的 `espIdfBus({ ports: { A: [2, 1] }, i2cHz })`。

### Wi-Fi 与对端链路（ESP-IDF）

`@pocketjs/targets/kits/esp-idf/net` 中的两个可选模块，把 ESP-IDF 板子连到网络上的一个程序：

```ts
// pocket.host.config.ts
host: sugaratRound.compose({
  modules: [
    espIdfWifi({ ssid: process.env.POCKET_WIFI_SSID, password: process.env.POCKET_WIFI_PASSWORD }),
    espIdfPeer({ url: "ws://192.168.1.20:8787/pad" }),
  ],
}),

// 应用
const relay = usePeer();                          // @pocketjs/targets/drivers/peer
relay.onMessage((text) => …);
relay.send(JSON.stringify({ x, y }));
```

- **对端由固件指定，应用不指定。** PocketJS 的 UI 侧没有网络模块，HTTP 和 MQTT 是 worker 资源。`peer` 是一条
  设备链路，和串口一样；它连到哪里由构建决定。
- `espIdfWifi` 在 ESP32-S3 上提供 `wifi`。开机时连接应用用 `connect(persist = true)` 保存的网络，没有则连接配置里
  写的网络；失败后 1 s 重试，间隔翻倍到 16 s。保存的密码以明文存在 NVS 中，配置里的密码以明文写进固件。
  默认关闭 modem sleep（`CONFIG_POCKET_WIFI_POWER_SAVE`）。
- `espIdfPeer` 通过 WebSocket 提供 `peer`，只收发文本消息。某个网络接口拿到地址后打开链路，断开 2 s 后重新打开。
  写 socket 的只有一个任务，`send` 只入队（64 条）；socket 设置了 `TCP_NODELAY`。`wss:` 用 ESP-IDF CA 证书包
  校验服务器证书。
- 收到的消息留在 provider 中，直到应用确认：每帧把未确认的消息作为一个文本值交给应用，`usePeer` 把每条消息只交付
  一次，并在同一帧内确认。模块把 `CONFIG_POCKET_BRIDGE_TEXT_MAX` 提高到 4096，单条消息最长 4080 字节。

[examples/sugarat-gamepad](./examples/sugarat-gamepad/) 通过一个 Bun 中继，把两块徽章用作浏览器游戏的手柄。

## 保留自己的原生工程（Bare 模式）

如果已有的 `idf.py`、`scons`、`cmake`、`west` 或 `cargo` 工程掌控着构建入口，可以生成 autolink
文件后直接 include：

```sh
bunx pocket-targets-sync --config pocket.host.config.ts --out .pocket-build/autolink
# 一个配置里有多个宿主时用 --target <id>；不传 --out 时输出到 .pocket-build/autolink/<id>/
```

| 平台 | 生成的文件 | 接入方式 |
| --- | --- | --- |
| `esp-idf` | `autolink.cmake`、`sdkconfig.defaults`（板子 + 模块 + 模式）、`idf_component.yml`、`pocket_modules_gen.{h,c}` | 在工程 `CMakeLists.txt` 中、`components.cmake` 和 `project()` 之前 `include(autolink.cmake)`；`main` 组件使用 `POCKET_AUTOLINK_REQUIRES`、`POCKET_AUTOLINK_MODULES_C`、`POCKET_AUTOLINK_EMBED_FILES` |
| `sifli` | `autolink_scons.py`、`proj.conf`、`pocket_modules_gen.{h,c}` | 在 `SConscript` 中 `exec(open('autolink_scons.py').read(), globals())`，再调用 `pocket_autolink(env, objs)` |
| `cmake` | `autolink.cmake`、`pocket_modules_gen.{h,c}` | `include(autolink.cmake)`，再调用 `pocket_autolink_target(<target>)` |
| `zephyr` | `autolink.cmake`、`prj.conf`、`pocket_modules_gen.{h,c}` | 在 `find_package(Zephyr)` 之前 `include(autolink.cmake)` |
| `cargo` | `autolink_cargo.toml` | 把其中的 `[dependencies]` 与 `pocket-autolink` feature 合并进固件 crate |

对 ESP-IDF、SiFli 和 ArtInChip 目标，`pocket-targets-sync` 会像 `pocket build` 一样定位
[PocketJS 源码](#pocketjs-源码)（需要时下载），并把路径写进 autolink 文件：`autolink.cmake`
在没有 `-DPOCKETJS_ROOT` 和 `$POCKETJS_ROOT` 时设置 `POCKETJS_ROOT`，`autolink_scons.py`
在 `os.environ["POCKETJS_ROOT"]` 未设置时设置它。

Bare 模式下的 ESP-IDF 工程还需要在 `autolink.cmake` 之后、`project()` 之前 include
`kits/esp-idf/components/pocket_app/components.cmake`，使用板子的 `partitions.csv`，
以板子的 `host/main.c` 为 `main.c` 模板，并在 `main/CMakeLists.txt` 中调用
`pocket_app(TARGET … NAME … HOST_CONFIG …)`。`pocket build` 生成的工程
（`dist/runtime/idf-project/`）就是这些写法的可用参考。

`core/` 会根据模块挂载点生成 `cmake`、`zephyr`、`cargo` 的 autolink 文件；
**本仓库目前还没有板子目标使用这三种平台。**

## 脱离 PocketJS 使用 BSP

| 组件 | 板子 | 文档 |
| --- | --- | --- |
| `m5_bsp_tab5` | M5Stack Tab5 | [README](./targets/m5stack-tab5/bsp/m5_bsp_tab5/README.md) |
| `m5_bsp_corep4x` | M5Stack CoreP4X | [README](./targets/m5stack-corep4x/bsp/m5_bsp_corep4x/README.md) |
| `m5_bsp_stopwatch` | M5Stack StopWatch | [README](./targets/m5stack-stopwatch/bsp/m5_bsp_stopwatch/README.md) |
| `m5_bsp_papermono` | M5Stack PaperMono | [README](./targets/m5stack-papermono/bsp/m5_bsp_papermono/README.md) |
| `m5_bsp_sticks3` | M5Stack StickS3 | [README](./targets/m5stack-sticks3/bsp/m5_bsp_sticks3/README.md) |
| `m5_bsp_cores3` | M5Stack CoreS3 / CoreS3 SE / CoreS3 Lite | [README](./targets/m5stack-cores3/bsp/m5_bsp_cores3/README.md) |
| `m5_bsp_atoms3` | M5Stack AtomS3 / AtomS3R | [README](./targets/m5stack-atoms3/bsp/m5_bsp_atoms3/README.md) |
| `sugarat_round_bsp` | Sugarat 圆屏徽章（SDGOODS ESP32-S3） | [README](./targets/sugarat-esp32s3-round/bsp/sugarat_round_bsp/README.md) |
| `kindle_kpw5_bsp` | Amazon Kindle Paperwhite 5 | [README](./targets/kindle-kpw5/bsp/README.md) |

把组件目录加入 `EXTRA_COMPONENT_DIRS` 并在 `REQUIRES` 中声明即可。这些 API 返回 ESP-IDF 句柄
（`esp_lcd_panel_handle_t`、`esp_lcd_touch_handle_t`、`i2c_master_bus_handle_t` 等）。
对于 SiFli MosaicoX，`@pocketjs/targets/sifli-sf32lb57-mosaicox/board` 在不导入 PocketJS 的前提下
导出板级包、BSP 和外设驱动的路径，供独立的 SCons 构建使用。

## 仓库结构

```text
core/                      模块模型、依赖图解析、C 分发器、autolink 生成器、PocketJS 源码定位
kits/
  esp-idf/                 ESP-IDF 适配器、AOT 工作区生成器、esptool 辅助
    components/pocket_app/ JS/AOT 应用宿主组件与设备桥
    rust/                  pocket_app_aot（AOT 宿主 crate）与 pocket_app_aot_build
    bridge.ts              JS 模式的 connectDevice()
  sifli/                   SiFli SCons 适配器与 sftool 辅助
  aic/                     ArtInChip Luban-Lite SCons 适配器与 upgcmd 辅助
  kindle/                  Kindle Linux 墨水屏适配器、C 运行时宿主、Zig CC + Cargo 构建与 SSH/图书库部署辅助
  pocketbook/              PocketBook 适配器、Rust inkview 宿主（host/）、cargo-zigbuild 构建与 USB 存储部署
  linux/                   Linux KMS 适配器、GL 桩库、单应用 Rust 宿主（host/）、KMS 与触摸 crate（rust/）、SSH 与 systemd 部署
  nuvi/                    nüvi 适配器（AOT，Cargo + clang + ld.lld），USB 存储部署
targets/<board>/
  index.ts                 原生模块 + 板子目标（createEspIdfBoardTarget / createSifliBoardTarget / createAicBoardTarget / createKindleBoardTarget / createPocketBookTarget / createNuviTarget）
  nextui/                  NextUI 适配器，SDL2、GLES 2 与 ALSA 链接桩库，Tools pak，adb 部署
targets/<board>/
  index.ts                 原生模块 + 板子目标（createEspIdfBoardTarget / createSifliBoardTarget / createAicBoardTarget / createKindleBoardTarget / createPocketBookTarget / createNextUiTarget）
  pocket.host.json         宿主契约：视口、刷新节奏、能力
  bsp/                     板级支持（普通 ESP-IDF 组件，或 SiFli 板级包）
  host/main.c              固件入口：硬件初始化、pocket_app 配置、pocket_modules_* 调用
  modules/                 可选外设模块
  partitions.csv、sdkconfig.defaults / proj.conf
tools/sync.ts              pocket-targets-sync 命令行
examples/tab5-hello/       Tab5 最小触摸示例
examples/papermono-hello/  PaperMono 示例：16 级灰阶、动画、触摸与前光
examples/papermono-diff/   PaperMono 黑白两种底色下的 1 bpp 差分刷新
examples/sugarat-drivers/  Sugarat 圆屏徽章驱动接口示例（电池、背光、蜂鸣、按键）
examples/sugarat-gamepad/  两块 Sugarat 徽章作为浏览器游戏手柄（Wi-Fi、对端链路、Bun 中继）
examples/kindle-ink-studio/ Kindle Paperwhite 5 墨水屏创意工作室示例
examples/epaper-hello/     SF32LB57 墨水屏板示例：16 级灰阶、淡入淡出、动画与触摸
examples/epaper-mv/        同一块板子上的 71 秒动画：墨水屏为什么慢，驱动怎样让它动起来
tests/                     bun test 测试
```

## 开发

`devDependencies` 会从 npm 安装 `@pocketjs/framework` 和类型定义；CI 运行的是同样的命令。

```sh
git clone https://github.com/pocket-nexus/pocket-targets.git
cd pocket-targets
bun install          # @pocketjs/framework 0.18.0、@types/bun、typescript
bun test             # 模块依赖图、代码生成、工程生成、源码下载、烧录参数解析
bun run typecheck    # tsc --noEmit
```

要针对未发布的 PocketJS 改动测试，把 `node_modules/@pocketjs/framework` 换成指向一份已执行过
`bun install` 的 PocketJS 源码检出的软链接；之后的构建也会使用这份源码。

测试会在临时目录中生成完整的 ESP-IDF 和 SiFli 工程，但不会运行 SDK；源码下载用本地伪造的
Release 测试，不访问网络。其中一个测试用本机 `cc`
编译生成的 C 分发器，找不到 C 编译器时自动跳过。固件构建需要[环境要求](#环境要求)中的 SDK，
并在真机上验证。

发布新版本的方式是在 `main` 上提高 `package.json` 的 `version`：
[`release.yml`](./.github/workflows/release.yml) 会运行测试，通过 Trusted Publishing 发布到 npm，
并创建 GitHub Release。

## 参与贡献

欢迎贡献新板子的适配、外设模块和 SDK 套件。每块板子都是自包含的目录，贡献时不需要改动 `core/`
或其他板子。

**新增 ESP-IDF 板子**

1. 创建 `targets/<vendor>-<board>/`，包含 `bsp/<component>/`（不引用 PocketJS 的普通 ESP-IDF 组件）、
   `host/main.c`、`pocket.host.json`、`partitions.csv`、`sdkconfig.defaults` 和 `index.ts`。
   同芯片的现有板子可以作为模板。
2. 在 `index.ts` 中用 `defineNativeModule()` 声明 BSP，用 `createEspIdfBoardTarget()` 声明板子；
   `supportedModes` 只列出板子内存放得下的模式。
3. 在 `package.json`（`exports`）和 [`index.ts`](./index.ts) 中导出，并把目标加入
   `tests/esp-idf-adapter.test.ts` 的目标列表。
4. 编写 BSP 的 `README.md`：板子参数、API、带提交哈希的上游来源和许可证；保留上游的版权与 SPDX
   行，许可证全文放在 `licenses/` 中。
5. 在中英文 README 中加入这块板子，用 `examples/tab5-hello` 或你自己的应用完成构建和烧录，
   并把命令与结果写进 Pull Request。

**新增 SiFli 板子**：步骤相同，改为在 `boards/<board>/` 下放 SiFli 板级包，并提供
`peripherals/SConscript`、`proj.conf`，使用 `createSifliBoardTarget()`；可参考
[`targets/sifli-sf32lb57-mosaicox`](./targets/sifli-sf32lb57-mosaicox/)。

**新增外设模块**：把组件放在 `targets/<board>/modules/` 下，依赖板子的 BSP 或宿主模块，并在板子的
`index.ts` 中声明钩子和桥字段。

提交 Pull Request 前请运行 `bun test` 和类型检查。PR 标题和提交信息使用 Conventional Commits
（`feat(sticks3): …`、`fix(esp-idf): …`、`docs: …`）。编码 Agent 请阅读 [AGENTS.md](./AGENTS.md)，
其中列出了本仓库的约束和检查项。

## 许可证

本仓库自行编写的代码以 [MIT 许可证](./LICENSE)发布。从 M5Stack、乐鑫（Espressif）、Bosch Sensortec、LovyanGFX、
思澈（SiFli）等上游项目移植的文件保留原有的版权声明、SPDX 头和许可证（MIT、Apache-2.0、
BSD-2-Clause、BSD-3-Clause）。每个 BSP 的 `README.md` 列出了其来源和许可证，
[`THIRD_PARTY_NOTICES.txt`](./THIRD_PARTY_NOTICES.txt) 是总索引。包含 BSD 许可代码的固件需要在其文档中
附带相应的版权声明。

PocketJS 是 [Pocket Nexus](https://pocket.nexus) 旗下项目。

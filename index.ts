export * from "./core/index.ts";
export { std, standardDrivers } from "./drivers/index.ts";
export {
  connectDevice,
  createEspIdfBoardTarget,
  espIdfBus,
  espIdfPeer,
  espIdfWifi,
  pocketAppModule,
  type ComposeEspIdfOptions,
  type DeviceHost,
  type EspIdfBoardSpec,
  type EspIdfBusOptions,
  type EspIdfChip,
  type DeviceNamespace,
} from "./kits/esp-idf/index.ts";
export {
  m5stackTab5,
  m5stackTab5Bsp,
  m5stackTab5Bus,
  m5stackTab5Host,
  m5stackTab5Peripherals,
} from "./targets/m5stack-tab5/index.ts";
export {
  m5stackStopwatch,
  m5stackStopwatchBsp,
  m5stackStopwatchBus,
  m5stackStopwatchHost,
} from "./targets/m5stack-stopwatch/index.ts";
export {
  m5stackStickS3,
  m5stackStickS3Bsp,
  m5stackStickS3Bus,
  m5stackStickS3Peripherals,
} from "./targets/m5stack-sticks3/index.ts";
export {
  m5stackPaperMono,
  m5stackPaperMonoBsp,
  m5stackPaperMonoDrivers,
  m5stackPaperMonoHost,
} from "./targets/m5stack-papermono/index.ts";
export {
  m5stackCoreP4X,
  m5stackCoreP4XBsp,
  m5stackCoreP4XHost,
} from "./targets/m5stack-corep4x/index.ts";
export {
  createSifliBoardTarget,
  stageSifliProject,
  type ComposeSifliOptions,
  type SifliBoardSpec,
  type StagedSifliProject,
} from "./kits/sifli/index.ts";
export {
  m5stackAtomS3,
  m5stackAtomS3Bsp,
  m5stackAtomS3Peripherals,
} from "./targets/m5stack-atoms3/index.ts";
export { m5stackAtomS3R, m5stackAtomS3RBus } from "./targets/m5stack-atoms3r/index.ts";
export {
  m5stackCoreS3,
  m5stackCoreS3Bsp,
  m5stackCoreS3Bus,
  m5stackCoreS3SEBus,
} from "./targets/m5stack-cores3/index.ts";
export { sugaratRound, sugaratRoundBsp, sugaratRoundDrivers } from "./targets/sugarat-esp32s3-round/index.ts";
export {
  sifliSf32lb57MosaicoX,
  sifliSf32lb57MosaicoXBoard,
} from "./targets/sifli-sf32lb57-mosaicox/index.ts";
export {
  sifliSf32lb57EpdGyd7n6,
  sifliSf32lb57EpdGyd7n6Controls,
  sifliSf32lb57EpdGyd7n6Speaker,
  sifliSf32lb57EpdGyd7n6Host,
} from "./targets/sifli-sf32lb57-epd-gyd7n6/index.ts";
export {
  createAicBoardTarget,
  deployAicBuild,
  parseAicFlashArgs,
  resolveLubanLiteRoot,
  resolveUpgcmdCommand,
  stageAicApp,
  type AicBoardSpec,
  type ComposeAicOptions,
  type ParsedAicFlashArgs,
  type StagedAicApp,
} from "./kits/aic/index.ts";
export {
  aicD125Demo132,
  aicD125Demo132Bsp,
} from "./targets/aic-d125-demo132/index.ts";
export {
  createKindleBoardTarget,
  deployKindleBuild,
  parseKindleDeployArgs,
  pocketKindleRuntimeModule,
  renderKindleLauncherScript,
  renderKindleLibraryScriptlet,
  stageKindleProject,
  type ComposeKindleOptions,
  type KindleBoardSpec,
  type ParsedKindleDeployArgs,
  type StagedKindleProject,
} from "./kits/kindle/index.ts";
export {
  kindleKpw5,
  kindleKpw5Bsp,
  kindleKpw5Host,
  kindleKpw5Peripherals,
} from "./targets/kindle-kpw5/index.ts";
export {
  createPocketBookTarget,
  deployPocketBookBuild,
  detectPocketBookMount,
  parsePocketBookDeployArgs,
  renderPocketBookCargoToml,
  renderPocketBookLauncher,
  stagePocketBookProject,
  type ParsedPocketBookDeployArgs,
  type PocketBookTargetSpec,
} from "./kits/pocketbook/index.ts";
export { pocketBook } from "./targets/pocketbook/index.ts";
export {
  createLinuxBoardTarget,
  deployLinuxBuild,
  parseLinuxDeployArgs,
  renderLinuxService,
  stageLinuxProject,
  type ComposeLinuxOptions,
  type LinuxBoardSpec,
  type LinuxHostTarget,
  type LinuxProgram,
  type LinuxServiceSpec,
  type ParsedLinuxDeployArgs,
  type StagedLinuxProject,
} from "./kits/linux/index.ts";
export {
  createNuviTarget,
  deployNuviBuild,
  detectNuviMounts,
  parseNuviDeployArgs,
  renderNuviFields,
  stageNuviProject,
  type NuviDeviceSpec,
  type NuviHostTarget,
  type ParsedNuviDeployArgs,
} from "./kits/nuvi/index.ts";
export { m5stackCardputerZeroHdmi } from "./targets/m5stack-cardputer-zero/index.ts";
export { garminNuvi250 } from "./targets/garmin-nuvi250/index.ts";
export {
  createNextUiTarget,
  deployNextUiBuild,
  parseNextUiDeployArgs,
  stageNextUiProject,
  type ComposeNextUiOptions,
  type NextUiBoardSpec,
  type NextUiHostTarget,
  type ParsedNextUiDeployArgs,
  type StagedNextUiProject,
} from "./kits/nextui/index.ts";
export { trimuiBrick } from "./targets/trimui-brick/index.ts";

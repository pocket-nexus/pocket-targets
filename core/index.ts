export {
  POCKET_NATIVE_MODULE_KIND,
  collectBridgeSchema,
  defineNativeModule,
  isNativeModule,
  resolveModulePath,
  resolveModules,
  type BridgeEventBinding,
  type BridgeFieldKind,
  type CargoModuleSpec,
  type CmakeModuleSpec,
  type EspIdfModuleSpec,
  type ModuleBridgeSpec,
  type ModuleHooks,
  type NativeModuleInput,
  type NativePlatformKind,
  type PocketNativeModule,
  type ResolvedBridgeSchema,
  type SifliModuleSpec,
  type ZephyrModuleSpec,
} from "./module.ts";
export {
  generateAutolinkArtifacts,
  generateModuleDispatcher,
  mergeKconfigLines,
  type AutolinkOptions,
  type GeneratedDispatcher,
} from "./codegen.ts";
export {
  writeAutolinkDirectory,
  writeFileIfChanged,
  type ComposableHostTarget,
} from "./target.ts";

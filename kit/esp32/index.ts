import {
  compilerOnly,
  defineHostTarget,
  type GenericRuntimeRelease,
  type PocketHostTarget,
  type RuntimeBuildHost,
} from "@pocketjs/framework/host-config";
import { createEsp32RuntimeBuilder, type Esp32BuildOptions } from "./build.ts";
import { createEsp32Flasher, type Esp32FlashOptions } from "./flash.ts";
import { createEsp32Repacker } from "./repack.ts";

export interface Esp32BoardOptions extends Esp32BuildOptions, Esp32FlashOptions {
  /** Host contract ID (must match `pocket.host.json`). */
  readonly id: string;
  readonly title: string;
  /** Board directory root (pass `import.meta.dir`). */
  readonly root: string;
  /** Path to `pocket.host.json` relative to `root` (default: "./pocket.host.json"). */
  readonly host?: string;
  /** Published prebuilt generic runtime release manifest (`pocket-runtime-release/1`). */
  readonly release?: GenericRuntimeRelease;
  /** Optional local prebuilt runtime directory relative to `root`. */
  readonly runtimeDirectory?: string;
  /** Build hosts capable of compiling ESP-IDF firmware from source. */
  readonly buildHosts?: readonly RuntimeBuildHost[];
}

/** Factory for defining an ESP32 PocketJS board target in ~15 lines. */
export function createEsp32Board(options: Esp32BoardOptions): PocketHostTarget {
  const repack = createEsp32Repacker({ target: options.id });
  const deploy = createEsp32Flasher({ defaultBaud: options.defaultBaud });
  const run = createEsp32RuntimeBuilder(options);
  return defineHostTarget({
    host: options.host ?? "./pocket.host.json",
    root: options.root,
    title: options.title,
    build: {
      hosts: options.buildHosts ?? ["darwin-arm64", "darwin-x64", "linux-x64", "linux-arm64"],
      steps: compilerOnly(),
      artifact: "{outdir}/runtime",
      sourceInputs: [
        options.host ?? "./pocket.host.json",
        `${options.firmwareDir ?? "firmware"}/CMakeLists.txt`,
        `${options.firmwareDir ?? "firmware"}/partitions.csv`,
        `${options.firmwareDir ?? "firmware"}/sdkconfig.defaults`,
        `${options.firmwareDir ?? "firmware"}/main`,
      ],
      run,
      genericRuntime: {
        repack,
        extension: ".bin",
        ...(options.release ? { release: options.release } : {}),
        ...(options.runtimeDirectory ? { runtimeDirectory: options.runtimeDirectory } : {}),
        deploy,
      },
    },
  });
}

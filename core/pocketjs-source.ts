// Locates the PocketJS source tree a native build compiles against.
//
// The npm package `@pocketjs/framework` holds the compiler and CLI, not the
// native sources (`platforms/<sdk>/`, `engine/`, the Cargo workspace). A build
// takes them from the first of:
//
//   1. `POCKETJS_ROOT`; it must contain the platform's path, or this throws.
//   2. The framework directory, when it is a PocketJS checkout: the directory
//      `POCKETJS_FRAMEWORK_ROOT` names, or else the nearest ancestor of the
//      project that is a checkout or has `node_modules/@pocketjs/framework`
//      (a `bun link` or `file:` dependency).
//   3. The cached source release of the framework's version:
//      `<cache>/sources/pocketjs-<version>`, where `<cache>` is
//      `POCKETJS_CACHE_DIR`, or `$XDG_CACHE_HOME/pocketjs`, or
//      `~/.cache/pocketjs`.
//   4. A download. `pocket-release.json` of GitHub Release `v<version>` names
//      the source archive with its size and SHA-256; the archive is checked
//      against both, unpacked beside the cache entry and renamed into place.
//      An interrupted download leaves a `.pocketjs-<version>-*` directory
//      there; a later download deletes those older than a day.
//      `POCKETJS_RELEASE_BASE_URL` replaces
//      `https://github.com/pocket-nexus/pocketjs/releases/download`.
import { createHash } from "node:crypto";
import {
  existsSync,
  mkdirSync,
  mkdtempSync,
  readdirSync,
  readFileSync,
  renameSync,
  rmSync,
  statSync,
  writeFileSync,
} from "node:fs";
import { homedir } from "node:os";
import { dirname, join, resolve } from "node:path";

/** Native platforms whose build compiles PocketJS sources, and the path each needs. */
export const POCKETJS_PLATFORM_PATHS = {
  "esp-idf": "platforms/esp-idf/pocket_runtime",
  sifli: "platforms/sifli/SConscript",
  aic: "platforms/aic/SConscript",
  kindle: "programs/sdk/archive/Cargo.toml",
  pocketbook: "engine/ui-surface/Cargo.toml",
  linux: "platforms/linux/drm/Cargo.toml",
  nuvi: "engine/microts-runtime/Cargo.toml",
  "nintendo-dsi": "programs/sdk/archive/Cargo.toml",
} as const;

export type PocketJsSourcePlatform = keyof typeof POCKETJS_PLATFORM_PATHS;

export const DEFAULT_POCKETJS_RELEASE_BASE_URL = "https://github.com/pocket-nexus/pocketjs/releases/download";

/** Written into a cached source tree; records where it came from. */
export const POCKETJS_SOURCE_MARKER = ".pocket-source.json";

type Env = Readonly<Record<string, string | undefined>>;

export interface ResolvePocketJsRootOptions {
  readonly platform: PocketJsSourcePlatform;
  /** Directory the project's `@pocketjs/framework` is looked up from. Default: the working directory. */
  readonly projectDir?: string;
  /** Environment read for the variables above. Default: `process.env`. */
  readonly env?: Env;
  /** Replaces `fetch` (tests). */
  readonly fetch?: (url: string) => Promise<Response>;
  /** Receives progress lines. Default: `console.log`. */
  readonly log?: (line: string) => void;
}

interface FrameworkDir {
  readonly dir: string;
  readonly version?: string;
}

const SEMVER = /^\d+\.\d+\.\d+(?:-[A-Za-z0-9.-]+)?$/;
const FILE_NAME = /^[A-Za-z0-9][A-Za-z0-9_.-]*$/;

function readJson(path: string): unknown {
  try {
    return JSON.parse(readFileSync(path, "utf8"));
  } catch {
    return undefined;
  }
}

function frameworkVersion(dir: string): string | undefined {
  const pkg = readJson(join(dir, "package.json")) as { version?: unknown } | undefined;
  return typeof pkg?.version === "string" ? pkg.version : undefined;
}

/** A directory whose package.json carries the `"pocketjs": { "protocol": n }` marker. */
function isFrameworkRoot(dir: string): boolean {
  const pkg = readJson(join(dir, "package.json")) as { pocketjs?: { protocol?: unknown } } | undefined;
  return Number.isInteger(pkg?.pocketjs?.protocol);
}

/** The framework `pocket` runs with: `POCKETJS_FRAMEWORK_ROOT`, else the nearest checkout or install. */
function findFramework(projectDir: string, env: Env): FrameworkDir | undefined {
  const explicit = env.POCKETJS_FRAMEWORK_ROOT?.trim();
  if (explicit) {
    const dir = resolve(explicit);
    return { dir, version: frameworkVersion(dir) };
  }
  for (let dir = resolve(projectDir); ; dir = dirname(dir)) {
    if (isFrameworkRoot(dir)) return { dir, version: frameworkVersion(dir) };
    const installed = join(dir, "node_modules", "@pocketjs", "framework");
    if (existsSync(join(installed, "package.json"))) {
      return { dir: installed, version: frameworkVersion(installed) };
    }
    if (dirname(dir) === dir) return undefined;
  }
}

export function cacheRoot(env: Env = process.env): string {
  const explicit = env.POCKETJS_CACHE_DIR?.trim();
  if (explicit) return resolve(explicit);
  const xdg = env.XDG_CACHE_HOME?.trim();
  return join(xdg ? resolve(xdg) : join(env.HOME?.trim() || homedir(), ".cache"), "pocketjs");
}

interface SourceAsset {
  readonly file: string;
  readonly bytes: number;
  readonly sha256: string;
}

function readSourceAsset(manifest: unknown, version: string, url: string): SourceAsset {
  type Manifest = {
    schema?: unknown;
    version?: unknown;
    source?: Partial<SourceAsset> & { format?: unknown };
  };
  const m = manifest as Manifest | undefined;
  if (m?.schema !== "pocket-release/1" || m.version !== version) {
    throw new Error(`${url} is not the pocket-release/1 manifest of PocketJS ${version}`);
  }
  const source = m.source;
  if (
    !source ||
    source.format !== "tar.gz" ||
    typeof source.file !== "string" ||
    !FILE_NAME.test(source.file) ||
    typeof source.sha256 !== "string" ||
    !/^[0-9a-f]{64}$/.test(source.sha256) ||
    typeof source.bytes !== "number" ||
    !Number.isSafeInteger(source.bytes) ||
    source.bytes <= 0
  ) {
    throw new Error(`${url} lists no valid source archive`);
  }
  return { file: source.file, bytes: source.bytes, sha256: source.sha256 };
}

async function fetchOk(fetchImpl: (url: string) => Promise<Response>, url: string): Promise<Response> {
  let response: Response;
  try {
    response = await fetchImpl(url);
  } catch (error) {
    throw new Error(`unable to download ${url}: ${error instanceof Error ? error.message : String(error)}`);
  }
  if (!response.ok || !response.body) {
    throw new Error(`unable to download ${url} (HTTP ${response.status})`);
  }
  return response;
}

const WORK_PREFIX = ".pocketjs-";
const ABANDONED_AFTER_MS = 24 * 60 * 60 * 1000;

/** Delete download directories an interrupted build left behind a day or more ago. */
function removeAbandonedDownloads(parent: string): void {
  const cutoff = Date.now() - ABANDONED_AFTER_MS;
  for (const name of readdirSync(parent)) {
    if (!name.startsWith(WORK_PREFIX)) continue;
    const path = join(parent, name);
    try {
      if (statSync(path).mtimeMs < cutoff) rmSync(path, { recursive: true, force: true });
    } catch {
      // Removed by another build.
    }
  }
}

function megabytes(bytes: number): string {
  return `${(bytes / 1e6).toFixed(1)} MB`;
}

async function downloadSource(params: {
  readonly version: string;
  readonly target: string;
  readonly env: Env;
  readonly fetch: (url: string) => Promise<Response>;
  readonly log: (line: string) => void;
}): Promise<void> {
  const base = (
    params.env.POCKETJS_RELEASE_BASE_URL?.trim() || DEFAULT_POCKETJS_RELEASE_BASE_URL
  ).replace(/\/+$/, "");
  const manifestUrl = `${base}/v${params.version}/pocket-release.json`;
  const manifest = await (await fetchOk(params.fetch, manifestUrl)).json().catch(() => undefined);
  const asset = readSourceAsset(manifest, params.version, manifestUrl);
  const assetUrl = `${base}/v${params.version}/${asset.file}`;

  const parent = dirname(params.target);
  mkdirSync(parent, { recursive: true });
  removeAbandonedDownloads(parent);
  const work = mkdtempSync(join(parent, `${WORK_PREFIX}${params.version}-`));
  try {
    params.log(`PocketJS ${params.version}: downloading ${asset.file} (${megabytes(asset.bytes)}) from ${assetUrl}`);
    const archive = join(work, asset.file);
    const hash = createHash("sha256");
    const writer = Bun.file(archive).writer();
    let received = 0;
    const response = await fetchOk(params.fetch, assetUrl);
    for await (const chunk of response.body as unknown as AsyncIterable<Uint8Array>) {
      received += chunk.byteLength;
      if (received > asset.bytes) break;
      hash.update(chunk);
      writer.write(chunk);
    }
    await writer.end();
    const digest = hash.digest("hex");
    if (received !== asset.bytes || digest !== asset.sha256) {
      throw new Error(
        `${assetUrl} does not match ${manifestUrl}: expected ${asset.bytes} bytes with sha256 ${asset.sha256}, ` +
          `received ${received} bytes${received === asset.bytes ? ` with sha256 ${digest}` : ""}`,
      );
    }

    const unpacked = join(work, "unpacked");
    mkdirSync(unpacked);
    const tar = Bun.spawnSync(["tar", "-xzf", archive, "-C", unpacked], { stdout: "pipe", stderr: "pipe" });
    if (tar.exitCode !== 0) {
      throw new Error(`tar could not unpack ${asset.file}: ${new TextDecoder().decode(tar.stderr).trim()}`);
    }
    const entries = readdirSync(unpacked);
    const root = entries.length === 1 ? join(unpacked, entries[0]!) : undefined;
    if (!root || !statSync(root).isDirectory() || frameworkVersion(root) !== params.version) {
      throw new Error(`${asset.file} does not hold a single PocketJS ${params.version} source directory`);
    }
    const marker = { version: params.version, file: asset.file, sha256: asset.sha256, url: assetUrl };
    writeFileSync(join(root, POCKETJS_SOURCE_MARKER), `${JSON.stringify(marker, null, 2)}\n`);
    try {
      renameSync(root, params.target);
    } catch (error) {
      // Another build may have finished the same download first.
      if (!existsSync(join(params.target, POCKETJS_SOURCE_MARKER))) {
        throw new Error(
          `${params.target} exists without ${POCKETJS_SOURCE_MARKER}; delete it and build again ` +
            `(${error instanceof Error ? error.message : String(error)})`,
        );
      }
    }
    params.log(`PocketJS ${params.version}: source at ${params.target}`);
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}

/**
 * Return the PocketJS source directory for `platform`, downloading the source
 * release of the installed `@pocketjs/framework` version when no checkout is
 * configured. See the comment at the top of this file for the order.
 */
export async function resolvePocketJsRoot(options: ResolvePocketJsRootOptions): Promise<string> {
  const env = options.env ?? process.env;
  const required = POCKETJS_PLATFORM_PATHS[options.platform];

  const explicit = env.POCKETJS_ROOT?.trim();
  if (explicit) {
    const root = resolve(explicit);
    if (!existsSync(join(root, required))) {
      throw new Error(`POCKETJS_ROOT=${root} has no ${required}; point it at a PocketJS source checkout`);
    }
    return root;
  }

  const framework = findFramework(options.projectDir ?? process.cwd(), env);
  if (framework && existsSync(join(framework.dir, required))) return framework.dir;

  if (!framework?.version || !SEMVER.test(framework.version)) {
    throw new Error(
      `unable to locate PocketJS sources (${required}): install @pocketjs/framework in the project, ` +
        "whose version selects the source release to download, or set POCKETJS_ROOT to a PocketJS checkout",
    );
  }

  const version = framework.version;
  const target = join(cacheRoot(env), "sources", `pocketjs-${version}`);
  if (!existsSync(join(target, POCKETJS_SOURCE_MARKER))) {
    await downloadSource({
      version,
      target,
      env,
      fetch: options.fetch ?? ((url) => fetch(url)),
      log: options.log ?? ((line) => console.log(line)),
    });
  }
  if (!existsSync(join(target, required))) {
    throw new Error(
      `PocketJS ${version} has no ${required}; ` +
        `install a @pocketjs/framework release that supports ${options.platform}`,
    );
  }
  return target;
}

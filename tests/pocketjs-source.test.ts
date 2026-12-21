import { afterEach, beforeEach, describe, expect, test } from "bun:test";
import { createHash } from "node:crypto";
import {
  existsSync,
  mkdirSync,
  mkdtempSync,
  readdirSync,
  readFileSync,
  rmSync,
  utimesSync,
  writeFileSync,
} from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import {
  DEFAULT_POCKETJS_RELEASE_BASE_URL,
  POCKETJS_SOURCE_MARKER,
  generateAutolinkArtifacts,
  resolvePocketJsRoot,
} from "../core/index.ts";

const VERSION = "9.8.7";
const BASE = `${DEFAULT_POCKETJS_RELEASE_BASE_URL}/v${VERSION}`;

let dir: string;

beforeEach(() => {
  dir = mkdtempSync(join(tmpdir(), "pocketjs-source-"));
});

afterEach(() => {
  rmSync(dir, { recursive: true, force: true });
});

function writePackage(root: string, version: string, protocol?: number): void {
  mkdirSync(root, { recursive: true });
  writeFileSync(
    join(root, "package.json"),
    JSON.stringify({ name: "@pocketjs/framework", version, ...(protocol ? { pocketjs: { protocol } } : {}) }),
  );
}

/** A project with the npm framework installed (no native sources). */
function makeProject(version = VERSION): string {
  const project = join(dir, "app");
  writePackage(join(project, "node_modules/@pocketjs/framework"), version);
  return project;
}

/** A source archive `pocketjs-<version>.tar.gz` and the release that lists it. */
function makeRelease(options: { version?: string; manifestVersion?: string; sha256?: string } = {}) {
  const version = options.version ?? VERSION;
  const staging = join(dir, "staging");
  const tree = join(staging, `pocketjs-${version}`);
  writePackage(tree, version, 1);
  mkdirSync(join(tree, "platforms/esp-idf/pocket_runtime"), { recursive: true });
  writeFileSync(join(tree, "platforms/esp-idf/pocket_runtime/CMakeLists.txt"), "# runtime\n");
  const file = `pocketjs-${version}.tar.gz`;
  const archive = join(dir, file);
  const tar = Bun.spawnSync(["tar", "-czf", archive, "-C", staging, `pocketjs-${version}`]);
  expect(tar.exitCode).toBe(0);
  const bytes = readFileSync(archive);
  const manifest = {
    schema: "pocket-release/1",
    version: options.manifestVersion ?? version,
    source: {
      file,
      bytes: bytes.byteLength,
      sha256: options.sha256 ?? createHash("sha256").update(bytes).digest("hex"),
      format: "tar.gz",
    },
  };
  const requests: string[] = [];
  const fetch = async (url: string): Promise<Response> => {
    requests.push(url);
    if (url === `${BASE}/pocket-release.json`) return Response.json(manifest);
    if (url === `${BASE}/${file}`) return new Response(Bun.file(archive));
    return new Response("not found", { status: 404 });
  };
  return { fetch, requests };
}

describe("resolvePocketJsRoot", () => {
  test("POCKETJS_ROOT wins and must hold the platform path", async () => {
    const checkout = join(dir, "pocketjs");
    mkdirSync(join(checkout, "platforms/sifli"), { recursive: true });
    writeFileSync(join(checkout, "platforms/sifli/SConscript"), "");
    const env = { POCKETJS_ROOT: checkout };
    expect(await resolvePocketJsRoot({ platform: "sifli", env, projectDir: dir })).toBe(checkout);
    await expect(resolvePocketJsRoot({ platform: "aic", env, projectDir: dir })).rejects.toThrow(
      `POCKETJS_ROOT=${checkout} has no platforms/aic/SConscript`,
    );
  });

  test("uses a framework checkout linked into node_modules or named by POCKETJS_FRAMEWORK_ROOT", async () => {
    const project = join(dir, "app");
    const linked = join(project, "node_modules/@pocketjs/framework");
    writePackage(linked, VERSION, 1);
    mkdirSync(join(linked, "platforms/esp-idf/pocket_runtime"), { recursive: true });
    const nested = join(project, "src/screens");
    mkdirSync(nested, { recursive: true });
    expect(await resolvePocketJsRoot({ platform: "esp-idf", env: {}, projectDir: nested })).toBe(linked);

    const other = join(dir, "other");
    mkdirSync(join(other, "platforms/esp-idf/pocket_runtime"), { recursive: true });
    expect(
      await resolvePocketJsRoot({ platform: "esp-idf", env: { POCKETJS_FRAMEWORK_ROOT: other }, projectDir: project }),
    ).toBe(other);
  });

  test("downloads, verifies and caches the source release of the installed framework version", async () => {
    const project = makeProject();
    const cache = join(dir, "cache");
    const sources = join(cache, "sources");
    mkdirSync(sources, { recursive: true });
    const abandoned = join(sources, `.pocketjs-${VERSION}-old`);
    const running = join(sources, `.pocketjs-${VERSION}-new`);
    mkdirSync(abandoned);
    mkdirSync(running);
    const twoDaysAgo = new Date(Date.now() - 2 * 24 * 60 * 60 * 1000);
    utimesSync(abandoned, twoDaysAgo, twoDaysAgo);

    const release = makeRelease();
    const lines: string[] = [];
    const options = {
      platform: "esp-idf" as const,
      projectDir: project,
      env: { POCKETJS_CACHE_DIR: cache },
      fetch: release.fetch,
      log: (line: string) => lines.push(line),
    };
    const root = await resolvePocketJsRoot(options);
    expect(root).toBe(join(sources, `pocketjs-${VERSION}`));
    expect(existsSync(join(root, "platforms/esp-idf/pocket_runtime/CMakeLists.txt"))).toBe(true);
    expect(JSON.parse(readFileSync(join(root, POCKETJS_SOURCE_MARKER), "utf8"))).toMatchObject({
      version: VERSION,
      file: `pocketjs-${VERSION}.tar.gz`,
      url: `${BASE}/pocketjs-${VERSION}.tar.gz`,
    });
    expect(release.requests).toEqual([`${BASE}/pocket-release.json`, `${BASE}/pocketjs-${VERSION}.tar.gz`]);
    expect(lines[0]).toStartWith(`PocketJS ${VERSION}: downloading pocketjs-${VERSION}.tar.gz`);
    expect(readdirSync(sources).sort()).toEqual([`.pocketjs-${VERSION}-new`, `pocketjs-${VERSION}`]);

    expect(await resolvePocketJsRoot(options)).toBe(root);
    expect(release.requests).toHaveLength(2);
  });

  test("caches under $XDG_CACHE_HOME/pocketjs, else ~/.cache/pocketjs", async () => {
    const project = makeProject();
    const home = join(dir, "home");
    const xdg = join(dir, "xdg");
    const release = makeRelease();
    const resolveWith = (env: Record<string, string>) =>
      resolvePocketJsRoot({ platform: "esp-idf", projectDir: project, env, fetch: release.fetch, log: () => {} });
    expect(await resolveWith({ HOME: home })).toBe(join(home, ".cache/pocketjs/sources", `pocketjs-${VERSION}`));
    expect(await resolveWith({ HOME: home, XDG_CACHE_HOME: xdg })).toBe(
      join(xdg, "pocketjs/sources", `pocketjs-${VERSION}`),
    );
  });

  test("POCKETJS_RELEASE_BASE_URL replaces the GitHub download URL", async () => {
    const project = makeProject();
    const release = makeRelease();
    const mirror = "https://mirror.example/pocketjs/";
    const requests: string[] = [];
    const fetch = (url: string) => {
      requests.push(url);
      return release.fetch(url.replace("https://mirror.example/pocketjs", DEFAULT_POCKETJS_RELEASE_BASE_URL));
    };
    await resolvePocketJsRoot({
      platform: "esp-idf",
      projectDir: project,
      env: { POCKETJS_CACHE_DIR: join(dir, "cache"), POCKETJS_RELEASE_BASE_URL: mirror },
      fetch,
      log: () => {},
    });
    expect(requests[0]).toBe(`https://mirror.example/pocketjs/v${VERSION}/pocket-release.json`);
  });

  test("rejects an archive whose sha256 does not match and leaves no cache entry", async () => {
    const project = makeProject();
    const cache = join(dir, "cache");
    const release = makeRelease({ sha256: "0".repeat(64) });
    await expect(
      resolvePocketJsRoot({
        platform: "esp-idf",
        projectDir: project,
        env: { POCKETJS_CACHE_DIR: cache },
        fetch: release.fetch,
        log: () => {},
      }),
    ).rejects.toThrow(`expected`);
    expect(readdirSync(join(cache, "sources"))).toEqual([]);
  });

  test("rejects a manifest for another version", async () => {
    const project = makeProject();
    const release = makeRelease({ manifestVersion: "9.8.6" });
    await expect(
      resolvePocketJsRoot({
        platform: "esp-idf",
        projectDir: project,
        env: { POCKETJS_CACHE_DIR: join(dir, "cache") },
        fetch: release.fetch,
        log: () => {},
      }),
    ).rejects.toThrow(`is not the pocket-release/1 manifest of PocketJS ${VERSION}`);
  });

  test("reports a platform the release does not contain", async () => {
    const project = makeProject();
    const release = makeRelease();
    await expect(
      resolvePocketJsRoot({
        platform: "aic",
        projectDir: project,
        env: { POCKETJS_CACHE_DIR: join(dir, "cache") },
        fetch: release.fetch,
        log: () => {},
      }),
    ).rejects.toThrow(`PocketJS ${VERSION} has no platforms/aic/SConscript`);
  });

  test("names POCKETJS_ROOT and @pocketjs/framework when neither is present", async () => {
    await expect(resolvePocketJsRoot({ platform: "esp-idf", env: {}, projectDir: dir })).rejects.toThrow(
      "install @pocketjs/framework in the project",
    );
  });
});

describe("Bare-mode autolink POCKETJS_ROOT", () => {
  test("is written for ESP-IDF, SiFli and ArtInChip only when given", () => {
    const root = "/opt/pocketjs-9.8.7";
    const cmake = generateAutolinkArtifacts([], "esp-idf", { pocketjsRoot: root }).get("autolink.cmake")!;
    expect(cmake).toContain(
      `if(NOT DEFINED POCKETJS_ROOT AND NOT DEFINED ENV{POCKETJS_ROOT})\n    set(POCKETJS_ROOT "${root}")\nendif()`,
    );
    for (const platform of ["sifli", "aic"] as const) {
      const py = generateAutolinkArtifacts([], platform, { pocketjsRoot: root }).get("autolink_scons.py")!;
      expect(py).toContain(`os.environ.setdefault("POCKETJS_ROOT", "${root}")\nPOCKETJS_ROOT = os.environ["POCKETJS_ROOT"]`);
      expect(generateAutolinkArtifacts([], platform).get("autolink_scons.py")).not.toContain("POCKETJS_ROOT");
    }
    expect(generateAutolinkArtifacts([], "esp-idf").get("autolink.cmake")).not.toContain("POCKETJS_ROOT");
  });
});

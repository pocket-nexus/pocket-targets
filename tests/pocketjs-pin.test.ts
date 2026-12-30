import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { join } from "node:path";

const root = join(import.meta.dir, "..");
const read = (path: string) => readFileSync(join(root, path), "utf8");

// The install command in the documentation names the PocketJS commit CI tests
// with. When devDependencies move to a release, the command goes as well.
test("the documentation names the PocketJS commit of devDependencies", () => {
  const spec = JSON.parse(read("package.json")).devDependencies["@pocketjs/framework"] as string;
  const pinned = spec.startsWith("github:") ? [spec] : [];
  if (pinned.length) expect(spec).toMatch(/^github:pocket-nexus\/pocketjs#[0-9a-f]{40}$/);
  for (const file of ["README.md", "README.zh-CN.md", "AGENTS.md"]) {
    const named = read(file).match(/github:pocket-nexus\/pocketjs#[0-9a-f]+/g) ?? [];
    expect([...new Set(named)]).toEqual(pinned);
  }
});

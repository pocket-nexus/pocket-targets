import { afterEach, describe, expect, test } from "bun:test";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { encodePartitionSlot, fnv1a64, POCKET_APP_SLOT_HEADER_SIZE } from "../kit/esp32/partition-slot.ts";

const root = resolve(import.meta.dir, "..");
const firmwareMain = join(root, "targets/m5stack-tab5/firmware/main");
const temporary: string[] = [];
afterEach(() => {
  for (const dir of temporary.splice(0)) rmSync(dir, { recursive: true, force: true });
});

describe("Tab5 C pocket_app_slot parser parity with TypeScript encoder", () => {
  test.skipIf(!Bun.which("cc"))("host C11 pocket_app_slot.c validates TS-encoded slots and rejects faults", () => {
    const dir = mkdtempSync(join(tmpdir(), "pocket-targets-cslot-"));
    temporary.push(dir);

    const bundle = new Uint8Array(256);
    bundle.set(new TextEncoder().encode("PKBD"), 0);
    for (let i = 4; i < bundle.length; i++) bundle[i] = (i * 73 + 11) & 0xff;
    const slot = encodePartitionSlot(bundle, 4096);
    const paddedPartition = new Uint8Array(4096).fill(0xff);
    paddedPartition.set(slot, 0);
    const slotPath = join(dir, "partition.bin");
    writeFileSync(slotPath, paddedPartition);

    const harness = join(dir, "harness.c");
    writeFileSync(
      harness,
      `
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pocket_app_slot.h"

int main(int argc, char **argv) {
  assert(argc == 2);
  FILE *f = fopen(argv[1], "rb");
  assert(f != NULL);
  uint8_t buf[4096];
  size_t n = fread(buf, 1, sizeof buf, f);
  fclose(f);
  assert(n == sizeof buf);

  /* 1. Valid TS-encoded slot inside a 0xFF-padded 4KB flash partition. */
  pocket_app_slot_t parsed;
  assert(pocket_app_slot_parse(buf, sizeof buf, &parsed) == POCKET_APP_SLOT_OK);
  assert(parsed.bundle == buf + ${POCKET_APP_SLOT_HEADER_SIZE}U);
  assert(parsed.bundle_size == ${bundle.length}U);
  assert(parsed.bundle_fnv64 == ${fnv1a64(bundle).toString()}ULL);
  assert(memcmp(parsed.bundle, "PKBD", 4) == 0);

  /* 2. Erased flash partition returns POCKET_APP_SLOT_EMPTY. */
  uint8_t empty[256];
  memset(empty, 0xFF, sizeof empty);
  assert(pocket_app_slot_parse(empty, sizeof empty, &parsed) == POCKET_APP_SLOT_EMPTY);

  /* 3. Tampered bundle byte fails hash check. */
  uint8_t bad_hash[4096];
  memcpy(bad_hash, buf, sizeof buf);
  bad_hash[${POCKET_APP_SLOT_HEADER_SIZE}U + 17] ^= 0x80U;
  assert(pocket_app_slot_parse(bad_hash, sizeof bad_hash, &parsed) == POCKET_APP_SLOT_BAD_HASH);

  /* 4. Bad magic and bad version fail explicitly. */
  uint8_t bad_magic[4096];
  memcpy(bad_magic, buf, sizeof buf);
  bad_magic[0] = 'X';
  assert(pocket_app_slot_parse(bad_magic, sizeof bad_magic, &parsed) == POCKET_APP_SLOT_BAD_MAGIC);

  uint8_t bad_ver[4096];
  memcpy(bad_ver, buf, sizeof buf);
  bad_ver[4] = 2;
  assert(pocket_app_slot_parse(bad_ver, sizeof bad_ver, &parsed) == POCKET_APP_SLOT_BAD_VERSION);

  /* 5. Truncated partition fails bounds check. */
  assert(pocket_app_slot_parse(buf, 100, &parsed) == POCKET_APP_SLOT_BAD_SIZE);
  assert(pocket_app_slot_parse(buf, 32, &parsed) == POCKET_APP_SLOT_TRUNCATED);

  printf("c-slot-ok\\n");
  return 0;
}
`,
    );

    const binary = join(dir, "harness");
    const cc = Bun.spawnSync({
      cmd: [
        "cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
        "-I", firmwareMain,
        join(firmwareMain, "pocket_app_slot.c"),
        harness,
        "-o", binary,
      ],
      stdout: "pipe",
      stderr: "pipe",
    });
    expect(cc.success, cc.stderr.toString()).toBe(true);

    const run = Bun.spawnSync({ cmd: [binary, slotPath], stdout: "pipe", stderr: "pipe" });
    expect(run.success, run.stderr.toString()).toBe(true);
    expect(run.stdout.toString().trim()).toBe("c-slot-ok");
  });
});

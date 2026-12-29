import { expect, test } from "bun:test";
import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { driverFieldName } from "../core/driver.ts";
import { BusOp, BusStatus, encodeI2c, pumpBus } from "../drivers/bus.ts";
import { glyph, useUnit, type UnitDriver } from "../drivers/unit.ts";
import * as all from "../drivers/m5stack/index.ts";

const dir = join(import.meta.dir, "../drivers/m5stack");
const files = readdirSync(dir).filter((f) => f !== "index.ts");

test("every unit file stands alone and exports its driver by name and as default", async () => {
  expect(files).toHaveLength(26);
  expect(Object.keys(all)).toHaveLength(26);
  for (const file of files) {
    const imports = [...readFileSync(join(dir, file), "utf8").matchAll(/from "([^"]+)"/g)].map((m) => m[1]);
    expect(imports).toEqual(["@pocketjs/targets/drivers/unit"]);
    const module = (await import(join(dir, file))) as Record<string, UnitDriver>;
    const names = Object.keys(module).filter((k) => k !== "default");
    expect(names).toHaveLength(1);
    expect(module[names[0]!]).toBe(module.default!);
    expect(module.default!).toBe((all as unknown as Record<string, UnitDriver>)[names[0]!]!);
    expect(module.default!.interface.id).toBe(`m5stack.${names[0]}`);
    for (const member of Object.keys(module.default!.interface.state)) expect(driverFieldName(names[0]!, member).length).toBeLessThanOrEqual(31);
  }
});

test("a letter that is missing looks like a question mark", () => {
  expect(glyph("H")).toEqual([0x7f, 8, 8, 8, 0x7f]);
  expect(glyph("漢")).toEqual(glyph("?"));
  expect(glyph("°")).not.toEqual(glyph("?"));
});

test("PaHub: every transaction of a child comes right after the choice of its socket", async () => {
  const sent: { op: number; data: number[] }[] = [], done: { id: number; status: number; data: Uint8Array }[] = [];
  let now = 0;
  globalThis.pocketBus = {
    ports: "[]", now: () => now,
    submit(port, op, payload) { if (port !== "H") return BusStatus.unsupported; sent.push({ op, data: [...payload] }); done.push({ id: sent.length, status: 0, data: new Uint8Array() }); return sent.length; },
    take: () => done.shift(),
  };
  const hub = useUnit(all.pahub, { port: "H", name: "orderHub", address: 0x71 });
  const probe = Uint8Array.of(0x29, 20, 0), script = encodeI2c(0x40, [{ op: "receive", length: 1 }]);
  const jobs = [hub.channel(0).transact(BusOp.probe, probe), hub.channel(5).transact(BusOp.i2c, script), hub.channel(0).transact(BusOp.probe, probe)];
  const refused = hub.channel(1).transact(BusOp.adc, Uint8Array.of(1)).then(() => "ok", (e: Error) => e.message);
  for (let i = 0; i < 4; i++) { now += 16; pumpBus(); await Promise.resolve(); }
  await Promise.all(jobs);
  expect(await refused).toMatch(/cannot do that/);
  const choice = (bit: number) => [0x71, 1, 1, 100, 0, 2, bit, 0, 0];
  const own = sent.findIndex((s) => s.data[0] === 0x71 && s.data[6] === 1);
  expect(sent.slice(own, own + 6).map((s) => s.data)).toEqual([choice(1), [...probe], choice(32), [...script], choice(1), [...probe]]);
  globalThis.pocketBus = undefined;
});

import { describe, expect, test } from "bun:test";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { generateAutolinkArtifacts, resolveModules, type PocketNativeModule } from "../core/index.ts";
import { BusOp, BusStatus } from "../drivers/bus.ts";
import { espIdfBus } from "../kits/esp-idf/bus.ts";
import { m5stackAtomS3R, m5stackAtomS3RBus } from "../targets/m5stack-atoms3r/index.ts";
import { m5stackCoreS3, m5stackCoreS3Bus, m5stackCoreS3SEBus } from "../targets/m5stack-cores3/index.ts";
import { m5stackStickS3, m5stackStickS3Bus } from "../targets/m5stack-sticks3/index.ts";
import { m5stackStopwatch, m5stackStopwatchBus } from "../targets/m5stack-stopwatch/index.ts";
import { m5stackTab5, m5stackTab5Bus } from "../targets/m5stack-tab5/index.ts";

const root = resolve(import.meta.dir, ".."), component = join(root, "kits/esp-idf/components/pocket_bus");
const ports = (bus: PocketNativeModule) => bus.espIdf!.sdkconfig!.find((l) => l.startsWith("CONFIG_POCKET_BUS_PORTS="));

describe("espIdfBus", () => {
  test("writes the ports and the I2C clock", () => {
    const bus = espIdfBus({ ports: { A: [2, 1], B: [9, 8] }, i2cHz: 400_000 });
    expect(bus.espIdf!.sdkconfig).toEqual(['CONFIG_POCKET_BUS_PORTS="A:2,1;B:9,8"', "CONFIG_POCKET_BUS_I2C_HZ=400000"]);
  });

  test("refuses what the component cannot do", () => {
    expect(() => espIdfBus({ ports: {} })).toThrow("1 to 8 ports");
    expect(() => espIdfBus({ ports: { 'A"': [2, 1] } })).toThrow("a port's name");
    expect(() => espIdfBus({ ports: { LONGNAME: [2, 1] } })).toThrow("a port's name");
    expect(() => espIdfBus({ ports: { A: [2, 99] } })).toThrow("no GPIO 99");
    expect(() => espIdfBus({ ports: { A: [2, 1], B: [1, 3] } })).toThrow("GPIO 1 is on two wires");
    expect(() => espIdfBus({ ports: { A: [2, 1] }, i2cHz: 1_000_000 })).toThrow("i2cHz");
  });

  test("operations and statuses are those of drivers/bus.ts", () => {
    const header = readFileSync(join(component, "src/wires.h"), "utf8");
    const names = { i2c: "I2C", probe: "PROBE", mode: "MODE", read: "READ", write: "WRITE", adc: "ADC", pwm: "PWM", pixels: "PIXELS", tone: "TONE" };
    for (const [name, op] of Object.entries(BusOp)) expect(header).toContain(`BUS_OP_${names[name as keyof typeof names]} = ${op},`);
    for (const [name, status] of Object.entries(BusStatus)) expect(header).toContain(`BUS_${name.toUpperCase()} = ${status},`);
  });
});

describe("the ports of the boards", () => {
  test.each([
    ["Tab5", m5stackTab5, m5stackTab5Bus, "A:53,54", undefined],
    ["StopWatch", m5stackStopwatch, m5stackStopwatchBus, "A:10,11", "m5_stopwatch_port_power_init"],
    ["StickS3", m5stackStickS3, m5stackStickS3Bus, "A:9,10", "m5_sticks3_port_power_init"],
    ["CoreS3", m5stackCoreS3, m5stackCoreS3Bus, "A:2,1;B:9,8;C:17,18", "m5_cores3_ports_power_init"],
    ["CoreS3 SE", m5stackCoreS3, m5stackCoreS3SEBus, "A:2,1", "m5_cores3_ports_power_init"],
    ["AtomS3R", m5stackAtomS3R, m5stackAtomS3RBus, "A:2,1", undefined],
  ] as const)("%s", (_, target, bus, pins, power) => {
    expect(ports(bus)).toBe(`CONFIG_POCKET_BUS_PORTS="${pins}"`);
    const { modules } = target.compose({ modules: [bus] });
    expect(modules.map((m) => m.id)).toContain("pocket-bus");
    const code = generateAutolinkArtifacts(resolveModules(modules), "esp-idf").get("pocket_modules_gen.c")!;
    expect(code).toContain("pocket_bus_on_guest_ready");
    // The 5 V come on before the bus starts.
    if (power) expect(code.indexOf(`${power}()`)).toBeGreaterThan(0);
    if (power) expect(code.indexOf(`${power}()`)).toBeLessThan(code.indexOf("pocket_bus_init()"));
  });
});

const cc = Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");
test.skipIf(!cc)("the port list is read as espIdfBus writes it, and scripts are checked before they run", () => {
  const dir = mkdtempSync(join(tmpdir(), "pocket-bus-"));
  try {
    const bin = join(dir, "wires");
    const build = Bun.spawnSync([cc!, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", join(root, "tests/esp-idf-bus"), "-I", join(component, "src"), join(root, "tests/esp-idf-bus/wires.test.c"), "-o", bin], { stderr: "pipe" });
    expect(build.success, build.stderr.toString()).toBe(true);
    const run = Bun.spawnSync([bin], { stdout: "pipe", stderr: "pipe" });
    expect(run.success, run.stderr.toString()).toBe(true);
    expect(JSON.parse(run.stdout.toString())).toEqual([
      { name: "A", yellow: ["i2c", "gpio", "adc", "pwm", "pixels"], white: ["i2c", "gpio", "adc", "pwm", "pixels"] },
      { name: "B", yellow: ["gpio"], white: ["gpio", "pwm", "pixels"] },
    ]);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

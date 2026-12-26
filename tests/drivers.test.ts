import { describe, expect, test } from "bun:test";
import { mkdtempSync, readFileSync, rmSync, writeFileSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import {
  collectBridgeSchema,
  collectCapabilities,
  collectDrivers,
  defineDriverInterface,
  defineNativeModule,
  generateAutolinkArtifacts,
  provideDriver,
  resolveModules,
} from "../core/index.ts";
import { std } from "../drivers/index.ts";
import { DriverHub } from "../drivers/hub.ts";
import { stageEspIdfProject } from "../kits/esp-idf/adapter.ts";
import { m5stackStopwatch } from "../targets/m5stack-stopwatch/index.ts";

const speaker = defineDriverInterface({
  id: "speaker",
  version: 2,
  state: { volume: "i32", label: "string", spectrum: "f32[]", muted: "bool" },
  events: { clipped: "void", peak: "f64" },
  methods: {
    play: ["hz:i32", "ms:u32", "gain:f32", "loud:bool"],
    say: ["rate:i32", "text:string"],
    stop: [],
  },
});

describe("driver interfaces", () => {
  test("validates names, kinds and argument order", () => {
    expect(() => defineDriverInterface({ id: "Bad", version: 1 })).toThrow(/driver interface id/);
    expect(() => defineDriverInterface({ id: "x", version: 0 })).toThrow(/positive integer/);
    expect(() =>
      defineDriverInterface({ id: "x", version: 1, state: { level: "i32" }, methods: { level: [] } }),
    ).toThrow(/declared twice/);
    expect(() => defineDriverInterface({ id: "x", version: 1, state: { on: "bool" } })).toThrow(/reserved/);
    expect(() =>
      defineDriverInterface({ id: "x", version: 1, methods: { m: ["a:string", "b:i32"] } }),
    ).toThrow(/string argument must be the last/);
    expect(() =>
      defineDriverInterface({ id: "x", version: 1, methods: { m: ["a:int" as never] } }),
    ).toThrow(/<name>:<kind>/);
    expect(() =>
      defineDriverInterface({ id: "x", version: 1, state: { s: "u64" as never } }),
    ).toThrow(/unknown kind/);
  });

  test("namespaced ids: capability keeps the namespace, the instance takes the last segment", () => {
    const mic = defineDriverInterface({
      id: "sugarat.mic",
      version: 1,
      state: { db: "f32" },
      methods: { start: ["rateHz:i32"] },
    });
    for (const bad of ["Sugarat.mic", "sugarat.", ".mic", "sugarat..mic", "sugarat.Mic", "sugarat_mic", "sugarat.mic-2"]) {
      expect(() => defineDriverInterface({ id: bad, version: 1 })).toThrow(/driver interface id/);
    }
    expect(provideDriver(mic).name).toBe("mic");
    expect(provideDriver(mic, { name: "frontMic" }).name).toBe("frontMic");
    const mod = defineNativeModule({ id: "sugarat-audio", root: "/s", drivers: [provideDriver(mic)] });
    expect(collectCapabilities([mod])).toEqual(["driver.sugarat.mic"]);
    expect(collectBridgeSchema([mod]).fieldTypes).toMatchObject({ mic_db: "f32" });
    const header = generateAutolinkArtifacts([mod], "esp-idf").get("pocket_drivers/include/pocket_drivers_gen.h")!;
    expect(header).toContain('/* mic: interface "sugarat.mic" v1, provided by module "sugarat-audio" */');
    expect(header).toContain("void pocket_drv_mic_start(int32_t rateHz);");
    // Two vendors' interfaces may share a last segment; their instances then need explicit names.
    const otherMic = defineDriverInterface({ id: "acme.mic", version: 1, state: { db: "f32" } });
    expect(() =>
      defineNativeModule({ id: "both", root: "/b", drivers: [provideDriver(mic), provideDriver(otherMic)] }),
    ).toThrow(/provided by both/);
    const both = defineNativeModule({
      id: "both",
      root: "/b",
      drivers: [provideDriver(mic), provideDriver(otherMic, { name: "acmeMic" })],
    });
    expect(collectCapabilities([both])).toEqual(["driver.sugarat.mic", "driver.acme.mic"]);
  });

  test("bindings keep bridge names within 31 bytes", () => {
    expect(provideDriver(std.battery).name).toBe("battery");
    expect(provideDriver(std.button, { name: "keyA" }).name).toBe("keyA");
    expect(() => provideDriver(std.battery, { name: "aVeryLongBatteryInstanceName" })).toThrow(/exceeds 31 bytes/);
    expect(() => provideDriver(std.battery, { name: "bad_name" })).toThrow(/instance name/);
  });

  test("an instance name has one provider", () => {
    const a = defineNativeModule({ id: "a", root: "/a", drivers: [provideDriver(std.battery)] });
    const b = defineNativeModule({ id: "b", root: "/b", drivers: [provideDriver(std.battery)] });
    expect(() => collectDrivers(resolveModules([a, b]))).toThrow(/provided by both "a" and "b"/);
    expect(() =>
      defineNativeModule({ id: "c", root: "/c", drivers: [provideDriver(std.tone), provideDriver(std.haptics, { name: "tone" })] }),
    ).toThrow(/provided by both/);
  });

  test("drivers add typed bridge fields, AOT event bindings and capabilities", () => {
    const mod = defineNativeModule({
      id: "board-drivers",
      root: "/board",
      drivers: [provideDriver(std.battery), provideDriver(std.button, { name: "keyA" })],
    });
    const schema = collectBridgeSchema([mod]);
    expect(schema.fieldTypes).toMatchObject({
      pocket_drivers: "string",
      battery_level: "i32",
      battery_charging: "bool",
      keyA_pressed: "bool",
    });
    expect(schema.events).toEqual([
      { event: "battery_low", field: "battery_low", op: "set" },
      { event: "keyA_click", field: "keyA_click", op: "increment" },
      { event: "keyA_longPress", field: "keyA_longPress", op: "increment" },
    ]);
    expect(collectCapabilities([mod])).toEqual(["driver.battery", "driver.button"]);
  });
});

describe("driver C glue", () => {
  const provider = defineNativeModule({
    id: "speaker-provider",
    root: "/speaker",
    drivers: [provideDriver(speaker), provideDriver(std.backlight)],
    hooks: { headers: ["legacy.h"], onRequest: "legacy_on_request" },
  });

  test("ESP-IDF autolink emits a header-only pocket_drivers component", () => {
    const files = generateAutolinkArtifacts([provider], "esp-idf");
    expect(files.get("pocket_drivers/CMakeLists.txt")).toContain('idf_component_register(INCLUDE_DIRS "include" REQUIRES pocket_app)');
    const header = files.get("pocket_drivers/include/pocket_drivers_gen.h")!;
    expect(header).toContain('#include "pocket_app/bridge.h"');
    expect(header).toContain('#define POCKET_DRIVERS_REGISTRY "speaker@2 backlight@1"');
    expect(header).toContain("void pocket_drv_speaker_play(int32_t hz, uint32_t ms, float gain, bool loud);");
    expect(header).toContain("void pocket_drv_speaker_say(int32_t rate, const char *text, size_t text_length);");
    expect(header).toContain("void pocket_drv_speaker_stop(void);");
    expect(files.get("autolink.cmake")).toContain('"${CMAKE_CURRENT_LIST_DIR}/pocket_drivers"');
    expect(files.get("autolink.cmake")).toContain('"pocket_drivers"');
    const source = files.get("pocket_modules_gen.c")!;
    expect(source).toContain('#include "pocket_drivers_gen.h"');
    expect(source.indexOf("if (pocket_drivers_dispatch(request)) return;")).toBeLessThan(
      source.indexOf("legacy_on_request(context, request);"),
    );
  });

  test("Kindle emits the header beside the dispatcher; bridge-less platforms refuse drivers", () => {
    const files = generateAutolinkArtifacts([provider], "kindle");
    expect(files.get("pocket_drivers_gen.h")).toContain('#include "pocket_kindle/bridge.h"');
    expect(() => generateAutolinkArtifacts([provider], "sifli")).toThrow(/device bridge/);
  });

  test("modules without drivers generate the same files as before", () => {
    const plain = defineNativeModule({ id: "plain", root: "/plain", hooks: { headers: ["p.h"], init: "p_init" } });
    const files = generateAutolinkArtifacts([plain], "esp-idf");
    expect([...files.keys()].some((k) => k.startsWith("pocket_drivers"))).toBe(false);
    expect(files.get("pocket_modules_gen.c")).not.toContain("pocket_drivers");
  });

  test("ESP-IDF staging writes the pocket_drivers component", () => {
    const outdir = mkdtempSync(join(tmpdir(), "pocket-drivers-stage-"));
    try {
      const sw = m5stackStopwatch as unknown as { modules: readonly unknown[] };
      stageEspIdfProject({
        spec: {
          id: "test",
          title: "test",
          chip: "esp32s3",
          root: import.meta.dir,
          defaultMode: "js",
          baseModules: [],
          partitions: "p.csv",
          mainEntry: join(import.meta.dir, "drivers.test.ts"),
        },
        mode: "js",
        modules: [...(sw.modules as never[]), provider],
        extraSdkconfig: [],
        partitionsPath: join(import.meta.dir, "../targets/m5stack-stopwatch/partitions.csv"),
        outdir,
        appName: "app",
        pocketjsRoot: "/pocketjs",
        profileDir: outdir,
      });
      expect(existsSync(join(outdir, "idf-project/pocket_drivers/include/pocket_drivers_gen.h"))).toBe(true);
      expect(readFileSync(join(outdir, "idf-project/main/pocket_modules_gen.c"), "utf8")).toContain("pocket_drivers_dispatch");
    } finally {
      rmSync(outdir, { recursive: true, force: true });
    }
  });

  test("generated glue compiles with -Wall -Wextra -Werror and dispatches typed calls", () => {
    const cc = Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");
    if (!cc) return;
    const dir = mkdtempSync(join(tmpdir(), "pocket-drivers-c-"));
    try {
      const files = generateAutolinkArtifacts([provider], "kindle");
      for (const name of ["pocket_modules_gen.h", "pocket_modules_gen.c", "pocket_drivers_gen.h"]) {
        writeFileSync(join(dir, name), files.get(name)!);
      }
      // A stand-in for the platform bridge: the same declarations as
      // pocket_kindle/bridge.h, with a parser equivalent to bridge.c.
      const kindleHeader = readFileSync(
        join(import.meta.dir, "../kits/kindle/runtime/include/pocket_kindle/bridge.h"),
        "utf8",
      );
      Bun.spawnSync(["mkdir", "-p", join(dir, "pocket_kindle")]);
      writeFileSync(join(dir, "pocket_kindle/bridge.h"), kindleHeader);
      writeFileSync(join(dir, "legacy.h"), "#pragma once\nstruct pocket_app_request;\nvoid legacy_on_request(void *context, const struct pocket_app_request *request);\n");
      writeFileSync(
        join(dir, "test.c"),
        `#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pocket_drivers_gen.h"
#include "pocket_modules_gen.h"

int32_t pocket_bridge_set_number(const char *n, double v) { printf("num %s %g\\n", n, v); return 0; }
int32_t pocket_bridge_set_bool(const char *n, bool v) { printf("bool %s %d\\n", n, v); return 0; }
int32_t pocket_bridge_set_text(const char *n, const char *t) { printf("text %s [%s]\\n", n, t); return 0; }
int32_t pocket_bridge_set_array(const char *n, const float *v, size_t c) { printf("array %s %zu %g\\n", n, c, c ? v[0] : 0.0); return 0; }
int32_t pocket_bridge_post_event(const char *n, double v) { printf("event %s %g\\n", n, v); return 0; }

void legacy_on_request(void *context, const struct pocket_app_request *r) { (void)context; printf("legacy %.*s\\n", (int)r->name_length, r->name); }
void pocket_drv_speaker_play(int32_t hz, uint32_t ms, float gain, bool loud) { printf("play %d %u %.2f %d\\n", hz, ms, gain, loud); }
void pocket_drv_speaker_say(int32_t rate, const char *text, size_t n) { printf("say %d [%.*s]\\n", rate, (int)n, text); }
void pocket_drv_speaker_stop(void) { printf("stop\\n"); }
void pocket_drv_backlight_setLevel(int32_t level, bool persist) { printf("backlight %d %d\\n", level, persist); }

static void request(const char *text) {
  pocket_app_request r = {.struct_size = sizeof r, .text = text, .text_length = strlen(text)};
  const char *at = text;
  r.name = at;
  while (*at && *at != ' ') at++;
  r.name_length = (size_t)(at - text);
  while (*at && r.argc < POCKET_APP_REQUEST_ARGS_MAX) {
    while (*at == ' ') at++;
    const char *start = at;
    while (*at && *at != ' ') at++;
    if (at == start) break;
    char word[32] = {0};
    memcpy(word, start, (size_t)(at - start) < 31 ? (size_t)(at - start) : 31);
    char *end = NULL;
    double v = strtod(word, &end);
    if (end && *end == 0) r.args[r.argc++] = v;
  }
  pocket_modules_on_request(NULL, &r);
}

int main(void) {
  pocket_modules_init();
  pocket_drv_speaker_set_volume(70);
  pocket_drv_speaker_set_muted(true);
  pocket_drv_speaker_set_label("hi");
  const float bands[2] = {0.5f, 1.0f};
  pocket_drv_speaker_set_spectrum(bands, 2);
  pocket_drv_speaker_emit_clipped();
  pocket_drv_speaker_emit_peak(3.5);
  request("speaker.play 440 250 0.5 1");
  request("speaker.say 3 hello  world 42");
  request("speaker.stop");
  request("speaker.play 440");
  request("backlight.setLevel 80 0");
  request("tone 60 0.5");
  return 0;
}
`,
      );
      const bin = join(dir, "test");
      const compile = Bun.spawnSync(
        [cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", dir, join(dir, "pocket_modules_gen.c"), join(dir, "test.c"), "-o", bin],
        { stderr: "pipe" },
      );
      expect(compile.success, compile.stderr.toString()).toBe(true);
      const run = Bun.spawnSync([bin], { stdout: "pipe" });
      expect(run.stdout.toString().trim().split("\n")).toEqual([
        "text pocket_drivers [speaker@2 backlight@1]",
        "num speaker_volume 70",
        "bool speaker_muted 1",
        "text speaker_label [hi]",
        "array speaker_spectrum 2 0.5",
        "event speaker_clipped 0",
        "event speaker_peak 3.5",
        "play 440 250 0.50 1",
        "say 3 [hello  world 42]",
        "stop",
        // too few arguments: consumed, not forwarded, no call
        "backlight 80 0",
        "legacy tone",
      ]);
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });
});

describe("driver hub (guest runtime)", () => {
  test("routes native state, events and requests once the registry lists the instance", () => {
    const hub = new DriverHub();
    const battery = hub.client(std.battery);
    const backlight = hub.client(std.backlight);
    expect(battery.available()).toBe(false);
    expect(backlight.setLevel(50, false)).toBe(false); // no provider yet

    expect(hub.text("pocket_drivers", "battery@1 backlight@1")).toBe(true);
    expect(battery.provider()).toBe("native");
    expect(hub.number("battery_level", 87.9)).toBe(true);
    expect(hub.number("battery_charging", 1)).toBe(true);
    expect(battery.level()).toBe(87);
    expect(battery.charging()).toBe(true);

    const lows: number[] = [];
    const off = battery.on("low", (v) => lows.push(v));
    expect(hub.event("battery_low", 9)).toBe(true);
    off();
    hub.event("battery_low", 5);
    expect(lows).toEqual([9]);

    expect(backlight.setLevel(80.6, true)).toBe(true);
    expect(hub.takeRequests()).toEqual(["backlight.setLevel 80 1"]);
    expect(hub.takeRequests()).toEqual([]);

    // Names of no driver are left to the legacy device host.
    expect(hub.number("uptimeMs", 1)).toBe(false);
    expect(() => (backlight.setLevel as (...a: unknown[]) => boolean)(1)).toThrow(/expects 2 argument/);
  });

  test("keeps values of announced instances until the app asks for them", () => {
    const hub = new DriverHub();
    hub.text("pocket_drivers", "keyA@1");
    expect(hub.number("keyA_pressed", 1)).toBe(true);
    expect(hub.event("keyA_click", 0)).toBe(true); // no listener: dropped
    const key = hub.client(std.button, "keyA");
    expect(key.pressed()).toBe(true);
    const clicks: unknown[] = [];
    key.on("click", (v) => clicks.push(v));
    hub.event("keyA_click", 0);
    expect(clicks).toEqual([undefined]);
  });

  test("a native provider of another version does not serve the instance", () => {
    const hub = new DriverHub();
    const client = hub.client(speaker);
    hub.text("pocket_drivers", "speaker@1");
    expect(client.available()).toBe(false);
    hub.number("speaker_volume", 10);
    expect(client.volume()).toBe(0);
  });

  test("JS providers serve as fallback or override", () => {
    const hub = new DriverHub();
    const tone = hub.client(std.tone);
    const played: string[] = [];
    const remove = hub.provideJs(std.tone, (ctx) => ({
      play: (hz, ms) => { played.push(`${hz}/${ms}`); ctx.set("volume", 42); },
      stop: () => played.push("stop"),
      setVolume: (v) => ctx.set("volume", v),
    }));
    expect(tone.provider()).toBe("js");
    tone.play(440, 100);
    expect(played).toEqual(["440/100"]);
    expect(tone.volume()).toBe(42);
    expect(hub.takeRequests()).toEqual([]);

    // A native provider takes over from a fallback.
    hub.text("pocket_drivers", "tone@1");
    expect(tone.provider()).toBe("native");
    tone.stop();
    expect(played).toEqual(["440/100"]);
    expect(hub.takeRequests()).toEqual(["tone.stop"]);
    remove();

    hub.provideJs(std.tone, () => ({ play: () => played.push("js"), stop: () => {}, setVolume: () => {} }), {
      priority: "override",
    });
    expect(tone.provider()).toBe("js");
    tone.play(1, 1);
    expect(played.at(-1)).toBe("js");
    expect(() => hub.provideJs(std.tone, () => ({}) as never)).toThrow(/already has a JS provider/);
  });

  test("a JS provider must implement every method and an instance has one interface", () => {
    const hub = new DriverHub();
    expect(() => hub.provideJs(std.haptics, () => ({}) as never)).toThrow(/does not implement method "pulse"/);
    hub.client(std.battery, "main");
    expect(() => hub.client(std.backlight, "main")).toThrow(/is battery@1, not backlight@1/);
  });

  test("a namespaced interface defaults to its last segment and refuses a same-named instance of another id", () => {
    const hub = new DriverHub();
    const mic = defineDriverInterface({ id: "sugarat.mic", version: 1, state: { db: "f32" } });
    const client = hub.client(mic);
    expect(client.instance).toBe("mic");
    hub.text("pocket_drivers", "mic@1");
    hub.number("mic_db", -12.5);
    expect(client.db()).toBe(-12.5);
    const acme = defineDriverInterface({ id: "acme.mic", version: 1, state: { db: "f32" } });
    expect(() => hub.client(acme)).toThrow(/is sugarat\.mic@1, not acme\.mic@1/);
    expect(hub.client(acme, "acmeMic").instance).toBe("acmeMic");
  });

  test("string arguments go last, unquoted", () => {
    const hub = new DriverHub();
    const client = hub.client(speaker);
    hub.text("pocket_drivers", "speaker@2");
    client.say(2, "good morning");
    client.play(440, 250, 0.25, false);
    expect(hub.takeRequests()).toEqual(["speaker.say 2 good morning", "speaker.play 440 250 0.25 0"]);
  });
});

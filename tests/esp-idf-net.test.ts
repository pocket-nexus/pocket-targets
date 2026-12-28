import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { collectBridgeSchema, collectCapabilities, collectDrivers, generateAutolinkArtifacts } from "../core/index.ts";
import { DriverHub } from "../drivers/hub.ts";
import { InboxReader, parseInbox, seqAfter } from "../drivers/inbox.ts";
import { std } from "../drivers/index.ts";
import { stageEspIdfProject } from "../kits/esp-idf/adapter.ts";
import { espIdfPeer, espIdfWifi } from "../kits/esp-idf/net.ts";
import { sugaratRound, sugaratRoundDrivers } from "../targets/sugarat-esp32s3-round/index.ts";

const components = resolve(import.meta.dir, "../kits/esp-idf/components");
const url = "ws://10.0.0.2:8787/pad";
const cc = Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");

function compile(args: string[], bin: string): void {
  const run = Bun.spawnSync([cc!, "-std=gnu11", "-Wall", "-Wextra", "-Werror", ...args, "-o", bin], { stderr: "pipe" });
  expect(run.success, run.stderr.toString()).toBe(true);
}

describe("the peer inbox", () => {
  test("lengths are UTF-16 code units, malformed text is refused", () => {
    expect(parseInbox("41|5:hello0:5:a:b|c3:é😀4:12:x")).toEqual({ seq: 41, messages: ["hello", "", "a:b|c", "é😀", "12:x"] });
    for (const bad of ["", "|", "x|1:a", "3|5:abc", "3|a", "3|2a:xy"]) expect(parseInbox(bad)).toBeNull();
    expect(seqAfter(0, 0xffffffff)).toBe(true);
    expect(seqAfter(5, 6)).toBe(false);
  });

  test("each message is delivered once and the last is acknowledged", () => {
    const acks: number[] = [];
    const got: string[] = [];
    const reader = new InboxReader((seq) => acks.push(seq));
    reader.on((message) => got.push(message));
    reader.publish("");
    reader.publish("1|1:a1:b");
    reader.publish("1|1:a1:b1:c"); // published before the ack arrived: only "c" is new
    reader.publish("3|1:c");
    reader.publish("4|1:d");
    expect(got).toEqual(["a", "b", "c", "d"]);
    expect(acks).toEqual([2, 3, 4]);
  });

  test("messages wait until somebody listens", () => {
    const acks: number[] = [];
    const got: string[] = [];
    const reader = new InboxReader((seq) => acks.push(seq));
    reader.publish("1|1:a");
    reader.publish("1|1:a1:b");
    expect(acks).toEqual([]);
    const remove = reader.on((message) => got.push(message));
    reader.deliver();
    expect([got, acks]).toEqual([["a", "b"], [2]]);
    remove();
    reader.publish("3|1:c");
    expect(acks).toEqual([2]);
  });

  test("values reach the client through the hub, sends and acks go out as requests", () => {
    const hub = new DriverHub();
    hub.text("pocket_drivers", "wifi@1 peer@1");
    const peer = hub.client(std.peer);
    expect(peer.provider()).toBe("native");
    hub.text("peer_inbox", "7|2:hi");
    expect(peer.inbox()).toBe("7|2:hi");
    peer.send("first second");
    peer.ack(7);
    expect(hub.takeRequests()).toEqual(["peer.send first second", "peer.ack 7"]);
    const wifi = hub.client(std.wifi);
    wifi.setSsid("Home Net");
    wifi.connect(true, "pass word");
    expect(hub.takeRequests()).toEqual(["wifi.setSsid Home Net", "wifi.connect 1 pass word"]);
  });
});

test("usePeer outlives the component that called it first", () => {
  const run = Bun.spawnSync([process.execPath, "--conditions=browser", resolve(import.meta.dir, "peer-app.ts")], { stderr: "pipe" });
  expect(run.exitCode, run.stderr.toString()).toBe(0);
});

describe("espIdfWifi and espIdfPeer", () => {
  const wifi = espIdfWifi({ ssid: 'a "b" \\', password: "12345678" });
  const modules = sugaratRound.compose({ modules: [wifi, espIdfPeer({ url })] }).modules;

  test("add their instances and capabilities to a target", () => {
    const drivers = collectDrivers(modules).map((d) => `${d.binding.name}@${d.binding.interface.version}`);
    expect(drivers).toEqual(expect.arrayContaining(["wifi@1", "peer@1"]));
    expect(collectCapabilities(modules)).toEqual(expect.arrayContaining(["driver.wifi", "driver.peer"]));
    expect(collectBridgeSchema(modules).fieldTypes).toMatchObject({ wifi_status: "i32", wifi_ip: "string", peer_inbox: "string" });
  });

  test("the application has no way to name an address", () => {
    expect(Object.keys(std.peer.methods).sort()).toEqual(["ack", "send"]);
  });

  test("refuse values the firmware could not use", () => {
    for (const bad of ["10.0.0.2", "http://10.0.0.2/", "ws://user:secret@10.0.0.2/", "ws://10.0.0.2/#a"])
      expect(() => espIdfPeer({ url: bad })).toThrow(/espIdfPeer/);
    expect(() => espIdfWifi({ ssid: "é".repeat(17) })).toThrow(/32 bytes/);
    expect(() => espIdfWifi({ ssid: "a", password: "x".repeat(65) })).toThrow(/64 bytes/);
    expect(() => espIdfWifi({ password: "12345678" })).toThrow(/needs an ssid/);
    expect(() => espIdfWifi({ ssid: "a\nCONFIG_X=y" })).toThrow(/one line/);
  });

  test("staging adds the components, hooks and Kconfig lines", () => {
    const outdir = mkdtempSync(join(tmpdir(), "pocket-net-"));
    const root = resolve(import.meta.dir, "../targets/sugarat-esp32s3-round");
    try {
      stageEspIdfProject({
        spec: {
          id: "sugarat-esp32s3-round",
          title: "Sugarat",
          chip: "esp32s3",
          root,
          defaultMode: "js",
          baseModules: [sugaratRoundDrivers],
          partitions: "partitions.csv",
          sdkconfigDefaults: ["sdkconfig.defaults"],
          mainEntry: "host/main.c",
        },
        mode: "js",
        modules,
        extraSdkconfig: [],
        partitionsPath: join(root, "partitions.csv"),
        outdir,
        appName: "app",
        pocketjsRoot: "/pocketjs",
        profileDir: outdir,
      });
      const project = join(outdir, "idf-project");
      const sdkconfig = readFileSync(join(project, "sdkconfig.defaults"), "utf8").split("\n");
      expect(sdkconfig).toContain("CONFIG_POCKET_BRIDGE_TEXT_MAX=4096");
      expect(sdkconfig).toContain('CONFIG_POCKET_WIFI_SSID="a \\"b\\" \\\\"');
      expect(sdkconfig).toContain(`CONFIG_POCKET_PEER_URL="${url}"`);
      const gen = readFileSync(join(project, "main/pocket_modules_gen.c"), "utf8");
      for (const call of ["pocket_wifi_init();", "pocket_peer_init();", "pocket_peer_before_frame(context);"]) expect(gen).toContain(call);
      const autolink = readFileSync(join(project, "autolink.cmake"), "utf8");
      for (const component of ["pocket_wifi", "pocket_peer"]) expect(autolink).toContain(component);
    } finally {
      rmSync(outdir, { recursive: true, force: true });
    }
  });
});

describe.skipIf(!cc)("the native providers, built with the host's C compiler", () => {
  const dir = mkdtempSync(join(tmpdir(), "pocket-net-c-"));
  afterAll(() => rmSync(dir, { recursive: true, force: true }));

  test("inbox.c: UTF-16 lengths, validation, acks and publications that fit", () => {
    const src = join(components, "pocket_peer/src");
    compile(["-I", src, join(src, "inbox.c"), resolve(import.meta.dir, "esp-idf-inbox.c")], join(dir, "inbox"));
    const run = Bun.spawnSync([join(dir, "inbox")], { stdout: "pipe" });
    expect(run.exitCode, run.stdout.toString()).toBe(0);
  });

  // The scenarios assert inside tests/esp-idf-wifi.c, which simulates the
  // parts of ESP-IDF that wifi.c calls.
  describe("wifi.c on a simulated station", () => {
    const bin = join(dir, "wifi");
    beforeAll(() => {
      const fake = resolve(import.meta.dir, "esp-idf-wifi.c");
      mkdirSync(join(dir, "pocket_app"));
      const names = ["esp_event", "esp_log", "esp_netif", "esp_timer", "esp_wifi", "nvs", "nvs_flash", "sdkconfig", "pocket_app/bridge"];
      for (const name of names) writeFileSync(join(dir, `${name}.h`), `#include ${JSON.stringify(fake)}\n`);
      writeFileSync(
        join(dir, "pocket_drivers_gen.h"),
        generateAutolinkArtifacts([espIdfWifi()], "esp-idf").get("pocket_drivers/include/pocket_drivers_gen.h")!,
      );
      writeFileSync(join(dir, "main.c"), `#define FAKE_IDF_TEST\n#include ${JSON.stringify(fake)}\n`);
      compile(
        [
          "-I", dir, "-I", join(components, "pocket_wifi/include"),
          '-DFAKE_SSID="home"', '-DFAKE_PASSWORD="home-password"',
          join(components, "pocket_wifi/src/wifi.c"), join(dir, "main.c"),
        ],
        bin,
      );
    });

    test.each([
      ["configured", "joins the configured network at boot"],
      ["stored", "a stored network comes first; forget erases it and leaves"],
      ["backoff", "a lost link is tried again after 1 s doubling to 16 s"],
      ["replace", "another network replaces the joined one without a retry in between"],
      ["replace-joining", "and one that is being joined"],
      ["replace-silent", "also when the driver does not report the cancelled attempt"],
      ["wrong-password", "is status 3, and the next connect starts at once"],
      ["longest", "an SSID of 32 bytes and a key of 64 digits arrive whole"],
      ["disconnect", "stays disconnected until the next connect"],
    ])("%s: %s", (scenario) => {
      const run = Bun.spawnSync([bin, scenario], { stderr: "pipe" });
      expect(run.exitCode, run.stderr.toString()).toBe(0);
    });
  });
});

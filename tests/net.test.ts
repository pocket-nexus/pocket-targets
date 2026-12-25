import { describe, expect, test } from "bun:test";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { collectBridgeSchema, collectCapabilities, collectDrivers, generateAutolinkArtifacts } from "../core/index.ts";
import { InboxQueue, InboxReader, formatInbox, parseInbox, seqAfter } from "../drivers/inbox.ts";
import { DriverHub } from "../drivers/hub.ts";
import { std } from "../drivers/index.ts";
import { espIdfNet } from "../kits/esp-idf/net.ts";
import { stageEspIdfProject } from "../kits/esp-idf/adapter.ts";
import { sugaratRound, sugaratRoundDrivers } from "../targets/sugarat-esp32s3-round/index.ts";

const component = resolve(import.meta.dir, "../kits/esp-idf/components/pocket_net");

describe("websocket inbox text", () => {
  test("format and parse round-trip, lengths in UTF-16 code units", () => {
    const messages = ["hello", "", "a:b|c", "é😀", "12:x"];
    const text = formatInbox(41, messages);
    expect(text).toBe("41|5:hello0:5:a:b|c3:é😀4:12:x");
    expect(parseInbox(text)).toEqual({ seq: 41, messages });
    expect(formatInbox(1, [])).toBe("");
    for (const bad of ["", "|", "x|1:a", "3|5:abc", "3|a", "3|2a:xy"]) expect(parseInbox(bad)).toBeNull();
  });

  test("the reader delivers each message once and acks the last", () => {
    const reader = new InboxReader();
    expect(reader.read("")).toEqual({ messages: [], ack: undefined });
    expect(reader.read("1|1:a1:b")).toEqual({ messages: ["a", "b"], ack: 2 });
    // The provider republished before the ack arrived: only "c" is new.
    expect(reader.read("1|1:a1:b1:c")).toEqual({ messages: ["c"], ack: 3 });
    expect(reader.read("3|1:c")).toEqual({ messages: [], ack: undefined });
    expect(reader.read("4|1:d")).toEqual({ messages: ["d"], ack: 4 });
    expect(seqAfter(0, 0xffffffff)).toBe(true);
    expect(seqAfter(5, 6)).toBe(false);
  });

  test("a JS provider queue keeps messages until acked and refuses past capacity", () => {
    const queue = new InboxQueue(2);
    expect(queue.push("a")).toBe(true);
    expect(queue.push("b")).toBe(true);
    expect(queue.push("c")).toBe(false);
    expect(queue.publication()).toBe("1|1:a1:b");
    queue.ack(1);
    expect(queue.publication()).toBe("2|1:b");
    queue.ack(2);
    expect(queue.publication()).toBe("");
  });

  test("native values reach the client through the hub, acks go out as requests", () => {
    const hub = new DriverHub();
    hub.text("pocket_drivers", "wifi@1 websocket@1");
    const socket = hub.client(std.websocket);
    expect(socket.provider()).toBe("native");
    hub.text("websocket_inbox", "7|2:hi");
    expect(socket.inbox()).toBe("7|2:hi");
    socket.open("ws://10.0.0.2:8787/pad");
    socket.send("first second");
    socket.ack(7);
    expect(hub.takeRequests()).toEqual([
      "websocket.open ws://10.0.0.2:8787/pad",
      "websocket.send first second",
      "websocket.ack 7",
    ]);
    const wifi = hub.client(std.wifi);
    wifi.setSsid("Home Net");
    wifi.connect(true, "pass word");
    expect(hub.takeRequests()).toEqual(["wifi.setSsid Home Net", "wifi.connect 1 pass word"]);
  });
});

describe("espIdfNet module", () => {
  const modules = sugaratRound.compose({ modules: [espIdfNet] }).modules;

  test("adds the wifi and websocket instances and capabilities to a target", () => {
    const drivers = collectDrivers(modules).map((d) => `${d.binding.name}@${d.binding.interface.version}`);
    expect(drivers).toContain("wifi@1");
    expect(drivers).toContain("websocket@1");
    const capabilities = collectCapabilities(modules);
    expect(capabilities).toContain("driver.wifi");
    expect(capabilities).toContain("driver.websocket");
    const schema = collectBridgeSchema(modules);
    expect(schema.fieldTypes).toMatchObject({ wifi_status: "i32", wifi_ip: "string", websocket_inbox: "string" });
  });

  test("the C sources define every method function the generated header declares for it", () => {
    const header = generateAutolinkArtifacts([espIdfNet], "esp-idf").get("pocket_drivers/include/pocket_drivers_gen.h")!;
    const declared = [...header.matchAll(/^void (pocket_drv_\w+)\(/gm)].map((m) => m[1]);
    const sources = ["wifi.c", "websocket.c"].map((f) => readFileSync(join(component, "src", f), "utf8")).join("\n");
    const defined = [...sources.matchAll(/^void (pocket_drv_\w+)\(.*\) \{/gm)].map((m) => m[1]);
    expect(declared.length).toBe(8);
    expect(defined.sort()).toEqual(declared.sort());
  });

  test("staging adds the component, its hooks and its Kconfig lines after the board's", () => {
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
        extraSdkconfig: ['CONFIG_POCKET_NET_WIFI_SSID="lab"'],
        partitionsPath: join(root, "partitions.csv"),
        outdir,
        appName: "app",
        pocketjsRoot: "/pocketjs",
        profileDir: outdir,
      });
      const project = join(outdir, "idf-project");
      const sdkconfig = readFileSync(join(project, "sdkconfig.defaults"), "utf8");
      expect(sdkconfig).toContain("CONFIG_POCKET_BRIDGE_TEXT_MAX=4096");
      expect(sdkconfig.indexOf("CONFIG_POCKET_BRIDGE_SLOTS=48")).toBeLessThan(sdkconfig.indexOf("CONFIG_POCKET_BRIDGE_TEXT_MAX"));
      expect(sdkconfig.indexOf("CONFIG_POCKET_BRIDGE_TEXT_MAX")).toBeLessThan(sdkconfig.indexOf("CONFIG_POCKET_NET_WIFI_SSID"));
      const gen = readFileSync(join(project, "main/pocket_modules_gen.c"), "utf8");
      expect(gen).toContain("pocket_net_init();");
      expect(gen).toContain("pocket_net_before_frame(context);");
      expect(readFileSync(join(project, "autolink.cmake"), "utf8")).toContain("pocket_net");
    } finally {
      rmSync(outdir, { recursive: true, force: true });
    }
  });

  test("inbox.c: UTF-16 lengths, validation, acks and publications that fit text_max", () => {
    const cc = Bun.which("cc") ?? Bun.which("clang") ?? Bun.which("gcc");
    if (!cc) return;
    const dir = mkdtempSync(join(tmpdir(), "pocket-inbox-"));
    try {
      writeFileSync(
        join(dir, "test.c"),
        String.raw`
#include "inbox.h"
#include <stdio.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
int main(void) {
  pocket_inbox in;
  char out[64];
  CHECK(pocket_inbox_init(&in, 3, 40));
  size_t max = pocket_inbox_message_max(&in);
  CHECK(max == 26); /* 40 - "4294967295|" - "26:" */
  CHECK(pocket_inbox_format(&in, out, sizeof(out)) == 0 && out[0] == 0);
  CHECK(pocket_inbox_push(&in, "hi", 2) == POCKET_INBOX_OK);
  CHECK(pocket_inbox_push(&in, "\xc3\xa9\xf0\x9f\x98\x80", 6) == POCKET_INBOX_OK); /* é😀: 3 units */
  CHECK(pocket_inbox_push(&in, "\xc3", 1) == POCKET_INBOX_INVALID);
  CHECK(pocket_inbox_push(&in, "a\0b", 3) == POCKET_INBOX_INVALID);
  CHECK(pocket_inbox_push(&in, "\xed\xa0\x80", 3) == POCKET_INBOX_INVALID); /* surrogate */
  CHECK(pocket_inbox_push(&in, "\xc0\xaf", 2) == POCKET_INBOX_INVALID);     /* overlong */
  char long_text[32];
  memset(long_text, 'x', sizeof(long_text));
  CHECK(pocket_inbox_push(&in, long_text, max + 1) == POCKET_INBOX_TOO_LONG);
  CHECK(in.dirty);
  size_t n = pocket_inbox_format(&in, out, sizeof(out));
  CHECK(!in.dirty);
  CHECK(strcmp(out, "1|2:hi3:\xc3\xa9\xf0\x9f\x98\x80") == 0 && n == strlen(out));
  CHECK(pocket_inbox_push(&in, long_text, 24) == POCKET_INBOX_OK);
  CHECK(pocket_inbox_push(&in, "z", 1) == POCKET_INBOX_FULL);
  /* 1|2:hi3:..(6 bytes) = 16 bytes; the 24-byte message (27 with its prefix) does not fit 40. */
  n = pocket_inbox_format(&in, out, sizeof(out));
  CHECK(n <= 40 && strncmp(out, "1|2:hi3:", 8) == 0 && strchr(out, 'x') == NULL);
  pocket_inbox_ack(&in, 2);
  n = pocket_inbox_format(&in, out, sizeof(out));
  CHECK(strncmp(out, "3|24:xxxx", 9) == 0 && n == 2 + 3 + 24);
  pocket_inbox_ack(&in, 1); /* stale ack: no effect */
  CHECK(in.count == 1);
  pocket_inbox_ack(&in, 3);
  CHECK(in.count == 0 && pocket_inbox_format(&in, out, sizeof(out)) == 0);
  CHECK(pocket_inbox_push(&in, "next", 4) == POCKET_INBOX_OK);
  pocket_inbox_format(&in, out, sizeof(out));
  CHECK(strcmp(out, "4|4:next") == 0);
  pocket_inbox_free(&in);
  printf("ok\n");
  return 0;
}
`,
      );
      const bin = join(dir, "test");
      const compile = Bun.spawnSync(
        [cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", join(component, "src"), join(component, "src/inbox.c"), join(dir, "test.c"), "-o", bin],
        { stderr: "pipe" },
      );
      expect(compile.success, compile.stderr.toString()).toBe(true);
      const run = Bun.spawnSync([bin], { stdout: "pipe" });
      expect(run.stdout.toString()).toBe("ok\n");
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  });
});

// usePeer on Solid's client build, which `bun test` does not resolve: run by
// tests/esp-idf-net.test.ts with --conditions=browser. A failed check throws.
import { deepStrictEqual } from "node:assert";
import { createEffect, createRoot } from "solid-js";
import { usePeer } from "../drivers/peer.ts";
import { driverHub } from "../drivers/runtime.ts";

const log: string[] = [];
driverHub.text("pocket_drivers", "peer@1");
const unmount = createRoot((dispose) => {
  const relay = usePeer();
  relay.onMessage((text) => log.push(`first ${text}`));
  relay.onClose((code) => log.push(`first closed ${code}`));
  createEffect(() => log.push(`open ${relay.open()}`));
  return dispose;
});
deepStrictEqual(usePeer().send("early"), false);
driverHub.number("peer_status", 2);
driverHub.text("peer_inbox", "1|1:a");
usePeer().send("x");
deepStrictEqual(driverHub.takeRequests(), ["peer.ack 1", "peer.send x"]);

// The component that asked first is gone, with its handlers; the link is
// lost and opens again, and messages wait for the next component.
unmount();
driverHub.number("peer_status", 1);
driverHub.event("peer_closed", 1006);
driverHub.number("peer_status", 2);
driverHub.text("peer_inbox", "2|1:b1:c");
deepStrictEqual(driverHub.takeRequests(), []);
createRoot(() => usePeer().onMessage((text) => log.push(`second ${text}`)));
deepStrictEqual(driverHub.takeRequests(), ["peer.ack 3"]);
driverHub.text("peer_inbox", "4|1:d");
deepStrictEqual(log, ["open false", "open true", "first a", "second b", "second c", "second d"]);

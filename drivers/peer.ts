// The `peer` driver interface for applications (JS mode). Imports solid-js
// and @pocketjs/framework at runtime.
//
//   const relay = usePeer();
//   relay.onOpen(() => relay.send("hello"));
//   relay.onMessage((text) => ...);
//   <Text>{relay.open() ? "online" : "offline"}</Text>
//
// The provider opens the link and opens it again when it is lost. Every
// message it received reaches each `onMessage` handler once, in order, and is
// acknowledged in the same frame.
import { createEffect, createRoot, createSignal, getOwner, onCleanup, untrack } from "solid-js";
import type { DriverInterface } from "../core/driver.ts";
import { InboxReader } from "./inbox.ts";
import { useDriver, type DriverClient } from "./runtime.ts";
import { peer } from "./std.ts";

export const PEER_NO_NETWORK = 0;
export const PEER_CONNECTING = 1;
export const PEER_OPEN = 2;

type SpecOf<T> = T extends DriverInterface<infer S> ? S : never;

export interface PeerHandle {
  /** The driver's own state: `received()`, `sent()`, `dropped()`. */
  readonly client: DriverClient<SpecOf<typeof peer>>;
  /** `PEER_NO_NETWORK`, `PEER_CONNECTING` or `PEER_OPEN` (reactive). */
  status(): number;
  open(): boolean;
  /** False, and nothing is sent, while the link is not open. */
  send(text: string): boolean;
  /**
   * Each returns a function that removes the handler; a handler registered in
   * a component is also removed with it. Messages that arrive while nobody
   * listens wait for the next `onMessage`.
   */
  onMessage(handler: (text: string) => void): () => void;
  onOpen(handler: () => void): () => void;
  /** `code` is a WebSocket close code, 1006 without a closing handshake. */
  onClose(handler: (code: number) => void): () => void;
}

const handles = new Map<string, PeerHandle>();

function withOwner(remove: () => void): () => void {
  if (getOwner()) onCleanup(remove);
  return remove;
}

/**
 * The handle of `peer` instance `name` (default `"peer"`). Repeated calls
 * return the same handle.
 */
export function usePeer(options: { readonly name?: string } = {}): PeerHandle {
  const name = options.name ?? "peer";
  const existing = handles.get(name);
  if (existing) return existing;

  const client = useDriver(peer, { name });
  const reader = new InboxReader((seq) => void client.ack(seq));
  const [listeners, setListeners] = createSignal(0);
  // A root of its own: the first component that asks may unmount.
  createRoot(() => {
    // Runs when the bridge sets the inbox, so the ack leaves in the same
    // frame, and when a handler was added, for the messages that waited.
    createEffect(() => {
      const text = client.inbox();
      listeners();
      untrack(() => reader.publish(text));
    });
  });

  const handle: PeerHandle = {
    client,
    status: () => client.status(),
    open: () => client.status() === PEER_OPEN,
    send: (text) => untrack(client.status) === PEER_OPEN && client.send(text),
    onMessage(handler) {
      const remove = withOwner(reader.on(handler));
      setListeners((n) => n + 1);
      return remove;
    },
    onOpen: (handler) => withOwner(client.on("opened", handler)),
    onClose: (handler) => withOwner(client.on("closed", handler)),
  };
  handles.set(name, handle);
  return handle;
}

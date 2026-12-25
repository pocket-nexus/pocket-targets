// WebSocket client for applications (JS mode), on the `websocket` driver
// interface. Imports solid-js and @pocketjs/framework at runtime.
//
//   const socket = useWebSocket();
//   socket.onMessage((text) => ...);
//   socket.connect("ws://192.168.1.20:8787/pad", { reconnectMs: 2000 });
//   socket.send(JSON.stringify({ x, y }));
//   <Text>{socket.open() ? "online" : "offline"}</Text>
//
// Every message the provider received reaches `onMessage` once, in order:
// the inbox is read when it changes and acknowledged in the same frame.
//
// `provideHostNetwork()` registers JS providers of `wifi` and `websocket` on
// `globalThis.WebSocket`, for desktop previews; on a board the native
// providers serve instead.
import { createEffect, createRoot, untrack } from "solid-js";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import { InboxQueue, InboxReader } from "./inbox.ts";
import { provideJsDriver, useDriver, type DriverClient } from "./runtime.ts";
import type { DriverInterface } from "../core/driver.ts";
import { websocket, wifi } from "./std.ts";

export const SOCKET_CLOSED = 0;
export const SOCKET_CONNECTING = 1;
export const SOCKET_OPEN = 2;
export const SOCKET_CLOSING = 3;

type SpecOf<T> = T extends DriverInterface<infer S> ? S : never;

export interface ConnectOptions {
  /** Open again this many milliseconds after the connection closed or failed, until `close()`. */
  readonly reconnectMs?: number;
}

export interface WebSocketHandle {
  readonly client: DriverClient<SpecOf<typeof websocket>>;
  /** 0 closed, 1 connecting, 2 open, 3 closing (reactive). */
  status(): number;
  open(): boolean;
  /** A provider serves the instance (reactive). */
  available(): boolean;
  connect(url: string, options?: ConnectOptions): boolean;
  /** Queued while connecting; returns false without a provider. */
  send(text: string): boolean;
  /** Close and stop reconnecting. */
  close(code?: number): boolean;
  onMessage(handler: (text: string) => void): () => void;
  onOpen(handler: () => void): () => void;
  onClose(handler: (code: number) => void): () => void;
}

const handles = new Map<string, WebSocketHandle>();

/**
 * The handle of `websocket` instance `name` (default `"websocket"`). Call it
 * inside `mount()` (a component or after `connectDrivers()`), like `useDriver`;
 * repeated calls return the same handle.
 */
export function useWebSocket(options: { readonly name?: string } = {}): WebSocketHandle {
  const name = options.name ?? "websocket";
  const existing = handles.get(name);
  if (existing) return existing;

  const client = useDriver(websocket, { name });
  const reader = new InboxReader();
  const messageHandlers = new Set<(text: string) => void>();
  let url = "";
  let reconnectMs = 0;
  let wanted = false; // connect() called and close() not since
  let retryAt = 0;

  createRoot(() => {
    // Runs synchronously when the bridge (or a JS provider) sets the inbox,
    // so the ack request leaves in the same frame.
    createEffect(() => {
      const text = client.inbox();
      untrack(() => {
        const { messages, ack } = reader.read(text);
        if (ack !== undefined) client.ack(ack);
        for (const message of messages) for (const handler of [...messageHandlers]) handler(message);
      });
    });
  });

  client.on("closed", () => {
    if (wanted && reconnectMs > 0) retryAt = Date.now() + reconnectMs;
  });
  onFrame(() => {
    if (retryAt && Date.now() >= retryAt) {
      retryAt = 0;
      if (wanted && client.status() === SOCKET_CLOSED) client.open(url);
    }
  });

  const handle: WebSocketHandle = {
    client,
    status: () => client.status(),
    open: () => client.status() === SOCKET_OPEN,
    available: () => client.available(),
    connect(next, connectOptions = {}) {
      url = next;
      reconnectMs = connectOptions.reconnectMs ?? 0;
      wanted = true;
      retryAt = 0;
      return client.open(url);
    },
    send: (text) => client.send(text),
    close(code = 1000) {
      wanted = false;
      retryAt = 0;
      return client.close(code);
    },
    onMessage(handler) {
      messageHandlers.add(handler);
      return () => messageHandlers.delete(handler);
    },
    onOpen: (handler) => client.on("opened", handler),
    onClose: (handler) => client.on("closed", handler),
  };
  handles.set(name, handle);
  return handle;
}

interface BrowserSocket {
  readyState: number;
  onopen: (() => void) | null;
  onclose: ((event: { code: number }) => void) | null;
  onmessage: ((event: { data: unknown }) => void) | null;
  send(data: string): void;
  close(code?: number): void;
}
type BrowserSocketClass = new (url: string) => BrowserSocket;

/**
 * Fallback providers of `wifi` (reported connected: the host's network) and
 * `websocket` on `globalThis.WebSocket`. They serve only where the firmware
 * announces no native provider. Returns a function that removes both; does
 * nothing where `WebSocket` does not exist.
 */
export function provideHostNetwork(): () => void {
  const Socket = (globalThis as { WebSocket?: BrowserSocketClass }).WebSocket;
  if (!Socket) return () => {};

  const removeWifi = provideJsDriver(wifi, (ctx) => {
    ctx.set("status", 2);
    ctx.set("ssid", "host");
    ctx.set("ip", "127.0.0.1");
    return { setSsid() {}, connect() {}, disconnect() {}, forget() {} };
  });

  const removeSocket = provideJsDriver(websocket, (ctx) => {
    const inbox = new InboxQueue(64);
    let socket: BrowserSocket | undefined;
    let held: string[] = [];
    let received = 0, sent = 0, dropped = 0;
    const status = (value: number) => ctx.set("status", value);
    const finish = (code: number) => {
      socket = undefined;
      dropped += held.length;
      held = [];
      ctx.set("dropped", dropped);
      ctx.set("closeCode", code);
      status(SOCKET_CLOSED);
      ctx.emit("closed", code);
    };
    status(SOCKET_CLOSED);
    ctx.set("closeCode", 1006);
    return {
      open(url) {
        if (socket) {
          const old = socket;
          socket = undefined;
          old.onclose = old.onmessage = old.onopen = null;
          old.close(1000);
        }
        status(SOCKET_CONNECTING);
        let next: BrowserSocket;
        try {
          next = new Socket(url);
        } catch {
          finish(1006);
          return;
        }
        socket = next;
        next.onopen = () => {
          if (socket !== next) return;
          status(SOCKET_OPEN);
          ctx.emit("opened");
          for (const text of held) next.send(text);
          sent += held.length;
          held = [];
          ctx.set("sent", sent);
        };
        next.onmessage = (event) => {
          if (socket !== next) return;
          if (typeof event.data === "string" && inbox.push(event.data)) {
            ctx.set("received", ++received);
            ctx.set("inbox", inbox.publication());
          } else {
            ctx.set("dropped", ++dropped);
          }
        };
        next.onclose = (event) => {
          if (socket === next) finish(event.code || 1006);
        };
      },
      send(text) {
        if (socket?.readyState === 1) {
          socket.send(text);
          ctx.set("sent", ++sent);
        } else if (socket?.readyState === 0 && held.length < 64) {
          held.push(text);
        } else {
          ctx.set("dropped", ++dropped);
        }
      },
      close(code) {
        if (!socket) return;
        const old = socket;
        status(SOCKET_CLOSING);
        old.close(code === 1000 || (code >= 3000 && code <= 4999) ? code : 1000);
      },
      ack(seq) {
        inbox.ack(seq);
        const next = inbox.publication();
        if (next) ctx.set("inbox", next);
      },
    };
  });

  return () => {
    removeSocket();
    removeWifi();
  };
}

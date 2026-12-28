// Relay between controller badges (/pad) and the game page (/game), with a
// per-pad traffic log. Run on a computer in the badges' network:
//
//   bun relay/server.ts                  # http://<lan-ip>:8787/ is the game
//   BENCH_DOWN=200 bun relay/server.ts   # also send 200 messages/s of 200 bytes to each pad
//
// Players are numbered 1, 2, … in join order; a number is reused after its
// pad leaves. Every second the log prints, per pad: messages and bytes per
// second in each direction, and the round trip the pad measured.
import { networkInterfaces } from "node:os";
import { join } from "node:path";
import type { ServerWebSocket } from "bun";

const PORT = Number(process.env.PORT ?? 8787);
const BENCH_DOWN = Number(process.env.BENCH_DOWN ?? 0);
const COLORS = ["#38bdf8", "#f472b6", "#a3e635", "#facc15"];

type Role = { kind: "pad"; player: number } | { kind: "game" };
interface Traffic {
  inMessages: number;
  inBytes: number;
  outMessages: number;
  outBytes: number;
  rtt: number[];
}

const pads = new Map<number, ServerWebSocket<Role>>();
const games = new Set<ServerWebSocket<Role>>();
const traffic = new Map<number, Traffic>();

const fresh = (): Traffic => ({ inMessages: 0, inBytes: 0, outMessages: 0, outBytes: 0, rtt: [] });
const toGames = (message: object) => {
  const text = JSON.stringify(message);
  for (const game of games) game.send(text);
};
const toPad = (player: number, text: string) => {
  const pad = pads.get(player);
  if (!pad) return;
  pad.send(text);
  const t = traffic.get(player);
  if (t) {
    t.outMessages++;
    t.outBytes += text.length;
  }
};

const server = Bun.serve<Role, undefined>({
  port: PORT,
  fetch(request, server) {
    const { pathname } = new URL(request.url);
    if (pathname === "/pad") {
      let player = 1;
      while (pads.has(player)) player++;
      return server.upgrade(request, { data: { kind: "pad", player } }) ? undefined : new Response("upgrade failed", { status: 400 });
    }
    if (pathname === "/game") {
      return server.upgrade(request, { data: { kind: "game" } }) ? undefined : new Response("upgrade failed", { status: 400 });
    }
    if (pathname === "/") return new Response(Bun.file(join(import.meta.dir, "game.html")));
    return new Response("not found", { status: 404 });
  },
  websocket: {
    perMessageDeflate: false,
    open(ws) {
      if (ws.data.kind === "game") {
        games.add(ws);
        for (const player of pads.keys()) ws.send(JSON.stringify({ t: "join", player }));
        return;
      }
      const { player } = ws.data;
      pads.set(player, ws);
      traffic.set(player, fresh());
      toPad(player, JSON.stringify({ t: "hello", player, color: COLORS[(player - 1) % COLORS.length] }));
      toGames({ t: "join", player });
      console.log(`P${player} joined from ${ws.remoteAddress}`);
    },
    message(ws, raw) {
      const text = typeof raw === "string" ? raw : raw.toString();
      if (ws.data.kind === "game") {
        let message: { t?: string; player?: number };
        try {
          message = JSON.parse(text);
        } catch {
          return;
        }
        if (message.t === "buzz" && message.player) toPad(message.player, JSON.stringify({ t: "buzz" }));
        return;
      }
      const { player } = ws.data;
      const t = traffic.get(player)!;
      t.inMessages++;
      t.inBytes += text.length;
      let message: { t?: string; id?: number; ms?: number };
      try {
        message = JSON.parse(text);
      } catch {
        return;
      }
      if (message.t === "ping") toPad(player, JSON.stringify({ t: "pong", id: message.id }));
      else if (message.t === "rtt" && typeof message.ms === "number") t.rtt.push(message.ms);
      else if (message.t === "in") toGames({ ...message, player });
    },
    close(ws) {
      if (ws.data.kind === "game") {
        games.delete(ws);
        return;
      }
      const { player } = ws.data;
      if (pads.get(player) === ws) {
        pads.delete(player);
        traffic.delete(player);
        toGames({ t: "leave", player });
        console.log(`P${player} left`);
      }
    },
  },
});

if (BENCH_DOWN > 0) {
  const pad = "y".repeat(170);
  let n = 0;
  const perTick = Math.max(1, Math.round(BENCH_DOWN / 100));
  setInterval(() => {
    for (const player of pads.keys())
      for (let i = 0; i < perTick; i++) toPad(player, `{"t":"bench","n":${++n},"p":"${pad}"}`);
  }, 10);
}

setInterval(() => {
  for (const [player, t] of traffic) {
    const sorted = [...t.rtt].sort((a, b) => a - b);
    const rtt = sorted.length ? `rtt ${sorted[Math.floor(sorted.length / 2)]} ms` : "rtt -";
    console.log(
      `P${player}  up ${t.inMessages} msg/s ${(t.inBytes / 1024).toFixed(1)} KiB/s` +
        `  down ${t.outMessages} msg/s ${(t.outBytes / 1024).toFixed(1)} KiB/s  ${rtt}`,
    );
    traffic.set(player, fresh());
  }
}, 1000);

const lan = Object.values(networkInterfaces())
  .flat()
  .find((a) => a && a.family === "IPv4" && !a.internal)?.address;
console.log(`game:  http://${lan ?? "localhost"}:${server.port}/`);
console.log(`pads:  ws://${lan ?? "localhost"}:${server.port}/pad   (POCKET_RELAY_URL of the build)`);

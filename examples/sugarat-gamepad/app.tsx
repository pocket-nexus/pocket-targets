// A two-player controller: drag anywhere for the stick, the key is button A.
// It reaches the network only through the wifi and websocket driver
// interfaces; relay/server.ts pairs two badges with relay/game.html.
//
// Messages (JSON text):
//   badge -> relay   {"t":"in","x":0.42,"y":-1,"a":1}  stick in -1..1, on change, at most once a frame
//                    {"t":"ping","id":7}                once a second; the relay answers {"t":"pong","id":7}
//                    {"t":"rtt","ms":9}                 the last round trip, for the relay's log
//                    {"t":"bench","n":12,"p":"xx…"}      long press: 8 x 200 bytes a frame
//   relay -> badge   {"t":"hello","player":1,"color":"#38bdf8"}
//                    {"t":"buzz"}                       the game scored for this player
import { createSignal } from "solid-js";
import { createGesture } from "@pocketjs/framework/gesture";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import { Text, View } from "@pocketjs/framework/solid/components";
import { std } from "../../drivers/index.ts";
import { useDriver } from "../../drivers/runtime.ts";
import { SOCKET_OPEN, useWebSocket } from "../../drivers/websocket.ts";
import { RELAY_URL } from "./config.ts";

const CENTER = 180;
const STICK_RADIUS = 120; // the ring: w-[240] h-[240]
const KNOB = 64; // w-[64] h-[64]
const WIFI_LABEL = ["Wi-Fi off", "Wi-Fi joining", "Wi-Fi", "Wi-Fi failed"];
const SOCKET_LABEL = ["relay offline", "relay connecting", "relay online", "relay closing"];
const BENCH_PAD = "x".repeat(170);
const BENCH_PER_FRAME = 8;

const round2 = (v: number) => Math.round(v * 100) / 100;

export function App() {
  const wifi = useDriver(std.wifi);
  const tone = useDriver(std.tone);
  const key = useDriver(std.button, { name: "key" });
  const socket = useWebSocket();

  const [stick, setStick] = createSignal({ x: 0, y: 0 });
  const [pressed, setPressed] = createSignal(false);
  const [player, setPlayer] = createSignal(0);
  const [color, setColor] = createSignal("#64748b");
  const [rtt, setRtt] = createSignal(0);
  const [bench, setBench] = createSignal(false);
  const [rxRate, setRxRate] = createSignal(0);

  // The stick: the touch position relative to the center, clamped to the ring.
  const follow = (c: { x: number; y: number }) => {
    let x = (c.x - CENTER) / STICK_RADIUS;
    let y = (c.y - CENTER) / STICK_RADIUS;
    const length = Math.hypot(x, y);
    if (length > 1) {
      x /= length;
      y /= length;
    }
    setStick({ x: round2(x), y: round2(y) });
  };
  createGesture({
    panSlop: 1,
    onDown: follow,
    onMove: follow,
    onUp: () => setStick({ x: 0, y: 0 }),
    onCancel: () => setStick({ x: 0, y: 0 }),
  });

  key.on("click", () => {
    setPressed(true);
    tone.play(1320, 25);
  });
  key.on("longPress", () => setBench((on) => !on));

  socket.onMessage((text) => {
    let message: { t?: string; player?: number; color?: string; id?: number };
    try {
      message = JSON.parse(text);
    } catch {
      return;
    }
    if (message.t === "hello") {
      setPlayer(message.player ?? 0);
      if (message.color) setColor(message.color);
    } else if (message.t === "pong" && message.id === pingId) {
      setRtt(Date.now() - pingSentAt);
      socket.send(JSON.stringify({ t: "rtt", ms: rtt() }));
    } else if (message.t === "buzz") {
      tone.play(660, 60);
    }
  });
  socket.onClose(() => setPlayer(0));
  socket.connect(RELAY_URL, { reconnectMs: 2000 });

  let lastSent = "";
  let lastSentAt = 0;
  let pingId = 0;
  let pingSentAt = 0;
  let benchN = 0;
  let rxMark = { at: Date.now(), received: 0 };

  onFrame(() => {
    const now = Date.now();
    if (now - rxMark.at >= 1000) {
      const received = socket.client.received();
      setRxRate(Math.round(((received - rxMark.received) * 1000) / (now - rxMark.at)));
      rxMark = { at: now, received };
    }
    if (socket.status() !== SOCKET_OPEN) return;
    // A click is one frame of "a":1, then released.
    const { x, y } = stick();
    const input = JSON.stringify({ t: "in", x, y, a: pressed() ? 1 : 0 });
    setPressed(false);
    if (input !== lastSent || now - lastSentAt > 250) {
      socket.send(input);
      lastSent = input;
      lastSentAt = now;
    }
    if (now - pingSentAt >= 1000) {
      pingSentAt = now;
      socket.send(JSON.stringify({ t: "ping", id: ++pingId }));
    }
    if (bench()) for (let i = 0; i < BENCH_PER_FRAME; i++) socket.send(`{"t":"bench","n":${++benchN},"p":"${BENCH_PAD}"}`);
  });

  return (
    <View class="w-full h-full bg-slate-950">
      {/* The stick ring and its knob. */}
      <View
        class="absolute w-[240] h-[240] rounded-full border-2 border-slate-700"
        style={{ translateX: CENTER - STICK_RADIUS, translateY: CENTER - STICK_RADIUS }}
      />
      <View
        class="absolute w-[64] h-[64] rounded-full"
        style={{
          bgColor: color(),
          translateX: CENTER - KNOB / 2 + stick().x * STICK_RADIUS,
          translateY: CENTER - KNOB / 2 + stick().y * STICK_RADIUS,
        }}
      />
      <View class="absolute top-0 left-0 w-full h-full flex-col items-center justify-between py-12">
        <Text class="text-4xl text-white font-bold">{player() ? `P${player()}` : "--"}</Text>
        <View class="flex-col items-center gap-1">
          <Text class="text-xs text-slate-300">
            {WIFI_LABEL[wifi.status()] ?? "Wi-Fi"} {wifi.ip()} {wifi.rssi() ? `${wifi.rssi()} dBm` : ""}
          </Text>
          <Text class="text-xs text-slate-300">
            {SOCKET_LABEL[socket.status()] ?? ""} {socket.open() ? `rtt ${rtt()} ms` : ""}
          </Text>
          <Text class="text-xs text-slate-500">
            tx {socket.client.sent()} rx {socket.client.received()} ({rxRate()}/s) drop {socket.client.dropped()}
            {bench() ? " BENCH" : ""}
          </Text>
        </View>
      </View>
    </View>
  );
}

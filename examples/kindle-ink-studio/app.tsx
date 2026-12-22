import { Show, createSignal } from "solid-js";
import { Focusable, Image, Text, View } from "@pocketjs/framework/solid/components";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import {
  batteryCharging,
  batteryCycles,
  batteryLevel,
  batteryVoltageMv,
  canvasHandle,
  clockDate,
  clockHour,
  clockMinute,
  clockSecond,
  clockTime,
  einkDither,
  einkInverted,
  einkMode,
  frontlight,
  lastRefreshMs,
  lastWaveform,
  lifeGen,
  lifePop,
  panelTempC,
  panelVcomMv,
  panelWaveform,
  pointerDown,
  pointerX,
  pointerY,
  refreshCount,
  sendRequest,
  touchMajor,
  touchPressure,
  warmth,
} from "./device.ts";

type TabId = "life" | "clock" | "lab";

const QUOTES = [
  { text: "Stillness is where clarity begins.", author: "BISTABLE PAPER · 0 mW STATIC" },
  { text: "Good design is as little design as possible.", author: "DIETER RAMS · LESS BUT BETTER" },
  { text: "Ink settles into paper the way silence settles into a room.", author: "INK ATELIER · 300 PPI CARTA" },
  { text: "One page, one thought, no glare, no hurry.", author: "KINDLE KPW5 · POCKETJS" },
] as const;

function PillButton(props: {
  label: string;
  active?: boolean;
  onPress: () => void;
  compact?: boolean;
}) {
  return (
    <Focusable
      class={
        props.active
          ? props.compact
            ? "px-2.5 py-1.5 rounded border-2 border-black bg-black"
            : "px-3.5 py-2 rounded border-2 border-black bg-black"
          : props.compact
            ? "px-2.5 py-1.5 rounded border-2 border-black bg-white active:bg-zinc-300"
            : "px-3.5 py-2 rounded border-2 border-black bg-white active:bg-zinc-300"
      }
      onPress={props.onPress}
    >
      <Text
        class={
          props.active
            ? props.compact
              ? "text-xs text-white font-bold"
              : "text-sm text-white font-bold"
            : props.compact
              ? "text-xs text-black font-bold"
              : "text-sm text-black font-bold"
        }
      >
        {props.label}
      </Text>
    </Focusable>
  );
}

function MeterBar(props: { value: number; max: number }) {
  const ratio = () => Math.max(0, Math.min(1, props.value / props.max));
  const fillW = () => Math.round(ratio() * 260);
  return (
    <View
      class="border-2 border-black bg-white rounded"
      style={{ width: 264, height: 18, paddingL: 0, paddingR: 0 }}
    >
      <View class="bg-black" style={{ width: fillW(), height: 14 }} />
    </View>
  );
}

function formatPomo(seconds: number): string {
  const s = Math.max(0, Math.floor(seconds));
  const mm = Math.floor(s / 60);
  const ss = s % 60;
  return `${mm < 10 ? "0" : ""}${mm}:${ss < 10 ? "0" : ""}${ss}`;
}

export function App() {
  const [tab, setTab] = createSignal<TabId>("life");
  const [posterMode, setPosterMode] = createSignal(false);

  // Ink Life state
  const [lifePlaying, setLifePlaying] = createSignal(true);
  const [lifeSpeed, setLifeSpeed] = createSignal(3);
  const [lifeTrails, setLifeTrails] = createSignal(true);
  const [lifePreset, setLifePreset] = createSignal(0);

  // Desk Clock & Pomodoro state
  const [pomoDuration, setPomoDuration] = createSignal(25 * 60);
  const [pomoRemaining, setPomoRemaining] = createSignal(25 * 60);
  const [pomoRunning, setPomoRunning] = createSignal(false);
  const [pomoDone, setPomoDone] = createSignal(0);
  const [quoteIdx, setQuoteIdx] = createSignal(0);

  // E-Ink Lab state (telemetry is snapshotted on demand so displaying
  // refreshCount / lastRefreshMs never triggers a self-refreshing loop on E-Ink)
  const [labSpecimen, setLabSpecimen] = createSignal(0);
  const [labSample, setLabSample] = createSignal({
    refreshes: 0,
    wf: "GC16",
    ms: 0,
  });

  let frameCounter = 0;
  let lastClockMinSent = -1;
  let lastPomoBucket = -1;
  let pendingLabMeasureFrame = -1;

  function scheduleLabMeasure(delayFrames = 4): void {
    pendingLabMeasureFrame = frameCounter + delayFrames;
  }

  onFrame(() => {
    frameCounter += 1;
    if (pendingLabMeasureFrame >= 0 && frameCounter >= pendingLabMeasureFrame) {
      pendingLabMeasureFrame = -1;
      setLabSample({
        refreshes: refreshCount(),
        wf: lastWaveform(),
        ms: lastRefreshMs(),
      });
    }
    // Tick Pomodoro once per second (20 Hz cadence -> every 20 frames)
    if (pomoRunning() && frameCounter % 20 === 0) {
      const next = pomoRemaining() - 1;
      if (next <= 0) {
        setPomoRemaining(0);
        setPomoRunning(false);
        setPomoDone((n) => (n + 1) % 5);
        sendRequest("eink.refresh full");
      } else {
        setPomoRemaining(next);
      }
    }

    // Update analog dial ONLY when minute changes or Pomodoro arc advances by >= 1%
    if (tab() === "clock") {
      const mins = clockHour() * 60 + clockMinute();
      const prog = pomoDuration() > 0 ? 1 - pomoRemaining() / pomoDuration() : 0;
      const bucket = Math.round(prog * 100);
      if (mins !== lastClockMinSent || bucket !== lastPomoBucket) {
        lastClockMinSent = mins;
        lastPomoBucket = bucket;
        sendRequest(
          `clock.update ${clockHour()} ${clockMinute()} ${clockSecond()} ${prog.toFixed(3)} ${pomoRunning() ? 1 : 0}`,
        );
      }
    }
  });

  function switchTab(next: TabId): void {
    if (tab() === next) return;
    setTab(next);
    setPosterMode(false);
    sendRequest(`canvas.scene ${next}`);
    if (next === "life") {
      sendRequest("canvas.rect 53 60 512 512");
    } else if (next === "clock") {
      lastClockMinSent = -1;
      const prog = pomoDuration() > 0 ? 1 - pomoRemaining() / pomoDuration() : 0;
      sendRequest(
        `clock.update ${clockHour()} ${clockMinute()} ${clockSecond()} ${prog.toFixed(3)} ${pomoRunning() ? 1 : 0}`,
      );
    } else if (next === "lab") {
      sendRequest(`lab.specimen ${labSpecimen()}`);
      scheduleLabMeasure(4);
    }
  }

  function togglePoster(): void {
    setPosterMode((p) => !p);
    sendRequest("eink.refresh partial");
  }

  function adjustFrontlight(delta: number): void {
    const v = Math.max(0, Math.min(24, frontlight() + delta));
    sendRequest(`frontlight ${v}`);
  }

  function adjustWarmth(delta: number): void {
    const v = Math.max(0, Math.min(24, warmth() + delta));
    sendRequest(`warmth ${v}`);
  }

  function setPomoPreset(minutes: number): void {
    setPomoRunning(false);
    setPomoDuration(minutes * 60);
    setPomoRemaining(minutes * 60);
    lastPomoBucket = -1;
  }

  const shortWaveform = () => {
    const wf = panelWaveform();
    return wf.length > 22 ? wf.slice(wf.length - 18) : wf;
  };

  return (
    <View class="w-full h-full flex-col bg-white">
      {/* ---- Top Editorial Status Bar (hidden in Poster / Clean Display mode) ---- */}
      <Show when={!posterMode()}>
        <View
          class="w-full flex-row justify-between items-center px-4 bg-white"
          style={{ height: 44, borderWidth: 0 }}
        >
          <View class="flex-row items-center gap-2">
            <Text class="text-base text-black font-bold">INK ATELIER</Text>
            <View class="px-2 py-0.5 rounded bg-black">
              <Text class="text-xs text-white font-bold">
                {einkMode()} · {einkDither()}
              </Text>
            </View>
          </View>

          <View class="flex-row items-center gap-2">
            <Text class="text-xs text-black font-bold">
              {clockTime()} · {panelTempC()}C · {batteryLevel()}%{batteryCharging() ? "+" : ""}
            </Text>
            <PillButton
              label="CLEAN"
              compact
              onPress={() => sendRequest("eink.refresh full")}
            />
            <PillButton
              label={einkInverted() ? "LIGHT" : "DARK"}
              compact
              active={einkInverted()}
              onPress={() => sendRequest(`eink.invert ${einkInverted() ? 0 : 1}`)}
            />
            <PillButton
              label="EXIT"
              compact
              onPress={() => sendRequest("sys.exit")}
            />
          </View>
        </View>
        <View class="w-full bg-black" style={{ height: 2 }} />
      </Show>

      {/* ---- Mode 1: INK LIFE (Cellular Automata & Wet-Ink Trails) ---- */}
      <Show when={tab() === "life"}>
        <View class="w-full flex-1 flex-col items-center justify-between pt-3 pb-3 bg-white">
          <View
            class="border-2 border-black bg-white"
            style={{ width: 516, height: 516, paddingL: 2, paddingT: 2 }}
          >
            <Show when={canvasHandle() >= 0}>
              <Image src="ink-canvas" style={{ width: 512, height: 512 }} />
            </Show>
          </View>

          <View class="w-full flex-row justify-between items-center px-14">
            <Text class="text-xs text-zinc-600 font-bold">
              TAP OR DRAG GRID TO SEED CELLS · 64x64 WET-INK AUTOMATA
            </Text>
            <Text class="text-xs text-black font-bold">
              GEN {lifeGen()} · POP {lifePop()}
            </Text>
          </View>

          <View class="w-full bg-zinc-300" style={{ height: 1 }} />

          <View class="w-full flex-col gap-2 px-4">
            <View class="w-full flex-row justify-between items-center">
              <View class="flex-row gap-2">
                <PillButton
                  label={lifePlaying() ? "PAUSE" : "PLAY"}
                  active={lifePlaying()}
                  onPress={() => {
                    const next = !lifePlaying();
                    setLifePlaying(next);
                    sendRequest(`life.play ${next ? 1 : 0}`);
                  }}
                />
                <PillButton
                  label="STEP"
                  onPress={() => {
                    setLifePlaying(false);
                    sendRequest("life.step");
                  }}
                />
                <PillButton
                  label={lifeTrails() ? "INK TRAIL ON" : "INK TRAIL OFF"}
                  active={lifeTrails()}
                  onPress={() => {
                    const next = !lifeTrails();
                    setLifeTrails(next);
                    sendRequest(`life.trails ${next ? 1 : 0}`);
                  }}
                />
              </View>

              <View class="flex-row items-center gap-1.5">
                <Text class="text-xs text-black font-bold">HZ</Text>
                {[1, 3, 6].map((hz) => (
                  <PillButton
                    label={`${hz}`}
                    compact
                    active={lifeSpeed() === hz}
                    onPress={() => {
                      setLifeSpeed(hz);
                      sendRequest(`life.speed ${hz}`);
                    }}
                  />
                ))}
              </View>
            </View>

            <View class="w-full flex-row justify-between items-center">
              <View class="flex-row gap-1.5">
                {[
                  { id: 0, label: "GLIDER GUN" },
                  { id: 1, label: "PULSAR" },
                  { id: 2, label: "ACORN" },
                  { id: 3, label: "SOUP" },
                ].map((p) => (
                  <PillButton
                    label={p.label}
                    compact
                    active={lifePreset() === p.id}
                    onPress={() => {
                      setLifePreset(p.id);
                      sendRequest(`life.preset ${p.id}`);
                    }}
                  />
                ))}
                <PillButton
                  label="CLEAR"
                  compact
                  onPress={() => sendRequest("life.clear")}
                />
              </View>
              <Text class="text-xs text-black font-bold">
                G{lifeGen()} · P{lifePop()}
              </Text>
            </View>
          </View>
        </View>
      </Show>

      {/* ---- Mode 2: BISTABLE DESK CLOCK & POMODORO ---- */}
      <Show when={tab() === "clock"}>
        <View class="w-full flex-1 flex-col items-center justify-between px-6 py-5 bg-white">
          <View class="w-full flex-row justify-between items-center">
            <View class="flex-col">
              <Text class="text-4xl text-black font-bold">{clockTime()}</Text>
              <Text class="text-sm text-zinc-700 font-bold">{clockDate()}</Text>
            </View>
            <View class="flex-col items-end gap-1">
              <Text class="text-xs text-zinc-600 font-bold">BISTABLE PAPER CLOCK</Text>
              <Text class="text-xs text-black font-bold">
                PANEL {panelTempC()}C · BAT {batteryLevel()}%
              </Text>
              <PillButton
                label={posterMode() ? "SHOW UI" : "CLEAN DESK"}
                compact
                onPress={togglePoster}
              />
            </View>
          </View>

          {/* Minimalist Braun Analog Dial + Pomodoro Arc */}
          <Show when={canvasHandle() >= 0}>
            <Image src="ink-canvas" style={{ width: 296, height: 296 }} />
          </Show>

          {/* Pomodoro Focus Block */}
          <Show when={!posterMode()}>
            <View class="w-full flex-col gap-3 p-4 rounded border-2 border-black bg-zinc-100">
              <View class="w-full flex-row justify-between items-center">
                <View class="flex-col">
                  <Text class="text-xs text-zinc-600 font-bold">POMODORO FOCUS TIMER</Text>
                  <Text class="text-2xl text-black font-bold">
                    {formatPomo(pomoRemaining())}
                  </Text>
                </View>
                <View class="flex-row gap-2">
                  <PillButton
                    label={pomoRunning() ? "PAUSE" : "START"}
                    active={pomoRunning()}
                    onPress={() => setPomoRunning((r) => !r)}
                  />
                  <PillButton
                    label="RESET"
                    onPress={() => {
                      setPomoRunning(false);
                      setPomoRemaining(pomoDuration());
                    }}
                  />
                </View>
              </View>

              <View class="w-full flex-row justify-between items-center">
                <View class="flex-row gap-2">
                  <PillButton
                    label="25m FOCUS"
                    compact
                    active={pomoDuration() === 25 * 60}
                    onPress={() => setPomoPreset(25)}
                  />
                  <PillButton
                    label="15m SPRINT"
                    compact
                    active={pomoDuration() === 15 * 60}
                    onPress={() => setPomoPreset(15)}
                  />
                  <PillButton
                    label="5m BREAK"
                    compact
                    active={pomoDuration() === 5 * 60}
                    onPress={() => setPomoPreset(5)}
                  />
                </View>
                <Text class="text-xs text-black font-bold">
                  SESSIONS: {"* ".repeat(pomoDone())}{"- ".repeat(4 - pomoDone())}
                </Text>
              </View>
            </View>
          </Show>

          {/* Rotating Paper Aphorism (tap to cycle with MTK hardware swipe!) */}
          <Focusable
            class="w-full flex-col items-center gap-1 py-3 px-4 rounded border-2 border-black bg-white active:bg-zinc-200"
            onPress={() => {
              sendRequest("eink.swipe left");
              setQuoteIdx((i) => (i + 1) % QUOTES.length);
            }}
          >
            <Text class="text-sm text-black font-bold">"{QUOTES[quoteIdx()]!.text}"</Text>
            <Text class="text-xs text-zinc-600">{QUOTES[quoteIdx()]!.author}</Text>
          </Focusable>
        </View>
      </Show>

      {/* ---- Mode 3: E-INK LAB (Waveform, Dithering, Frontlight & Telemetry) ---- */}
      <Show when={tab() === "lab"}>
        <View class="w-full flex-1 flex-col justify-between p-4 gap-3 bg-white">
          {/* Top Row: Optical Specimen + Waveform/Dither Controls */}
          <View class="w-full flex-row gap-4 items-start">
            <View
              class="border-2 border-black bg-white"
              style={{ width: 296, height: 296, paddingL: 2, paddingT: 2 }}
            >
              <Show when={canvasHandle() >= 0}>
                <Image src="ink-canvas" style={{ width: 292, height: 292 }} />
              </Show>
            </View>

            <View class="flex-1 flex-col gap-2.5">
              <View class="flex-col gap-1">
                <Text class="text-xs text-zinc-600 font-bold">OPTICAL SPECIMEN</Text>
                <View class="flex-row gap-1.5">
                  <PillButton
                    label="16-GRAY CHART"
                    compact
                    active={labSpecimen() === 0}
                    onPress={() => {
                      setLabSpecimen(0);
                      sendRequest("lab.specimen 0");
                    }}
                  />
                  <PillButton
                    label="MOIRE"
                    compact
                    active={labSpecimen() === 1}
                    onPress={() => {
                      setLabSpecimen(1);
                      sendRequest("lab.specimen 1");
                    }}
                  />
                </View>
              </View>

              <View class="flex-col gap-1">
                <Text class="text-xs text-zinc-600 font-bold">
                  DITHER ENGINE ({einkDither()})
                </Text>
                <View class="flex-row gap-1.5">
                  <PillButton
                    label="NONE"
                    compact
                    active={einkDither() === "NONE"}
                    onPress={() => {
                      sendRequest("eink.dither none");
                      scheduleLabMeasure(4);
                    }}
                  />
                  <PillButton
                    label="BAYER 4x4"
                    compact
                    active={einkDither() === "BAYER"}
                    onPress={() => {
                      sendRequest("eink.dither bayer");
                      scheduleLabMeasure(4);
                    }}
                  />
                  <PillButton
                    label="ATKINSON"
                    compact
                    active={einkDither() === "ATKINSON"}
                    onPress={() => {
                      sendRequest("eink.dither atkinson");
                      scheduleLabMeasure(4);
                    }}
                  />
                </View>
              </View>

              <View class="flex-col gap-1">
                <Text class="text-xs text-zinc-600 font-bold">
                  EPDC WAVEFORM ({einkMode()})
                </Text>
                <View class="flex-row flex-wrap gap-1.5">
                  {[
                    { id: "auto", label: "AUTO" },
                    { id: "a2", label: "A2" },
                    { id: "du", label: "DU" },
                    { id: "glr16", label: "GLR16" },
                    { id: "gc16", label: "GC16" },
                  ].map((wf) => (
                    <PillButton
                      label={wf.label}
                      compact
                      active={einkMode() === wf.label}
                      onPress={() => {
                        sendRequest(`eink.mode ${wf.id}`);
                        scheduleLabMeasure(4);
                      }}
                    />
                  ))}
                </View>
              </View>

              <View class="flex-col gap-1">
                <Text class="text-xs text-zinc-600 font-bold">MTK HARDWARE SWIPE</Text>
                <View class="flex-row gap-1.5">
                  <PillButton
                    label="SWIPE L"
                    compact
                    onPress={() => {
                      sendRequest("eink.swipe left");
                      sendRequest("eink.refresh partial");
                      scheduleLabMeasure(4);
                    }}
                  />
                  <PillButton
                    label="SWIPE R"
                    compact
                    onPress={() => {
                      sendRequest("eink.swipe right");
                      sendRequest("eink.refresh partial");
                      scheduleLabMeasure(4);
                    }}
                  />
                  <PillButton
                    label="GC16 FLASH"
                    compact
                    onPress={() => {
                      sendRequest("eink.refresh full");
                      scheduleLabMeasure(4);
                    }}
                  />
                </View>
              </View>
            </View>
          </View>

          {/* Dual-Tone Frontlight Mixer (fp9966 Cold + Amber) */}
          <View class="w-full flex-col gap-2.5 p-3.5 rounded border-2 border-black bg-zinc-100">
            <Text class="text-xs text-black font-bold">
              DUAL-TONE FRONTLIGHT (FP9966 · COLD + AMBER MIXER)
            </Text>

            <View class="w-full flex-row justify-between items-center">
              <Text class="text-xs text-black font-bold" style={{ width: 108 }}>
                BRIGHT {frontlight()}/24
              </Text>
              <MeterBar value={frontlight()} max={24} />
              <View class="flex-row gap-1.5">
                <PillButton label="-3" compact onPress={() => adjustFrontlight(-3)} />
                <PillButton label="+3" compact onPress={() => adjustFrontlight(3)} />
                <PillButton
                  label="OFF"
                  compact
                  onPress={() => sendRequest("frontlight 0")}
                />
              </View>
            </View>

            <View class="w-full flex-row justify-between items-center">
              <Text class="text-xs text-black font-bold" style={{ width: 108 }}>
                WARMTH {warmth()}/24
              </Text>
              <MeterBar value={warmth()} max={24} />
              <View class="flex-row gap-1.5">
                <PillButton label="-3" compact onPress={() => adjustWarmth(-3)} />
                <PillButton label="+3" compact onPress={() => adjustWarmth(3)} />
                <PillButton
                  label="MAX"
                  compact
                  onPress={() => sendRequest("warmth 24")}
                />
              </View>
            </View>
          </View>

          {/* Live KPW5 Hardware Telemetry */}
          <View class="w-full flex-col gap-1.5 p-3.5 rounded border-2 border-black bg-white">
            <Text class="text-xs text-black font-bold">
              KINDLE PAPERWHITE 5 · LIVE HARDWARE TELEMETRY (MT8110 + HWTCON_V2)
            </Text>
            <View class="w-full flex-row justify-between">
              <Text class="text-xs text-zinc-700">
                PANEL: {shortWaveform()}
              </Text>
              <Text class="text-xs text-black font-bold">
                TEMP {panelTempC()}C · VCOM {panelVcomMv()} mV
              </Text>
            </View>
            <View class="w-full flex-row justify-between">
              <Text class="text-xs text-zinc-700">
                REFRESHES: {labSample().refreshes} ({labSample().wf} · {labSample().ms} ms)
              </Text>
              <Text class="text-xs text-black font-bold">
                BAT {batteryLevel()}% · {batteryVoltageMv()} mV · {batteryCycles()} CYC
              </Text>
            </View>
            <View class="w-full flex-row justify-between">
              <Text class="text-xs text-zinc-700">
                TOUCH (pt_mt): {pointerDown() ? "DOWN" : "IDLE"} ({pointerX()}, {pointerY()})
              </Text>
              <Text class="text-xs text-black font-bold">
                PRESS {touchPressure()} · MAJOR {touchMajor()}
              </Text>
            </View>
          </View>
        </View>
      </Show>

      {/* ---- Bottom 3-Tab Editorial Navigation Bar (hidden in Clean Desk mode) ---- */}
      <Show when={!posterMode()}>
        <View class="w-full bg-black" style={{ height: 2 }} />
        <View class="w-full flex-row bg-white" style={{ height: 58 }}>
          {(
            [
              { id: "life", num: "01", label: "INK LIFE" },
              { id: "clock", num: "02", label: "DESK CLOCK" },
              { id: "lab", num: "03", label: "E-INK LAB" },
            ] as const
          ).map((item, idx) => (
            <Focusable
              class={
                tab() === item.id
                  ? "flex-1 h-full flex-col justify-center items-center bg-black"
                  : "flex-1 h-full flex-col justify-center items-center bg-white active:bg-zinc-200"
              }
              style={idx > 0 ? { borderColor: 0xff000000, borderWidth: 1 } : undefined}
              onPress={() => switchTab(item.id)}
            >
              <Text
                class={
                  tab() === item.id
                    ? "text-xs text-zinc-300 font-bold"
                    : "text-xs text-zinc-500 font-bold"
                }
              >
                {item.num}
              </Text>
              <Text
                class={
                  tab() === item.id
                    ? "text-sm text-white font-bold"
                    : "text-sm text-black font-bold"
                }
              >
                {item.label}
              </Text>
            </Focusable>
          ))}
        </View>
      </Show>
    </View>
  );
}

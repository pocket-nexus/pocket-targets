// Frame cost of the orb by dot count, on the board. Runs without touch: each
// phase mounts one orb, measures it and writes one line to the serial log
// through the `orb-bench-log` module. The phases repeat.
import { createSignal, Show } from "solid-js";
import { mount } from "@pocketjs/framework/solid";
import { Text, View } from "@pocketjs/framework/solid/components";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import type {} from "../../kits/esp-idf/bridge.ts"; // globalThis.pocketDevice
import type { NodeMirror } from "@pocketjs/framework/native-tree";
import { type PointAtlas, Points, setPoints } from "@pocketjs/framework/points";
import { createOrb, loadDots } from "./orb.ts";

const SETTLE_MS = 1500;
const MEASURE_MS = 8000;

interface Phase {
  dots: number;
  /** A finger that circles the orb, so every dot takes the pull branch. */
  finger: boolean;
}

const PHASES: readonly Phase[] = [
  { dots: 0, finger: false },
  { dots: 50, finger: false },
  { dots: 100, finger: false },
  { dots: 200, finger: false },
  { dots: 300, finger: false },
  { dots: 200, finger: true },
];

const log = (text: string) => globalThis.pocketDevice?.request(`bench ${text}`);

function Run(props: { phase: Phase; dots: PointAtlas; done: () => void }) {
  const { dots, finger } = props.phase;
  const orb = createOrb(dots, 233, 205, 150);
  const name = `dots=${orb.count} finger=${finger ? 1 : 0}`;
  let field: NodeMirror | undefined;
  let started = 0;
  let measuring = false;
  let frames = 0;
  let updateMs = 0;
  let pointsMs = 0;
  onFrame(() => {
    const t0 = Date.now();
    if (started === 0) {
      started = t0;
      log(`start ${name}`);
    }
    if (!measuring && t0 - started >= SETTLE_MS) {
      measuring = true;
      started = t0;
      log(`measure ${name}`);
    } else if (measuring && t0 - started >= MEASURE_MS) {
      const span = t0 - started;
      const per = (ms: number) => (ms / frames).toFixed(2);
      log(`result ${name} frames=${frames} fps=${((frames * 1000) / span).toFixed(1)} update_ms=${per(updateMs)} points_ms=${per(pointsMs)}`);
      props.done();
      return;
    }
    const angle = t0 / 700;
    orb.update(t0, finger, 233 + 90 * Math.cos(angle), 205 + 90 * Math.sin(angle));
    const t1 = Date.now();
    setPoints(field, props.dots, orb.words);
    const t2 = Date.now();
    if (measuring) {
      frames++;
      updateMs += t1 - t0;
      pointsMs += t2 - t1;
    }
  });
  return (
    <>
      <Points atlas={props.dots} ref={(node) => (field = node)} class="absolute left-0 top-0 w-full h-full text-white" />
      <Text class="absolute left-[133] top-[392] w-[200] h-[24] text-base text-center text-slate-400">{name}</Text>
    </>
  );
}

mount(() => {
  const [step, setStep] = createSignal(1);
  const dots = loadDots();
  return (
    <View class="relative w-full h-full bg-black overflow-hidden">
      <Show when={step()} keyed>
        {(n) => <Run phase={PHASES[(n - 1) % PHASES.length]!} dots={dots} done={() => setStep(n + 1)} />}
      </Show>
    </View>
  );
});

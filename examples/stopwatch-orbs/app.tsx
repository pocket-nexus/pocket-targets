import { createMemo, createSignal } from "solid-js";
import { BTN, touches } from "@pocketjs/framework/input";
import type { NodeMirror } from "@pocketjs/framework/native-tree";
import { Points, setPoints } from "@pocketjs/framework/points";
import { Text, View } from "@pocketjs/framework/solid/components";
import { onButtonPress, onFrame } from "@pocketjs/framework/solid/lifecycle";
import { dialPoints, markerAt, onRim } from "./dial.ts";
import { loadInk } from "./ink.ts";
import { ORB_STATES, type Orb } from "./orbs.ts";
import { createTouchField, scaleMarks } from "./touch-field.ts";

const CENTER_X = 233;
const CENTER_Y = 212;
/** Side of upstream's canvas on this screen; the spheres fill about 82% of it. */
const SIZE = 320;
const ENTRANCE_MS = 320;

/** `tour`: milliseconds per state for a run without a finger; 0 stays on a state. */
export function App(props: { tour?: number }) {
  const count = ORB_STATES.length;
  const ink = loadInk();
  const orbs: (Orb | undefined)[] = [];
  const field = createTouchField();
  const [selected, setSelected] = createSignal(0);
  const [dialing, setDialing] = createSignal(false);
  let marks: NodeMirror | undefined;
  let entered = 0;
  let last = 0;
  let owner: "none" | "dial" | "orb" = "none";

  const select = (index: number) => {
    if (index === selected()) return;
    entered = 0;
    setSelected(index);
  };
  onButtonPress(BTN.LEFT, () => select((selected() + count - 1) % count));
  onButtonPress(BTN.RIGHT, () => select((selected() + 1) % count));

  onFrame(() => {
    const finger = touches()[0];
    // A touch keeps the job it started with until it lifts.
    if (!finger) owner = "none";
    else if (owner === "none") owner = onRim(finger.x, finger.y) ? "dial" : "orb";
    setDialing(owner === "dial");
    if (finger && owner === "dial") select(markerAt(finger.x, finger.y, count, selected()));
    if (props.tour && entered !== 0 && last - entered >= props.tour) select((selected() + 1) % count);

    const index = selected();
    const state = ORB_STATES[index]!;
    const orb = (orbs[index] ??= state.create(CENTER_X, CENTER_Y, SIZE));
    const now = Date.now(); // after `create`, which takes tens of milliseconds the first time
    if (entered === 0) entered = now;
    const age = now - entered;
    const drawn = orb.frame((age / 1000) * state.speed);
    if (age < ENTRANCE_MS) {
      const left = 1 - age / ENTRANCE_MS;
      scaleMarks(orb.words, drawn, CENTER_X, CENTER_Y, 1 - 0.45 * left * left * left);
    }
    field.apply(orb.words, drawn, last === 0 ? 16 : Math.min(100, now - last), owner === "orb" ? finger : undefined);
    last = now;
    setPoints(marks, ink, orb.words, drawn);
  });

  const dial = createMemo(() => dialPoints(count, selected(), dialing()));
  return (
    <View class="relative w-full h-full bg-black overflow-hidden">
      <Points atlas={ink} ref={(node) => (marks = node)} class="absolute left-0 top-0 w-full h-full text-white" />
      <Points atlas={ink} points={dial()} class="absolute left-0 top-0 w-full h-full text-white" />
      <Text class="absolute left-[133] top-[374] w-[200] h-[28] text-xl text-center text-white">{ORB_STATES[selected()]!.name}</Text>
      <Text class="absolute left-[133] top-[402] w-[200] h-[18] text-xs text-center text-slate-500">{`${selected() + 1} / ${count}`}</Text>
    </View>
  );
}

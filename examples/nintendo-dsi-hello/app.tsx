import { createSignal, For } from "solid-js";
import { Text, View } from "@pocketjs/framework/components";
import { onFrame } from "@pocketjs/framework/lifecycle";
import { BTN } from "@pocketjs/framework/input";

// Button labels in the DSi's layout, one row each: D-pad, face buttons
// (positional, CIRCLE = printed A), shoulders and Select/Start.
const ROWS: readonly (readonly [string, number])[][] = [
  [["UP", BTN.UP], ["DOWN", BTN.DOWN], ["LEFT", BTN.LEFT], ["RIGHT", BTN.RIGHT]],
  [["CROSS", BTN.CROSS], ["CIRCLE", BTN.CIRCLE], ["SQUARE", BTN.SQUARE], ["TRIANGLE", BTN.TRIANGLE]],
  [["L", BTN.LTRIGGER], ["R", BTN.RTRIGGER]],
  [["SELECT", BTN.SELECT], ["START", BTN.START]],
];

export function App() {
  const [held, setHeld] = createSignal(0);
  onFrame((buttons) => setHeld(buttons));
  return (
    <View class="w-full h-full flex-col bg-slate-950 items-center justify-center gap-2">
      <Text class="text-sm text-white font-bold">PocketJS on the DSi</Text>
      <For each={ROWS}>
        {(row) => (
          <View class="flex-row gap-1">
            <For each={row}>
              {([label, mask]) => (
                <View class={held() & mask ? "w-14 h-8 rounded-md bg-blue-600 items-center justify-center" : "w-14 h-8 rounded-md bg-slate-800 items-center justify-center"}>
                  <Text class="text-xs text-white">{label}</Text>
                </View>
              )}
            </For>
          </View>
        )}
      </For>
    </View>
  );
}

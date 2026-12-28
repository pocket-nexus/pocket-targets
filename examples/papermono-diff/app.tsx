import { createSignal, For } from "solid-js";
import { Focusable, Text, View } from "@pocketjs/framework/solid/components";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import { BTN } from "@pocketjs/framework/input";
import { useDriver } from "../../drivers/runtime.ts";
import { epaper } from "../../targets/m5stack-papermono/drivers.ts";

const TRIPS = 8;
const STEPS = 10;
const LAST = TRIPS * 2 * STEPS;
const WIDTHS = [1, 2, 4, 8, 16];

function Track(props: { dark: boolean; offset: number }) {
  const ink = props.dark ? "#ffffff" : "#000000";
  const paper = props.dark ? "#000000" : "#ffffff";
  return (
    <View class="w-[432] h-[232] border-2 border-black flex-col p-5" style={{ bgColor: paper }}>
      <View class="flex-row items-center justify-between">
        <Text class="text-lg font-bold" style={{ textColor: ink }}>
          {props.dark ? "White on black" : "Black on white"}
        </Text>
        <Text class="text-base" style={{ textColor: ink }}>1 / 2 / 4 / 8 / 16 px</Text>
      </View>
      <View class="flex-1 flex-col justify-center">
        <View class="flex-row items-center gap-5" style={{ translateX: props.offset }}>
          <View class="w-[76] h-[76] rounded-full" style={{ bgColor: ink }} />
          <View class="flex-row items-center gap-2">
            <For each={WIDTHS}>
              {(width) => <View style={{ width, height: 76, bgColor: ink }} />}
            </For>
          </View>
        </View>
      </View>
      <View class="flex-row justify-between">
        <For each={WIDTHS}>
          {() => <View style={{ width: 2, height: 8, bgColor: ink }} />}
        </For>
      </View>
    </View>
  );
}

export function App() {
  const panel = useDriver(epaper);
  const [step, setStep] = createSignal(0);
  const [playing, setPlaying] = createSignal(true);
  const offset = () => 22 * (STEPS - Math.abs(STEPS - step() % (2 * STEPS)));
  let held = 0;
  // Allow the power-up clear and the first complete frame to finish.
  let ticks = 90;
  function replay() {
    setStep(0);
    setPlaying(true);
    ticks = 18;
  }
  function clean() {
    setPlaying(false);
    panel.clean();
  }
  function toggle() {
    if (step() === LAST) replay();
    else setPlaying((on) => !on);
  }

  onFrame((buttons: number) => {
    const pressed = buttons & ~held;
    held = buttons;
    if (pressed & BTN.CROSS) replay();
    if (pressed & BTN.CIRCLE) clean();
    if (!playing() || --ticks > 0) return;
    ticks = 10;
    setStep((n) => n + 1);
    if (step() === LAST) setPlaying(false);
  });

  return (
    <View class="w-full h-full flex-col justify-between p-6 bg-white">
      <View class="flex-col gap-2">
        <View class="flex-row justify-between items-center">
          <Text class="text-4xl font-bold text-black">Paper Mono</Text>
          <Text class="text-xl font-bold text-black">PocketJS</Text>
        </View>
        <View class="flex-row justify-between">
          <Text class="text-lg text-black">1 bpp   /   20 + 1 frames</Text>
          <Text class="text-lg font-bold text-black">{`Trip ${Math.min(TRIPS, 1 + Math.floor(step() / (2 * STEPS)))} / ${TRIPS}`}</Text>
        </View>
      </View>
      <View class="flex-col gap-3">
        <Track dark={false} offset={offset()} />
        <Track dark={true} offset={offset()} />
      </View>
      <View class="flex-col gap-3">
        <View class="flex-row gap-3">
          <Focusable class="flex-1 py-4 items-center justify-center rounded-xl bg-black" onPress={toggle}>
            <Text class="text-xl text-white font-bold">{step() === LAST ? "Replay" : playing() ? "Pause" : "Resume"}</Text>
          </Focusable>
          <Focusable class="flex-1 py-4 items-center justify-center rounded-xl border-2 border-black bg-white" onPress={clean}>
            <Text class="text-xl text-black font-bold">Clean</Text>
          </Focusable>
        </View>
        <View class="flex-row justify-between">
          <Text class="text-base text-black">KEY1   Replay</Text>
          <Text class="text-base text-black">KEY2   Clean</Text>
        </View>
      </View>
    </View>
  );
}

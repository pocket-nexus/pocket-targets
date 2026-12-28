import { createSignal, For } from "solid-js";
import { Focusable, Text, View } from "@pocketjs/framework/solid/components";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import { BTN } from "@pocketjs/framework/input";
import { std } from "../../drivers/index.ts";
import { useDriver } from "../../drivers/runtime.ts";
import { epaper } from "../../targets/m5stack-papermono/drivers.ts";

// The 16 tones of the panel. They develop when a block has been still for 0.3 s.
const GRAYS = Array.from({ length: 16 }, (_, level) => {
  const hex = (level * 17).toString(16).padStart(2, "0");
  return `#${hex}${hex}${hex}`;
});

const STAGE = { width: 428, height: 200 };
const BALL = 56;
const LIGHTS = [0, 20, 50, 100];
/** The ball stops by itself: every scan drives the panel. */
const MOVE_FRAMES = 30 * 60;

function Button(props: { label: string; onPress: () => void }) {
  return (
    <Focusable
      class="flex-1 flex-col items-center py-4 rounded-xl border-2 border-black bg-white active:bg-slate-300"
      onPress={props.onPress}
    >
      <Text class="text-lg text-black font-bold">{props.label}</Text>
    </Focusable>
  );
}

export function App() {
  const panel = useDriver(epaper);
  const light = useDriver(std.backlight);
  const [taps, setTaps] = createSignal(0);
  const [moving, setMoving] = createSignal(true);
  const [ball, setBall] = createSignal({ x: 20, y: 20 });
  const step = { x: 5, y: 3 };
  let held = 0;
  let left = MOVE_FRAMES;

  onFrame((buttons: number) => {
    const pressed = buttons & ~held;
    held = buttons;
    if (pressed & BTN.CROSS) setTaps((n) => n + 1);
    if (pressed & BTN.CIRCLE) panel.chart(60_000);
    if (!moving()) return;
    if (--left === 0) setMoving(false);
    const next = { x: ball().x + step.x, y: ball().y + step.y };
    if (next.x < 0 || next.x > STAGE.width - BALL) step.x = -step.x;
    if (next.y < 0 || next.y > STAGE.height - BALL) step.y = -step.y;
    setBall({ x: ball().x + step.x, y: ball().y + step.y });
  });

  const toggle = () => {
    left = MOVE_FRAMES;
    setMoving((on) => !on);
  };

  const nextLight = () => {
    const at = LIGHTS.findIndex((level) => level >= light.level());
    light.setLevel(LIGHTS[(at + 1) % LIGHTS.length]!, true);
  };

  return (
    <View class="w-full h-full flex-col justify-between p-6 bg-white">
      <View class="flex-col gap-1">
        <Text class="text-4xl text-black font-bold">PaperMono</Text>
        <View class="flex-row justify-between">
          <Text class="text-base text-black">480 × 800, 16 tones</Text>
          <Text class="text-base text-black font-bold">{`${panel.rate()} scans/s`}</Text>
        </View>
        <Text class="text-base text-[#777777]">Gray text is black or white until it is still.</Text>
      </View>

      <View class="flex-row flex-wrap w-[432]">
        <For each={GRAYS}>{(color) => <View style={{ width: 54, height: 48, bgColor: color }} />}</For>
      </View>

      <View class="w-[432] h-[204] border-2 border-black bg-white">
        <View
          class="w-[56] h-[56] rounded-full bg-black"
          style={{ translateX: ball().x, translateY: ball().y }}
        />
      </View>

      <View class="flex-col gap-1 rounded-xl bg-black p-4">
        <Text class="text-xl text-white font-bold">{`${taps()} taps`}</Text>
        <Text class="text-base text-[#cccccc]">KEY1 taps, KEY2 shows the gray chart.</Text>
      </View>

      <View class="flex-col gap-3">
        <View class="flex-row gap-3">
          <Button label="Tap" onPress={() => setTaps((n) => n + 1)} />
          <Button label={moving() ? "Stop" : "Move"} onPress={toggle} />
        </View>
        <View class="flex-row gap-3">
          <Button label={`Light ${light.level()}%`} onPress={nextLight} />
          <Button label="Clean" onPress={() => panel.clean()} />
        </View>
      </View>
    </View>
  );
}

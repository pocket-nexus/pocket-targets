// Every hardware access goes through driver interfaces; nothing here names
// the board, its pins or its SDK.
import { createSignal } from "solid-js";
import { Focusable, Text, View } from "@pocketjs/framework/solid/components";
import { std } from "../../drivers/index.ts";
import { useDriver } from "../../drivers/runtime.ts";

const LEVELS = [20, 60, 100] as const;

export function App() {
  const battery = useDriver(std.battery);
  const backlight = useDriver(std.backlight);
  const tone = useDriver(std.tone);
  const key = useDriver(std.button, { name: "key" });
  const [clicks, setClicks] = createSignal(0);

  key.on("click", () => {
    setClicks((n) => n + 1);
    tone.play(1760, 30);
  });

  const nextLevel = () => {
    const current = LEVELS.indexOf(backlight.level() as (typeof LEVELS)[number]);
    backlight.setLevel(LEVELS[(current + 1) % LEVELS.length]!, true);
    tone.play(880, 40);
  };

  return (
    <View class="w-full h-full flex-col items-center justify-center gap-4 bg-slate-950">
      <Text class="text-sm text-slate-400">
        {battery.available() ? `${battery.provider()} drivers` : "no battery driver"}
      </Text>
      <Text class="text-4xl text-white font-bold">{battery.level()}%</Text>
      <Text class="text-sm text-slate-300">
        {battery.external() ? "USB power" : `${battery.voltageMv()} mV`}
      </Text>
      <Focusable class="px-6 py-3 rounded-xl bg-blue-600 active:bg-blue-400" onPress={nextLevel}>
        <Text class="text-base text-white font-bold">Backlight {backlight.level()}%</Text>
      </Focusable>
      <Text class="text-xs text-slate-500">key clicks: {clicks()}</Text>
    </View>
  );
}

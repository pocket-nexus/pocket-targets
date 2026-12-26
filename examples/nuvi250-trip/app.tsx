import { Text, View } from "@pocketjs/framework/solid/components";
import { onMount } from "@pocketjs/framework/solid/lifecycle";
import { average, bar, close, distance, duration, fastest, hasFix, record, reset, speed } from "./app";

export default function App() {
  onMount(record);
  return (
    <View class="w-full h-full bg-slate-950">
      <Text class="absolute left-[12] top-[8] text-5xl font-bold text-white">{speed()}</Text>
      <Text class="absolute left-[14] top-[76] text-sm text-slate-400">km/h</Text>
      <Text class={hasFix() ? "absolute left-[60] top-[76] text-sm text-emerald-500" : "absolute left-[60] top-[76] text-sm text-amber-500"}>{hasFix() ? "GPS" : "Waiting for GPS"}</Text>
      <View class="absolute right-[8] top-[8] w-[80] h-[40] items-center justify-center rounded-lg bg-red-600 active:bg-red-700" focusable onPress={close}>
        <Text class="text-sm font-bold text-white">Close</Text>
      </View>
      <View class="absolute right-[8] top-[54] w-[80] h-[40] items-center justify-center rounded-lg bg-blue-600 active:bg-blue-700" focusable onPress={reset}>
        <Text class="text-sm font-bold text-white">Reset</Text>
      </View>

      <View class="absolute left-[8] top-[102] w-[304] h-[8] rounded-[4] bg-slate-800" />
      <View class="absolute left-[8] top-[102] h-[8] rounded-[4] bg-gradient-to-r from-blue-500 to-cyan-500" style={{ width: bar() }} />

      <View class="absolute left-[8] top-[118] w-[148] h-[54] flex-col justify-center px-3 rounded-lg bg-slate-800">
        <Text class="text-xs text-slate-400">Distance</Text>
        <Text class="text-lg font-bold text-white">{distance()}</Text>
      </View>
      <View class="absolute left-[164] top-[118] w-[148] h-[54] flex-col justify-center px-3 rounded-lg bg-slate-800">
        <Text class="text-xs text-slate-400">Time moving</Text>
        <Text class="text-lg font-bold text-white">{duration()}</Text>
      </View>
      <View class="absolute left-[8] top-[178] w-[148] h-[54] flex-col justify-center px-3 rounded-lg bg-slate-800">
        <Text class="text-xs text-slate-400">Average</Text>
        <Text class="text-lg font-bold text-white">{average()}</Text>
      </View>
      <View class="absolute left-[164] top-[178] w-[148] h-[54] flex-col justify-center px-3 rounded-lg bg-slate-800">
        <Text class="text-xs text-slate-400">Top speed</Text>
        <Text class="text-lg font-bold text-white">{fastest()}</Text>
      </View>
    </View>
  );
}

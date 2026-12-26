import { Text, View } from "@pocketjs/framework/solid/components";
import { brightness, close, date, dim, gpsText, hasFix, satellites, tap, taps, time, uptime } from "./app";

export default function App() {
  return (
    <View class="w-full h-full bg-slate-950">
      <Text class="absolute left-[14] top-[8] text-4xl font-bold text-white">{time()}</Text>
      <Text class="absolute left-[16] top-[54] text-sm text-slate-400">{date()}</Text>
      <View class="absolute right-[8] top-[8] w-[72] h-[40] items-center justify-center rounded-lg bg-red-600 active:bg-red-700" focusable onPress={close}>
        <Text class="text-sm font-bold text-white">Close</Text>
      </View>

      <View class="absolute left-[8] top-[82] w-[148] h-[62] flex-col justify-center px-3 rounded-lg bg-slate-800">
        <Text class="text-xs text-slate-400">GPS, {satellites()} satellites</Text>
        <Text class={hasFix() ? "text-lg font-bold text-emerald-500" : "text-lg font-bold text-amber-500"}>{gpsText()}</Text>
      </View>
      <View class="absolute left-[164] top-[82] w-[148] h-[62] flex-col justify-center px-3 rounded-lg bg-slate-800 active:bg-slate-700" focusable onPress={tap}>
        <Text class="text-xs text-slate-400">Running, {taps()} taps</Text>
        <Text class="text-lg font-bold text-white">{uptime()} s</Text>
      </View>

      <View class="absolute left-[8] top-[152] w-[304] h-[80] rounded-lg bg-slate-800">
        <Text class="absolute left-[92] top-[14] text-xs text-slate-400">Brightness {brightness()}%</Text>
        <View class="absolute left-[92] top-[42] w-[120] h-[10] rounded-[5] bg-slate-700" />
        <View class="absolute left-[92] top-[42] h-[10] rounded-[5] bg-gradient-to-r from-blue-500 to-cyan-500" style={{ width: brightness() + 20 }} />
        <View class="absolute left-[10] top-[10] w-[68] h-[60] items-center justify-center rounded-lg bg-blue-600 active:bg-blue-700" focusable onPress={() => dim(-10)}>
          <Text class="text-2xl font-bold text-white">-</Text>
        </View>
        <View class="absolute right-[10] top-[10] w-[68] h-[60] items-center justify-center rounded-lg bg-blue-600 active:bg-blue-700" focusable onPress={() => dim(10)}>
          <Text class="text-2xl font-bold text-white">+</Text>
        </View>
      </View>
    </View>
  );
}

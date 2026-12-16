import { createSignal } from "solid-js";
import { Text, View } from "@pocketjs/framework/solid/components";

const ACCENT_NAMES = ["Cobalt", "Emerald", "Amber", "Rose"] as const;

export function App() {
  const [count, setCount] = createSignal(0);
  const [accentIndex, setAccentIndex] = createSignal(0);

  return (
    <View class="w-full h-full flex-col justify-between p-6 bg-slate-950">
      <View class="flex-row justify-between items-center">
        <View class="flex-col gap-1">
          <Text class="text-2xl text-white font-bold">M5Stack Tab5</Text>
          <Text class="text-sm text-slate-400">
            PocketJS Generic Board Runtime · 1280×720 PPA · XIP pocket_app
          </Text>
        </View>
        <View
          class={
            accentIndex() === 0
              ? "px-3 py-1.5 rounded-xl bg-blue-600"
              : accentIndex() === 1
                ? "px-3 py-1.5 rounded-xl bg-emerald-600"
                : accentIndex() === 2
                  ? "px-3 py-1.5 rounded-xl bg-amber-600"
                  : "px-3 py-1.5 rounded-xl bg-rose-600"
          }
        >
          <Text class="text-xs text-white font-bold">
            {ACCENT_NAMES[accentIndex()]}
          </Text>
        </View>
      </View>

      <View class="flex-row gap-4 items-center justify-center">
        <View
          class={
            accentIndex() === 0
              ? "px-6 py-4 rounded-xl bg-blue-600"
              : accentIndex() === 1
                ? "px-6 py-4 rounded-xl bg-emerald-600"
                : accentIndex() === 2
                  ? "px-6 py-4 rounded-xl bg-amber-600"
                  : "px-6 py-4 rounded-xl bg-rose-600"
          }
          onPress={() => setCount((n) => n + 1)}
        >
          <Text class="text-xl text-white font-bold">Tap Count: {count()}</Text>
        </View>
        <View
          class="px-5 py-4 rounded-xl bg-slate-800"
          onPress={() => setAccentIndex((i) => (i + 1) % ACCENT_NAMES.length)}
        >
          <Text class="text-base text-slate-100 font-bold">Switch Accent</Text>
        </View>
        <View
          class="px-5 py-4 rounded-xl bg-slate-900"
          onPress={() => setCount(0)}
        >
          <Text class="text-base text-slate-400 font-bold">Reset</Text>
        </View>
      </View>

      <Text class="text-xs text-slate-500">
        Zero-SDK repack: pocket +m5stack-tab5 pack --deploy -- --app-only
      </Text>
    </View>
  );
}

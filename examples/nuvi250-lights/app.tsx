import { For, Text, View } from "@pocketjs/framework/solid/components";
import { onMount } from "@pocketjs/framework/solid/lifecycle";
import { close, deal, lights, solved, start, tap, taps } from "./app";

/** Lights Out: a tap switches a light and its neighbours. Switch all of them off. */
export default function App() {
  onMount(start);
  return (
    <View class="w-full h-full bg-slate-950">
      <View class="absolute left-[8] top-[7] w-[226] h-[226] flex-row flex-wrap gap-1">
        <For each={lights()} by={(light) => light.id}>
          {(light) => (
            <View
              class={light().on ? "w-[42] h-[42] rounded-lg bg-amber-400 active:bg-amber-500" : "w-[42] h-[42] rounded-lg bg-slate-800 active:bg-slate-700"}
              focusable
              onPress={() => tap(light().id)}
            />
          )}
        </For>
      </View>

      <Text class="absolute left-[244] top-[8] text-4xl font-bold text-white">{taps()}</Text>
      <Text class="absolute left-[244] top-[52] text-sm text-slate-400">taps</Text>
      <Text class="absolute left-[244] top-[84] text-sm font-bold text-emerald-500">{solved() ? "Solved!" : ""}</Text>
      <View class="absolute left-[244] top-[137] w-[68] h-[44] items-center justify-center rounded-lg bg-blue-600 active:bg-blue-700" focusable onPress={deal}>
        <Text class="text-sm font-bold text-white">New</Text>
      </View>
      <View class="absolute left-[244] top-[189] w-[68] h-[44] items-center justify-center rounded-lg bg-red-600 active:bg-red-700" focusable onPress={close}>
        <Text class="text-sm font-bold text-white">Close</Text>
      </View>
    </View>
  );
}

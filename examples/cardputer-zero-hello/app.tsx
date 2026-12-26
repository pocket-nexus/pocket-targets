import { createSignal, For } from "solid-js";
import { Focusable, Text, View } from "@pocketjs/framework/solid/components";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import { touches } from "@pocketjs/framework/input";

const FINGERS = [0, 1, 2, 3, 4] as const;

export function App() {
  const [count, setCount] = createSignal(0);
  const [contacts, setContacts] = createSignal<readonly string[]>(FINGERS.map(() => "-"));

  onFrame(() => {
    const active = touches();
    const next = FINGERS.map((slot) => {
      const contact = active[slot];
      return contact ? `${Math.round(contact.x)}, ${Math.round(contact.y)}` : "-";
    });
    if (next.some((text, slot) => text !== contacts()[slot])) setContacts(next);
  });

  return (
    <View class="w-full h-full flex-col justify-between p-6 bg-slate-950">
      <View class="flex-col gap-1">
        <Text class="text-2xl text-white font-bold">CardputerZero</Text>
        <Text class="text-sm text-slate-400">HDMI 720x1280, GLES 2 on KMS</Text>
      </View>
      <View class="flex-col gap-2">
        <For each={FINGERS}>
          {(slot) => (
            <View class="flex-row justify-between px-4 py-3 rounded-xl bg-slate-900">
              <Text class="text-base text-slate-400">Contact {slot + 1}</Text>
              <Text class="text-base text-white">{contacts()[slot]}</Text>
            </View>
          )}
        </For>
      </View>
      <View class="flex-row gap-3">
        <Focusable class="px-6 py-4 rounded-xl bg-blue-600 active:bg-blue-400" onPress={() => setCount((n) => n + 1)}>
          <Text class="text-xl text-white font-bold">Taps: {count()}</Text>
        </Focusable>
        <Focusable class="px-6 py-4 rounded-xl bg-slate-800 active:bg-slate-600" onPress={() => setCount(0)}>
          <Text class="text-xl text-slate-100 font-bold">Reset</Text>
        </Focusable>
      </View>
    </View>
  );
}

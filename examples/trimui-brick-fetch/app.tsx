import { createSignal, For } from "solid-js";
import { Text, View } from "@pocketjs/framework/components";
import { onFrame } from "@pocketjs/framework/lifecycle";
import { BTN } from "@pocketjs/framework/input";
import { worker } from "@pocketjs/framework/worker/channels";

/** `Text` draws one line; a row of words wraps. */
function Words(props: { text: string; class: string }) {
  return (
    <View class="w-full flex-row flex-wrap justify-center gap-1">
      <For each={props.text.split(" ")}>{(word) => <Text class={props.class}>{word}</Text>}</For>
    </View>
  );
}

export function App() {
  const [story, setStory] = createSignal<{ title?: string; detail?: string; error?: string }>({});
  const stories = worker.channel("story");
  const reload = worker.channel("reload");
  let previous = 0;
  let json = "";
  onFrame((buttons) => {
    for (const record of stories.observe()) {
      const next = String.fromCharCode(...record.copy());
      if (next !== json) setStory(JSON.parse((json = next)));
    }
    // CIRCLE is the button printed A. A full ring drops the press.
    if (buttons & ~previous & BTN.CIRCLE) reload.publish(Uint8Array.of(1));
    previous = buttons;
  });
  return (
    <View class="w-full h-full flex-col bg-slate-950 items-center justify-center gap-4 p-6">
      <Text class="text-sm text-slate-400">Top story on Hacker News</Text>
      <Words class="text-lg text-white font-bold" text={story().error ? "Could not load" : story().title ?? "Loading..."} />
      <Words class="text-sm text-slate-400" text={story().error ?? story().detail ?? ""} />
      <Text class="text-sm text-slate-400">A reloads. Menu quits.</Text>
    </View>
  );
}

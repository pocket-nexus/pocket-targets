import type { NodeMirror } from "@pocketjs/framework/native-tree";
import { touches } from "@pocketjs/framework/input";
import { Text, View } from "@pocketjs/framework/solid/components";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import { Points, setPoints } from "@pocketjs/framework/points";
import { createOrb, loadDots } from "./orb.ts";

const DOTS = 200;

export function App() {
  const dots = loadDots();
  const orb = createOrb(DOTS, 233, 205, 150);
  let field: NodeMirror | undefined;
  onFrame(() => {
    const finger = touches()[0];
    orb.update(Date.now(), finger !== undefined, finger?.x ?? 0, finger?.y ?? 0);
    setPoints(field, dots, orb.words);
  });
  return (
    <View class="relative w-full h-full bg-black overflow-hidden">
      <Points atlas={dots} ref={(node) => (field = node)} class="absolute left-0 top-0 w-full h-full text-white" />
      <Text class="absolute left-[133] top-[392] w-[200] h-[24] text-base text-center text-slate-400">Thinking…</Text>
    </View>
  );
}

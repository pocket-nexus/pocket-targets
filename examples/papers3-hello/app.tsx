import { createSignal, For } from "solid-js";
import { Focusable, Text, View } from "@pocketjs/framework/solid/components";
import { onFrame } from "@pocketjs/framework/solid/lifecycle";
import { std } from "../../drivers/index.ts";
import { useDriver } from "../../drivers/runtime.ts";
import { epaper } from "../../targets/m5stack-papers3/drivers.ts";

const GRAYS = Array.from({ length: 16 }, (_, level) => {
  const hex = (level * 17).toString(16).padStart(2, "0");
  return `#${hex}${hex}${hex}`;
});

const STAGE_W = 492;
const STAGE_H = 190;
const BALL = 52;
const MOVE_FRAMES = 30 * 60;

function ActionButton(props: { label: string; onPress: () => void }) {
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
  const battery = useDriver(std.battery);
  const imu = useDriver(std.imu);
  const tone = useDriver(std.tone);

  const [count, setCount] = createSignal(0);
  const [imuOn, setImuOn] = createSignal(false);
  const [moving, setMoving] = createSignal(true);
  const [ball, setBall] = createSignal({ x: 24, y: 24 });
  const step = { x: 6, y: 4 };
  let left = MOVE_FRAMES;

  onFrame(() => {
    if (!moving()) return;
    if (--left === 0) setMoving(false);
    const next = { x: ball().x + step.x, y: ball().y + step.y };
    if (next.x < 0 || next.x > STAGE_W - BALL) step.x = -step.x;
    if (next.y < 0 || next.y > STAGE_H - BALL) step.y = -step.y;
    setBall({ x: ball().x + step.x, y: ball().y + step.y });
  });

  const toggleMove = () => {
    left = MOVE_FRAMES;
    setMoving((on) => !on);
  };

  const toggleImu = () => {
    const next = !imuOn();
    setImuOn(next);
    imu.setRate(next ? 4 : 0);
  };

  const toggleMode = () => {
    panel.setMode(panel.mode() === 1 ? 0 : 1);
  };

  const imuLine = () => {
    if (!imuOn()) return "IMU: off (tap IMU to sample at 4 Hz)";
    const a = imu.accel();
    if (!a || a.length < 3) return "IMU: waiting...";
    return `Accel: ${a[0].toFixed(2)}, ${a[1].toFixed(2)}, ${a[2].toFixed(2)} g`;
  };

  return (
    <View class="w-full h-full flex-col justify-between bg-white p-6">
      <View class="flex-col gap-2">
        <View class="flex-row items-center justify-between pb-2">
          <Text class="text-2xl font-bold text-black">PaperS3 Fast EPD</Text>
          <Text class="text-lg text-black">
            {`${battery.level()}% (${battery.voltageMv()} mV)`}
          </Text>
        </View>
        <View class="w-full h-[2] bg-black" />

        <View class="flex-row justify-between pt-1">
          <Text class="text-base text-slate-700">
            {`Mode: ${panel.mode() === 1 ? "1bpp fast" : "4bpp gray"}`}
          </Text>
          <Text class="text-base font-bold text-black">
            {`${panel.scanRate()} scans/s (${(panel.scanUs() / 1000).toFixed(1)} ms)`}
          </Text>
        </View>

        <View class="flex-row w-full h-12 border-2 border-black mt-1">
          <For each={GRAYS}>
            {(hex) => <View class="flex-1 h-full" style={{ bgColor: hex }} />}
          </For>
        </View>
      </View>

      <View class="w-[492] h-[190] border-2 border-black bg-white">
        <View
          class="w-[52] h-[52] rounded-full bg-black"
          style={{ translateX: ball().x, translateY: ball().y }}
        />
      </View>

      <View class="flex-col items-center gap-3 py-4 rounded-xl border-2 border-black bg-slate-100">
        <Text class="text-4xl font-bold text-black">{String(count())}</Text>
        <View class="flex-row gap-3 w-full px-5">
          <ActionButton label="-1" onPress={() => setCount((n) => n - 1)} />
          <ActionButton label={moving() ? "Stop" : "Move"} onPress={toggleMove} />
          <ActionButton label="+1" onPress={() => setCount((n) => n + 1)} />
        </View>
      </View>

      <View class="flex-col gap-3">
        <Text class="text-base text-black">{imuLine()}</Text>

        <View class="flex-row gap-3">
          <ActionButton label="Full Gray" onPress={() => panel.fullRefresh()} />
          <ActionButton label="Clean" onPress={() => panel.clean()} />
          <ActionButton
            label={panel.mode() === 1 ? "4bpp Mode" : "1bpp Mode"}
            onPress={toggleMode}
          />
        </View>

        <View class="flex-row gap-3">
          <ActionButton label="Beep" onPress={() => tone.play(2000, 120)} />
          <ActionButton
            label={imuOn() ? "IMU: ON" : "IMU: OFF"}
            onPress={toggleImu}
          />
        </View>
      </View>
    </View>
  );
}

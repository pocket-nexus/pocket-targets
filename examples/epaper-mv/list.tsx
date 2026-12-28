// What stays after the film: the chip and PocketJS in a list that follows a finger.
import { jump } from "@pocketjs/framework/animation";
import { createGesture } from "@pocketjs/framework/gesture";
import { createScroller } from "@pocketjs/framework/kinetics";
import type { NodeMirror } from "@pocketjs/framework/solid";
import { Text, View } from "@pocketjs/framework/solid/components";
import { setScrollInterval } from "../../targets/sifli-sf32lb57-epd-gyd7n6/controls.ts";
import { Item, hide, keep, show } from "./item.tsx";

type Row = readonly [title: string, note: string];
/** The SF32LB57GYD7N6, from SiFli's part guide and block diagram (DS5702 V0.2.3). */
const CHIP: readonly Row[] = [
  ["高性能大核", "双核 240Mhz Cortex-M33"],
  ["低功耗小核", "24 MHz"],
  ["592 KB", "片上高速 SRAM"],
  ["16 + 16 MB", "SiP PSRAM + NOR Flash"],
  ["2.5D GPU", "旋转、缩放、多层叠加"],
  ["EPD 并口", "墨水屏专用 8/16 位并口"],
  ["蓝牙 6.3", "经典、低功耗双模"],
  ["USB 2.0 FS", "全速 USB 接口，支持主机和设备模式"],
  ["58 个 GPIO", "8×8 毫米封装"],
];
/** From the PocketJS README. */
const POCKET: readonly Row[] = [
  ["TypeScript", "用 SolidJS/Vue 写UI"],
  ["没有浏览器", "不带 DOM、WebView"],
  ["Rust 内核", "排版和绘制"],
  ["Tailwind", "编译期样式表"],
  ["原生动画", "无需每帧都跑 JS"],
  ["逐帧可重放", "同样输入，同样画面"],
];
const ROWS = [...CHIP, ...POCKET];

const TOP = 80;
const HEIGHT = 608 - TOP;
/** Rows are short and far apart: only the blocks around text are redrawn. */
const ROW = 112;
/** At the end the last four rows fill the list, so a row is at the top there too. */
const END = (ROWS.length - 4) * ROW;
/** Frames between two rows that appear. */
const EVERY = 6;

export interface List {
  open(): void;
  close(): void;
  /** Once per frame. */
  step(): void;
}

export function FactList(props: { ref: (list: List) => void }) {
  let canvas!: NodeMirror;
  let chip!: NodeMirror;
  let pocket!: NodeMirror;
  const parts: NodeMirror[] = [];
  /** Frames since `open`; undefined while closed. */
  let age: number | undefined;
  let placed = -1;
  const scroller = createScroller({
    max: () => END,
    extent: () => HEIGHT,
    // A row stops at the top: the text rests where it is easiest to read.
    snap: (rest) => Math.round(rest / ROW) * ROW,
  });
  const place = () => {
    const offset = Math.round(scroller.offset());
    if (offset === placed) return;
    placed = offset;
    jump(canvas, "translateY", -offset);
    // The heading names the part whose row is at the top.
    const [now, other] = offset < (CHIP.length - 0.5) * ROW ? [chip, pocket] : [pocket, chip];
    hide(other);
    show(now);
  };
  createGesture({
    axis: "y",
    onDown: () => { if (age !== undefined) scroller.stop(); },
    onPanStart: () => { if (age !== undefined) scroller.beginDrag(); },
    onPanMove: (contact) => { if (age !== undefined) scroller.drag(-contact.fdy); },
    onPanEnd: (contact) => { if (age !== undefined) scroller.endDrag(-contact.vy); },
  });
  props.ref({
    open() {
      setScrollInterval(33, { lightText: true });
      age = 0;
      placed = -1;
      scroller.scrollTo(0, { immediate: true });
      place();
    },
    close() {
      setScrollInterval(0);
      age = undefined;
      scroller.stop();
    },
    step() {
      if (age === undefined) return;
      if (age % EVERY === 0 && age / EVERY < parts.length) show(parts[age / EVERY]);
      ++age;
      scroller.step();
      place();
    },
  });
  return (
    <>
      <Item x={24} y={24} ref={(node) => { chip = node; }}><Text class="text-[28px] font-title text-black">SF32LB57</Text></Item>
      <Item x={24} y={24} ref={(node) => { pocket = node; }}><Text class="text-[28px] font-title text-black">PocketJS</Text></Item>
      <Item x={254} y={36} ref={keep(parts)}><Text class="text-[16px] font-note text-black">上下滑动</Text></Item>
      <Item x={24} y={72} w={294} h={4} color="#000000" ref={keep(parts)} />
      <View class="absolute overflow-hidden" style={{ insetL: 0, insetT: TOP, width: 320, height: HEIGHT }}>
        <View class="absolute left-0 top-0" ref={(node) => { canvas = node; }} style={{ width: 320, height: ROWS.length * ROW }}>
          {ROWS.map(([title, note], i) => (
            <Item x={24} y={i * ROW + 16} w={294} h={64} ref={keep(parts)}>
              <View class="flex-col">
                <Text class="text-[28px] font-title text-black">{title}</Text>
                <Text class="text-[16px] font-note text-black">{note}</Text>
              </View>
            </Item>
          ))}
        </View>
      </View>
    </>
  );
}

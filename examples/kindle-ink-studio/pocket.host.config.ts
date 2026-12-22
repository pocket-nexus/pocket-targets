import { defineHostConfig } from "@pocketjs/framework/host-config";
import { defineNativeModule } from "../../core/index.ts";
import {
  kindleKpw5,
  kindleKpw5Host,
  kindleKpw5Peripherals,
} from "../../targets/kindle-kpw5/index.ts";

const inkCanvasModule = defineNativeModule({
  id: "kindle-ink-canvas",
  root: import.meta.dir,
  depends: [kindleKpw5Host],
  description: "512x512 native E-Ink pixel canvas (Game of Life, Desk Clock Dial, Optical Lab)",
  kindle: {
    sources: ["native/ink_canvas.c"],
    includeDirs: ["native"],
  },
  hooks: {
    headers: ["ink_canvas.h"],
    init: "ink_canvas_init",
    onAppStart: "ink_canvas_on_app_start",
    beforeFrame: "ink_canvas_before_frame",
    beforePresent: "ink_canvas_before_present",
    onRequest: "ink_canvas_on_request",
  },
  bridge: {
    fields: ["canvasHandle", "lifeGen", "lifePop"],
  },
});

export default defineHostConfig({
  host: kindleKpw5.compose({
    modules: [kindleKpw5Peripherals, inkCanvasModule],
  }),
  app: {
    id: "dev.pocketjs.kindle.ink-atelier",
    title: "Ink Atelier",
    version: "0.1.0",
    entry: "main.tsx",
    output: "ink-atelier",
    framework: "solid",
    viewport: { fixed: { logical: [618, 824], presentation: "native" } },
    features: ["input.touch", "input.buttons", "text.glyphs.baked"],
    tickHz: 20,
  },
});

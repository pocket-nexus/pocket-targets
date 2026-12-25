import { mount } from "@pocketjs/framework/solid";
import { connectDrivers, provideJsDriver } from "../../drivers/runtime.ts";
import { std } from "../../drivers/index.ts";
import { App } from "./app.tsx";

// Fallback providers: they serve only when the firmware announces no native
// provider, as in a desktop preview. On the board the native ones win.
provideJsDriver(std.battery, (ctx) => {
  ctx.set("level", 100);
  ctx.set("external", true);
  return {};
});
provideJsDriver(std.backlight, (ctx) => ({
  setLevel: (level) => ctx.set("level", level),
}));

mount(() => {
  connectDrivers();
  return <App />;
});

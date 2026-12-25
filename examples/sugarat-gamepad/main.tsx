import { mount } from "@pocketjs/framework/solid";
import { connectDrivers } from "../../drivers/runtime.ts";
import { provideHostNetwork } from "../../drivers/websocket.ts";
import { App } from "./app.tsx";

// In a desktop preview the computer's WebSocket serves; on the badge the
// firmware's wifi and websocket providers do.
provideHostNetwork();

mount(() => {
  connectDrivers();
  return <App />;
});

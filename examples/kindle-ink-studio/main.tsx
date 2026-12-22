import { mount } from "@pocketjs/framework/solid";
import { connectDevice } from "../../kits/esp-idf/bridge.ts";
import { App } from "./app.tsx";
import { deviceHost } from "./device.ts";

mount(() => {
  connectDevice(deviceHost);
  return <App />;
});

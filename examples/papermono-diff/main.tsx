import { mount } from "@pocketjs/framework/solid";
import { connectDrivers } from "../../drivers/runtime.ts";
import { App } from "./app.tsx";

mount(() => {
  connectDrivers();
  return <App />;
});

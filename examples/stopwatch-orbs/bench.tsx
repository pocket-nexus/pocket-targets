// Every state for five seconds in turn, without a finger. The build logs one
// `pocket_prof` line per second, so five lines in a row belong to one state.
import { mount } from "@pocketjs/framework/solid";
import { App } from "./app.tsx";

mount(() => <App tour={5000} />);

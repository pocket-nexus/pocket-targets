// PocketBook e-readers, through the firmware's inkview library.
//
// One host binary serves every model: it reads the panel size at startup and
// centers the 480x272 @2x surface, scaled down when the panel is narrower.
import { createPocketBookTarget } from "../../kits/pocketbook/adapter.ts";

export const pocketBook = createPocketBookTarget({
  title: "PocketBook (inkview)",
  root: import.meta.dir,
  host: "pocket.host.json",
});

export default pocketBook;

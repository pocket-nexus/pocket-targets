// TrimUI Brick with NextUI. README.md holds the board's facts.
import { createNextUiTarget } from "../../kits/nextui/adapter.ts";

export const trimuiBrick = createNextUiTarget({
  id: "trimui-brick",
  title: "TrimUI Brick (NextUI)",
  root: import.meta.dir,
  host: "pocket.host.json",
  program: "host",
  rustTarget: "aarch64-unknown-linux-gnu",
  glibc: "2.33",
  platform: "tg5040",
});

export default trimuiBrick;

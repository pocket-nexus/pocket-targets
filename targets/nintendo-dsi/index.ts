// Nintendo DSi (ARM9, libnds). The DSi-only ROM runs PocketJS's runtime over the C SDK archive;
// kits/dsi builds it, and `pocket pack` writes applications into it. See README.md.
import { createDsiTarget } from "../../kits/dsi/index.ts";

export const nintendoDsi = createDsiTarget({
  id: "nintendo-dsi",
  title: "Nintendo DSi",
  root: import.meta.dir,
  host: "pocket.host.json",
});

export default nintendoDsi;

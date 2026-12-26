// M5Stack CardputerZero (Raspberry Pi CM0, Raspberry Pi OS) with a 720x1280
// touch panel on its HDMI output. README.md holds the board's facts.
import { createLinuxBoardTarget } from "../../kits/linux/adapter.ts";

export const m5stackCardputerZeroHdmi = createLinuxBoardTarget({
  id: "m5stack-cardputer-zero-hdmi",
  title: "M5Stack CardputerZero (HDMI touch panel)",
  root: import.meta.dir,
  host: "pocket.host.json",
  rustTarget: "aarch64-unknown-linux-gnu",
  glibc: "2.36",
  service: {
    user: "pi",
    groups: ["video", "render", "input", "netdev"],
    // Both hold the KMS card: the desktop, and the vendor service that starts
    // the desktop when HDMI is plugged in.
    conflicts: ["lightdm.service", "cardputerzero-hdmi-display.service"],
    after: ["lightdm.service", "cardputerzero-hdmi-display.service", "network.target"],
    // Raspberry Pi OS reserves 16 MiB. With 227 MiB of memory that reserve swaps
    // an idle program out, and the first touch waits 1 to 1.5 s for its pages.
    minFreeKbytes: 6144,
  },
});

export default m5stackCardputerZeroHdmi;

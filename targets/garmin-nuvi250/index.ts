// Garmin nüvi 250 with the `apps` patch of nuvi-kit. README.md holds the
// device's facts.
import { createNuviTarget } from "../../kits/nuvi/adapter.ts";

export const garminNuvi250 = createNuviTarget({
  id: "garmin-nuvi250",
  title: "Garmin nüvi 250",
  root: import.meta.dir,
  host: "pocket.host.json",
  program: "host",
  // The order of `enum` in host/host.c.
  fields: [
    "clock_year",
    "clock_month",
    "clock_day",
    "clock_hour",
    "clock_minute",
    "clock_second",
    "clock_uptime",
    "gps_fix",
    "gps_speed",
    "gps_satellites",
    "backlight_level",
  ],
});

export default garminNuvi250;

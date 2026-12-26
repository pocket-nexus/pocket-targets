// Driver interfaces: build-time definitions and the standard interface set.
// No @pocketjs/framework import; board `index.ts` files and host configs may
// import this module. The guest runtime is `@pocketjs/targets/drivers/runtime`.
export {
  DRIVER_REGISTRY_FIELD,
  defineDriverInterface,
  driverCapability,
  driverDefaultInstance,
  driverEventName,
  driverFieldName,
  driverRequestName,
  isDriverBinding,
  isDriverInterface,
  provideDriver,
  type DriverArg,
  type DriverArgKind,
  type DriverBinding,
  type DriverEventKind,
  type DriverInterface,
  type DriverInterfaceHeader,
  type DriverInterfaceSpec,
  type DriverValueKind,
} from "../core/driver.ts";
export * as std from "./std.ts";
export { standardDrivers } from "./std.ts";

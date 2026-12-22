// Reactive SolidJS bridge state for Ink Atelier on Kindle Paperwhite 5.
import { createSignal } from "solid-js";
import type { DeviceHost } from "../../kits/esp-idf/bridge.ts";

const pendingRequests: string[] = [];

export const [hostAttached, setHostAttached] = createSignal(false);
export const [canvasHandle, setCanvasHandle] = createSignal(-1);

// Power & EPDC telemetry
export const [batteryLevel, setBatteryLevel] = createSignal(100);
export const [batteryCharging, setBatteryCharging] = createSignal(false);
export const [batteryVoltageMv, setBatteryVoltageMv] = createSignal(0);
export const [batteryTempC, setBatteryTempC] = createSignal(24);
export const [batteryCycles, setBatteryCycles] = createSignal(0);

export const [panelTempC, setPanelTempC] = createSignal(23);
export const [panelVcomMv, setPanelVcomMv] = createSignal(-2274);
export const [panelWaveform, setPanelWaveform] = createSignal("ED068KC5C6");
export const [refreshCount, setRefreshCount] = createSignal(0);
export const [lastRefreshMs, setLastRefreshMs] = createSignal(0);
export const [lastWaveform, setLastWaveform] = createSignal("GC16");
export const [einkMode, setEinkMode] = createSignal("AUTO");
export const [einkDither, setEinkDither] = createSignal("BAYER");
export const [einkInverted, setEinkInverted] = createSignal(false);

// Dual-tone frontlight (0..24)
export const [frontlight, setFrontlight] = createSignal(0);
export const [warmth, setWarmth] = createSignal(0);

// Live touch & canvas metrics
export const [pointerX, setPointerX] = createSignal(0);
export const [pointerY, setPointerY] = createSignal(0);
export const [pointerDown, setPointerDown] = createSignal(false);
export const [touchPressure, setTouchPressure] = createSignal(0);
export const [touchMajor, setTouchMajor] = createSignal(0);

export const [lifeGen, setLifeGen] = createSignal(0);
export const [lifePop, setLifePop] = createSignal(0);

// Wall clock from Kindle Linux
export const [clockTime, setClockTime] = createSignal("--:--");
export const [clockDate, setClockDate] = createSignal("Kindle KPW5");
export const [clockHour, setClockHour] = createSignal(10);
export const [clockMinute, setClockMinute] = createSignal(10);
export const [clockSecond, setClockSecond] = createSignal(0);

export function sendRequest(command: string): void {
  pendingRequests.push(command);
}

export const deviceHost: DeviceHost = {
  hostNumber(name: string, value: number) {
    switch (name) {
      case "hostAttached":
        setHostAttached(value !== 0);
        break;
      case "canvasHandle":
        setCanvasHandle(Math.trunc(value));
        break;
      case "batteryLevel":
        setBatteryLevel(Math.round(value));
        break;
      case "batteryCharging":
        setBatteryCharging(value !== 0);
        break;
      case "batteryVoltageMv":
        setBatteryVoltageMv(Math.round(value));
        break;
      case "batteryTempC":
        setBatteryTempC(Math.round(value));
        break;
      case "batteryCycles":
        setBatteryCycles(Math.round(value));
        break;
      case "panelTempC":
        setPanelTempC(Math.round(value));
        break;
      case "panelVcomMv":
        setPanelVcomMv(Math.round(value));
        break;
      case "refreshCount":
        setRefreshCount(Math.round(value));
        break;
      case "lastRefreshMs":
        setLastRefreshMs(Math.round(value));
        break;
      case "einkInverted":
        setEinkInverted(value !== 0);
        break;
      case "frontlight":
        setFrontlight(Math.round(value));
        break;
      case "warmth":
        setWarmth(Math.round(value));
        break;
      case "pointerX":
        setPointerX(Math.round(value));
        break;
      case "pointerY":
        setPointerY(Math.round(value));
        break;
      case "pointerDown":
        setPointerDown(value !== 0);
        break;
      case "touchPressure":
        setTouchPressure(Math.round(value));
        break;
      case "touchMajor":
        setTouchMajor(Math.round(value));
        break;
      case "lifeGen":
        setLifeGen(Math.round(value));
        break;
      case "lifePop":
        setLifePop(Math.round(value));
        break;
      case "clockHour":
        setClockHour(Math.trunc(value));
        break;
      case "clockMinute":
        setClockMinute(Math.trunc(value));
        break;
      case "clockSecond":
        setClockSecond(Math.trunc(value));
        break;
    }
  },
  hostText(name: string, value: string) {
    switch (name) {
      case "panelWaveform":
        setPanelWaveform(value);
        break;
      case "lastWaveform":
        setLastWaveform(value);
        break;
      case "einkMode":
        setEinkMode(value);
        break;
      case "einkDither":
        setEinkDither(value);
        break;
      case "clockTime":
        setClockTime(value);
        break;
      case "clockDate":
        setClockDate(value);
        break;
    }
  },
  hostArray() {
    // No array telemetry used in this app.
  },
  hostEvent() {
    // Power-key clicks handled cleanly by host or ignored.
  },
  takeRequests(): string[] {
    if (pendingRequests.length === 0) return [];
    return pendingRequests.splice(0, pendingRequests.length);
  },
};

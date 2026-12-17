// Auto-generates a self-contained Cargo AOT workspace inside `<outdir>/aot-workspace/`
// so downstream apps and firmware repos never need to hand-maintain `aot/Cargo.toml`,
// `aot/build.rs`, or `aot/src/lib.rs` (`device_fields!` boilerplate).
import { existsSync, readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import {
  writeFileIfChanged,
  type BridgeEventBinding,
  type ResolvedBridgeSchema,
} from "../../core/index.ts";

const RUST_KIT_DIR = resolve(import.meta.dir, "rust");

function posixPath(p: string): string {
  return p.replace(/\\/g, "/");
}

export interface DiscoveredAotModel {
  /** Whether `generated::AppModel` is emitted in the AOT output. */
  readonly hasModel: boolean;
  /** All `device_<name>_mut` field names present on `generated::AppModel`. */
  readonly deviceFields: readonly string[];
  /** `device_<name>_mut` fields whose Rust type implements `pocket_app_aot::Field`. */
  readonly assignableFields: readonly string[];
  /** Whether `device_requests_mut()` exists on `generated::AppModel`. */
  readonly hasRequests: boolean;
}

const SCALAR_FIELD_RE = /^(?:i8|i16|i32|i64|isize|u8|u16|u32|u64|usize|f32|f64|bool)$/;
const STRING_FIELD_RE = /^(?:(?:alloc::string::|microts::)?String)$/;
const VEC_FIELD_RE = /^(?:(?:alloc::vec::|microts::)?Vec)\s*<\s*([A-Za-z0-9_:]+)\s*>$/;

function isAssignableFieldType(rawType: string | undefined): boolean {
  if (!rawType) return true;
  const cleaned = rawType.replace(/\s+/g, "");
  if (SCALAR_FIELD_RE.test(cleaned) || STRING_FIELD_RE.test(cleaned)) return true;
  const vecMatch = VEC_FIELD_RE.exec(cleaned);
  return Boolean(vecMatch && SCALAR_FIELD_RE.test(vecMatch[1]!));
}

/** Inspect MicroTS-generated `.rs` files in `aotDir` to discover present `device_*_mut` accessors. */
export function discoverAotModel(aotDir: string): DiscoveredAotModel {
  if (!existsSync(aotDir)) {
    return { hasModel: false, deviceFields: [], assignableFields: [], hasRequests: false };
  }
  const fields: string[] = [];
  const assignable: string[] = [];
  const seen = new Set<string>();
  let hasModel = false;
  let hasRequests = false;

  const visit = (dir: string) => {
    for (const entry of readdirSync(dir, { withFileTypes: true })) {
      const full = join(dir, entry.name);
      if (entry.isDirectory()) {
        visit(full);
        continue;
      }
      if (!entry.name.endsWith(".rs")) continue;
      const text = readFileSync(full, "utf8");
      if (/\bstruct\s+AppModel\b/.test(text)) hasModel = true;
      for (const m of text.matchAll(
        /\bpub\s+fn\s+device_([A-Za-z0-9_]+)_mut\s*\([^)]*\)\s*(?:->\s*&mut\s+([^{]+))?/g,
      )) {
        const name = m[1]!;
        if (name === "requests") {
          hasRequests = true;
          continue;
        }
        if (!seen.has(name)) {
          seen.add(name);
          fields.push(name);
          if (isAssignableFieldType(m[2]?.trim())) {
            assignable.push(name);
          }
        }
      }
    }
  };
  visit(aotDir);
  return { hasModel, deviceFields: fields, assignableFields: assignable, hasRequests };
}

export interface AotWorkspaceOptions {
  readonly workspaceDir: string;
  readonly pocketjsRoot: string;
  readonly aotDir: string;
  readonly appName: string;
  readonly bridge: ResolvedBridgeSchema;
  readonly images?: "none" | "preload" | "in-place";
  readonly textureBudget?: number;
  readonly customValueRust?: string;
  readonly customEventRust?: string;
}

function renderEventArm(ev: BridgeEventBinding): string {
  const accessor = `device_${ev.field}_mut`;
  if (ev.op === "increment") {
    return `            ${JSON.stringify(ev.event)} => { *model.${accessor}() += 1; true }`;
  }
  if (ev.op === "add") {
    return `            ${JSON.stringify(ev.event)} => { *model.${accessor}() += event.number() as i32; true }`;
  }
  if (ev.op === "set") {
    return `            ${JSON.stringify(ev.event)} => { *model.${accessor}() = event.number() as i32; true }`;
  }
  return `            ${JSON.stringify(ev.event)} => { model.${accessor}().push(event.number() as i32); true }`;
}

/** Generate `pocket_app_aot`, `pocket_app_aot_build`, and the app AOT crate into `workspaceDir`. */
export function generateAotWorkspace(options: AotWorkspaceOptions): string {
  const ws = resolve(options.workspaceDir);
  const pjs = posixPath(resolve(options.pocketjsRoot));
  const aotCrateSrc = posixPath(resolve(RUST_KIT_DIR, "pocket_app_aot/src/lib.rs"));
  const aotBuildSrc = posixPath(resolve(RUST_KIT_DIR, "pocket_app_aot_build/src/lib.rs"));

  // 1. Thin path-rewritten wrapper Cargo.toml for pocket-app-aot (zero source copies).
  const aotToml = `[package]
name = "pocket-app-aot"
version = "0.1.0"
edition = "2021"
license = "MIT"
publish = false

[lib]
name = "pocket_app_aot"
path = ${JSON.stringify(aotCrateSrc)}
test = false
bench = false

[dependencies]
microts = { path = ${JSON.stringify(`${pjs}/engine/microts-runtime`)}, features = ["runtime"] }
pocket-drivers = { path = ${JSON.stringify(`${pjs}/engine/drivers`)} }
pocket-raster = { path = ${JSON.stringify(`${pjs}/engine/raster`)} }
pocket-runtime = { path = ${JSON.stringify(`${pjs}/engine/runtime`)} }

[target.'cfg(target_arch = "riscv32")'.dependencies]
pocket-render-esp-ppa = { path = ${JSON.stringify(`${pjs}/gfx/esp-idf/render-ppa`)}, features = ["cabi"] }
`;
  writeFileIfChanged(join(ws, "pocket_app_aot/Cargo.toml"), aotToml);

  // 2. Thin path-rewritten wrapper Cargo.toml for pocket-app-aot-build.
  const aotBuildToml = `[package]
name = "pocket-app-aot-build"
version = "0.1.0"
edition = "2021"
license = "MIT"
publish = false

[lib]
name = "pocket_app_aot_build"
path = ${JSON.stringify(aotBuildSrc)}
test = false
bench = false

[dependencies]
pocket-profile-build = { path = ${JSON.stringify(`${pjs}/engine/profile-build`)} }
`;
  writeFileIfChanged(join(ws, "pocket_app_aot_build/Cargo.toml"), aotBuildToml);

  // 3. App AOT crate Cargo.toml (standalone [workspace] isolates it from parent repos).
  const pkgName = `pocket-aot-${options.appName.toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "") || "app"}`;
  const appToml = `# Generated by @pocketjs/targets; do not edit.
[workspace]

[package]
name = ${JSON.stringify(pkgName)}
version = "0.1.0"
edition = "2021"
license = "MIT"
publish = false

[lib]
name = "pocket_aot_app"
crate-type = ["staticlib"]
path = "src/lib.rs"
test = false
bench = false

[dependencies]
pocket-app-aot = { path = "pocket_app_aot" }
microts = { path = ${JSON.stringify(`${pjs}/engine/microts-runtime`)}, features = ["runtime"] }
pocket-runtime = { path = ${JSON.stringify(`${pjs}/engine/runtime`)} }

[build-dependencies]
pocket-app-aot-build = { path = "pocket_app_aot_build" }

[profile.release]
opt-level = "s"
panic = "abort"
codegen-units = 16
debug = false
lto = false
overflow-checks = false

[profile.release.package.pocket-raster]
opt-level = 3

[profile.release.package.pocketjs-core]
opt-level = 3

[profile.release.package.pocket-render]
opt-level = 3

[profile.release.package.pocket-runtime]
opt-level = 3

[profile.release.package.pocket-drivers]
opt-level = 3

[profile.release.package.microts]
opt-level = 3
`;
  writeFileIfChanged(join(ws, "Cargo.toml"), appToml);

  const buildRs = `// Generated by @pocketjs/targets; do not edit.
fn main() {
    pocket_app_aot_build::emit();
}
`;
  writeFileIfChanged(join(ws, "build.rs"), buildRs);

  // 4. Generate src/lib.rs matching the app's actual generated AppModel accessors.
  const discovered = discoverAotModel(options.aotDir);
  const presentSet = new Set(discovered.deviceFields);
  const assignableSet = new Set(discovered.assignableFields);
  // Before MicroTS has written `aotDir` the generator cannot see the model and
  // assumes a compiled `AppModel` that declares every bridge field.
  const aotOutputExists = existsSync(options.aotDir);
  // MicroTS writes `AppModel` only for `app.model: "compiled"`. An app without
  // it still needs a model type implementing the generated `AppViewModel`
  // trait, whose methods all have defaults; the crate defines `NoModel` for
  // that. Such an app has no `device_*_mut` accessors, so nothing is bound.
  const hasModel = discovered.hasModel || !aotOutputExists;

  // If `aotDir` contains generated sources, bind only `Field`-compatible fields
  // actually present on `AppModel`. When composed modules declare explicit
  // `bridge.fields`, bind those in declared order (plus any extra scalar/vec
  // fields only when no custom value handler owns them).
  const activeFields: string[] = [];
  const activeSet = new Set<string>();
  const addField = (name: string) => {
    if (!activeSet.has(name)) {
      activeSet.add(name);
      activeFields.push(name);
    }
  };
  if (discovered.hasModel) {
    for (const f of options.bridge.fields) {
      if (assignableSet.has(f)) addField(f);
    }
    if (!options.customValueRust) {
      for (const f of discovered.assignableFields) {
        addField(f);
      }
    }
  } else if (!aotOutputExists) {
    for (const f of options.bridge.fields) addField(f);
  }

  const activeEvents = discovered.hasModel
    ? options.bridge.events.filter((ev) => presentSet.has(ev.field))
    : aotOutputExists
      ? []
      : options.bridge.events;

  const imagesMode = options.images ?? "preload";
  const imageLines: string[] = [];
  if (imagesMode === "preload") {
    imageLines.push("        load_images(&mut ui);");
  } else if (imagesMode === "in-place") {
    imageLines.push("        load_images_in_place(&mut ui);");
    if (options.textureBudget && options.textureBudget > 0) {
      imageLines.push(`        ui.core_mut().set_texture_budget(${options.textureBudget});`);
    }
  }

  const appType = hasModel
    ? "generated::AppApp<generated::AppModel, AotHost>"
    : "generated::AppApp<NoModel, AotHost>";
  const modelInit = hasModel ? "generated::AppModel::default()" : "NoModel";
  const noModelItem = hasModel
    ? ""
    : `
/// The app has no compiled model (\`app.model\` is not "compiled").
pub struct NoModel;

impl generated::AppViewModel for NoModel {}
`;

  const valueBody =
    activeFields.length > 0 || options.customValueRust
      ? [
          "        let model = &mut self.0.model;",
          ...(options.customValueRust ? [options.customValueRust] : []),
          ...(activeFields.length > 0
            ? [
                "        device_fields!(model, value, {",
                ...activeFields.map(
                  (f) => `            ${JSON.stringify(f)} => device_${f}_mut,`,
                ),
                "        })",
              ]
            : ["        false"]),
        ].join("\n")
      : "        let _ = value;\n        false";

  const eventBody =
    activeEvents.length > 0 || options.customEventRust
      ? [
          "        let model = &mut self.0.model;",
          ...(options.customEventRust ? [options.customEventRust] : []),
          ...(activeEvents.length > 0
            ? [
                "        match event.name {",
                ...activeEvents.map(renderEventArm),
                "            _ => false,",
                "        }",
              ]
            : ["        false"]),
        ].join("\n")
      : "        let _ = event;\n        false";

  const requestsBody = discovered.hasRequests
    ? "        Some(self.0.model.device_requests_mut())"
    : "        None";

  const usesDeviceFields = activeFields.length > 0;
  const libRs = `//! Generated AOT crate by @pocketjs/targets; do not edit.
#![no_std]

extern crate alloc;

use alloc::{boxed::Box, string::String, vec::Vec};
use pocket_app_aot::{bridge::Value, ${usesDeviceFields ? "device_fields, " : ""}DeviceApp, AotHost};
use microts::{Input, Ui};
use pocket_runtime::{GuestEnvironment, RuntimeError};

#[allow(dead_code)]
mod profile {
    include!(concat!(env!("OUT_DIR"), "/pocket_profile.rs"));
}
include!(concat!(env!("POCKETJS_AOT_DIR"), "/include.rs"));
${noModelItem}
type App = ${appType};

pub struct ComposedApp(Box<App>);

impl DeviceApp for ComposedApp {
    fn mount(mut ui: Ui, environment: &GuestEnvironment<'_>) -> Result<Self, RuntimeError> {
        if environment.tick_hz != TICK_HZ
            || !ui.load_styles(include_bytes!(concat!(
                env!("POCKETJS_AOT_DIR"),
                "/styles.bin"
            )))
        {
            return Err(RuntimeError::InvalidConfiguration);
        }
        load_fonts_in_place(&mut ui);
${imageLines.join("\n")}
        let mut app = Box::new(App::new(
            AotHost(ui),
            generated::AppProps {},
            ${modelInit},
        ));
        let first = app.ui().initial_focus();
        app.ui_mut().set_focus(first);
        Ok(Self(app))
    }

    fn frame(&mut self, input: &Input) {
        self.0.frame(input);
    }

    fn invalidate(&mut self) {
        self.0.invalidate();
    }

    fn ui_mut(&mut self) -> &mut Ui {
        self.0.ui_mut()
    }

    fn value(&mut self, value: &Value<'_>) -> bool {
${valueBody}
    }

    fn event(&mut self, event: &Value<'_>) -> bool {
${eventBody}
    }

    fn requests(&mut self) -> Option<&mut Vec<String>> {
${requestsBody}
    }
}

pocket_app_aot::export_app!(ComposedApp, profile, TICK_HZ);
`;
  writeFileIfChanged(join(ws, "src/lib.rs"), libRs);
  return ws;
}

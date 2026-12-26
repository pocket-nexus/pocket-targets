// SPDX-License-Identifier: MIT
//! Runs one PocketJS bundle on a KMS output with a touch panel.
//!
//! `pocket build` compiles the host contract into this program and installs the
//! application's `.pkb` beside it. The primary surface is the panel. A frame is
//! drawn when the guest's draw list differs from the last one drawn.
#[cfg(target_os = "linux")]
use pocket_linux_panel::{touch, Panel};
use std::{error::Error, path::PathBuf};

#[allow(dead_code)] // The export defines every fact; the program reads some.
mod profile {
    include!(concat!(env!("OUT_DIR"), "/pocket_profile.rs"));
}

const HELP: &str = "[--package app.pkb] [--card /dev/dri/card0] [--connector HDMI-A-1]
  [--touch /dev/input/eventN] [--touch-mount 0|90|180|270[-mirror]] [--log-touch] [--stats]

The default package is app.pkb beside the program. Without --touch the first evdev touch
device is used, and looked for again after a replug. SIGUSR1 writes the next frame to
/tmp/<program name>.ppm. SIGINT and SIGTERM end the program.";

#[cfg_attr(not(target_os = "linux"), allow(dead_code))]
struct Options {
    package: PathBuf,
    card: PathBuf,
    connector: String,
    touch: Option<PathBuf>,
    mount: pocket_linux_panel::touch::Mount,
    log_touch: bool,
    stats: bool,
}

fn options() -> Result<Option<Options>, Box<dyn Error>> {
    let beside = std::env::current_exe()?.with_file_name("app.pkb");
    let mut o = Options {
        package: beside,
        card: "/dev/dri/card0".into(),
        connector: "HDMI-A-1".into(),
        touch: None,
        mount: Default::default(),
        log_touch: false,
        stats: false,
    };
    let mut args = std::env::args().skip(1);
    while let Some(arg) = args.next() {
        let mut value = || args.next().ok_or_else(|| format!("{arg} needs a value"));
        match arg.as_str() {
            "--help" => {
                println!("{} {HELP}\nHost contract: {}", env!("CARGO_PKG_NAME"), profile::ID);
                return Ok(None);
            }
            "--package" => o.package = value()?.into(),
            "--card" => o.card = value()?.into(),
            "--connector" => o.connector = value()?,
            "--touch" => o.touch = Some(value()?.into()),
            "--touch-mount" => {
                let text = value()?;
                o.mount = pocket_linux_panel::touch::Mount::parse(&text)
                    .ok_or_else(|| format!("--touch-mount {text}: not 0, 90, 180 or 270, with or without -mirror"))?;
            }
            "--log-touch" => o.log_touch = true,
            "--stats" => o.stats = true,
            _ => return Err(format!("unknown option {arg}").into()),
        }
    }
    Ok(Some(o))
}

#[cfg(target_os = "linux")]
mod program {
    use super::*;
    use pocket_drivers::{Clock, DisplayRole};
    use pocket_guest_rquickjs::RquickjsGuest;
    use pocket_linux_hooks::{FileSource, MonotonicClock};
    use pocket_runtime::{timing::TickSchedule, Runtime, RuntimeConfig};
    use std::{
        sync::atomic::{AtomicBool, Ordering},
        time::Instant,
    };

    /// The heap a guest may fill.
    const HEAP_BYTES: usize = 48 * 1024 * 1024;
    static STOP: AtomicBool = AtomicBool::new(false);
    static CAPTURE: AtomicBool = AtomicBool::new(false);
    extern "C" fn stop(_: libc::c_int) {
        STOP.store(true, Ordering::Relaxed);
    }
    extern "C" fn capture(_: libc::c_int) {
        CAPTURE.store(true, Ordering::Relaxed);
    }
    fn error(value: impl std::fmt::Debug) -> Box<dyn Error> {
        format!("{value:?}").into()
    }

    pub fn run(options: Options) -> Result<(), Box<dyn Error>> {
        for (signal, handler) in [(libc::SIGINT, stop as *const ()), (libc::SIGTERM, stop as *const ()), (libc::SIGUSR1, capture as *const ())] {
            unsafe { libc::signal(signal, handler as libc::sighandler_t) };
        }
        let profile = profile::profile().ok_or("missing exported profile")?;
        if profile.auxiliary.is_some() || profile.dynamic_viewport.is_some() {
            return Err("this program has one display of fixed size".into());
        }
        let size = profile.viewport;
        let extent = profile.logical_viewports[0];
        let panel = Panel::open(&options.card, &options.connector, size)?;
        let mut runtime = Runtime::new(RuntimeConfig {
            profile_hash: profile::PROFILE_HASH,
            host_abi: profile::HOST_ABI,
            heap_limit: HEAP_BYTES,
            frame_buffer_budget: size[0] as usize * size[1] as usize * 8,
            profile,
        })
        .map_err(error)?;
        let (renderer, display) = panel.attach(DisplayRole::Primary)?;
        let renderer = runtime.add_renderer(renderer).map_err(error)?;
        runtime.add_display(display, renderer).map_err(error)?;
        let surface = touch::Surface { index: 0, extent, mount: options.mount };
        let router = touch::Router::new((), surface, options.log_touch);
        runtime.add_input_source(Box::new(touch::Touch::new(router, touch::Glass::open(options.touch, extent)))).map_err(error)?;
        let source = FileSource::open(&options.package).map_err(|e| format!("{}: {e}", options.package.display()))?;
        runtime.set_package_source(Box::new(source)).map_err(error)?;
        runtime.set_guest(Box::new(RquickjsGuest::default())).map_err(error)?;
        runtime.boot().map_err(error)?;
        let program = std::env::current_exe()?.file_name().unwrap_or_default().to_owned();
        let picture = std::path::Path::new("/tmp").join(program).with_extension("ppm");
        let cadence = runtime.timing().ok_or("the package did not boot")?.cadence_hz;
        let mut clock = MonotonicClock::default();
        let mut schedule = TickSchedule::new(cadence, clock.now(), 1).map_err(error)?;
        let mut shown: Vec<u32> = Vec::new();
        let (mut frames, mut drawn, mut worst, mut second) = (0u32, 0u32, 0f32, Instant::now());
        while !STOP.load(Ordering::Relaxed) {
            schedule.wait_next(&mut clock).map_err(error)?;
            let started = Instant::now();
            runtime.advance().map_err(error)?;
            let changed = {
                let ops = runtime.op_context();
                let mut state = ops.core_mut().map_err(error)?;
                let list = state.ui.draw();
                let changed = list.words != shown;
                if changed {
                    shown.clone_from(&list.words);
                }
                changed
            };
            let capture = CAPTURE.swap(false, Ordering::Relaxed);
            if capture {
                panel.capture(picture.clone());
            }
            if changed || capture {
                runtime.present().map_err(error)?;
                drawn += 1;
            } else {
                runtime.skip_presentation().map_err(error)?;
            }
            frames += 1;
            worst = worst.max(started.elapsed().as_secs_f32() * 1000.0);
            if options.stats && second.elapsed().as_secs() >= 1 {
                eprintln!("stats: {frames} frames, {drawn} drawn, worst {worst:.1} ms");
                (frames, drawn, worst, second) = (0, 0, 0.0, Instant::now());
            }
        }
        runtime.shutdown().map_err(error)?;
        Ok(())
    }
}

#[cfg(not(target_os = "linux"))]
mod program {
    pub fn run(_: super::Options) -> Result<(), Box<dyn super::Error>> {
        Err("the panel and the touch device need Linux".into())
    }
}

fn main() {
    if let Err(error) = options().and_then(|options| options.map_or(Ok(()), program::run)) {
        eprintln!("{}: {error}", env!("CARGO_PKG_NAME"));
        std::process::exit(1);
    }
}

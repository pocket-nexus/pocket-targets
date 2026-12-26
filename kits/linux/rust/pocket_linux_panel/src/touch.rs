// SPDX-License-Identifier: MIT
//! A touch panel as contacts on one surface. The panel's controller is an evdev
//! touch device; `pocket-linux-evdev` decodes it. This source finds it, finds it
//! again after a replug, turns its axes to the picture's when the glass is
//! mounted another way, and hands the contacts to the program's filter first.
//! **The device stays open for the program's life** (`Glass`); each runtime the
//! program boots gets its own `Touch`.
use pocket_drivers::{CancelledContact, Contact};

/// How the glass lies on the picture: a quarter-turn count clockwise, then a
/// mirror of x.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Mount {
    pub turns: u8,
    pub mirror: bool,
}

impl Mount {
    pub fn parse(text: &str) -> Option<Self> {
        let (degrees, mirror) = match text.strip_suffix("-mirror") {
            Some(rest) => (rest, true),
            None => (text, false),
        };
        let turns = match degrees {
            "0" => 0,
            "90" => 1,
            "180" => 2,
            "270" => 3,
            _ => return None,
        };
        Some(Self { turns, mirror })
    }
    /// A point of the glass, 0..1 on both axes, as a point of the picture.
    pub fn map(self, u: f32, v: f32) -> (f32, f32) {
        let (u, v) = match self.turns {
            0 => (u, v),
            1 => (1.0 - v, u),
            2 => (1.0 - u, 1.0 - v),
            _ => (v, 1.0 - u),
        };
        (if self.mirror { 1.0 - u } else { u }, v)
    }
}

/// Takes contacts out before they reach the guest: a control that floats over
/// the picture. `contacts` are the ones down now, as (id, x, y) in surface
/// coordinates; `fresh` tells whether an id landed this frame.
pub trait ContactFilter {
    fn filter(&mut self, contacts: &mut Vec<(u32, f32, f32)>, fresh: &dyn Fn(u32) -> bool);
}

/// Every contact reaches the guest.
impl ContactFilter for () {
    fn filter(&mut self, _: &mut Vec<(u32, f32, f32)>, _: &dyn Fn(u32) -> bool) {}
}

/// Where the contacts go.
#[derive(Clone, Copy, Debug)]
pub struct Surface {
    /// The surface's index: 0 is the primary, 1 the auxiliary.
    pub index: u32,
    /// Its logical size.
    pub extent: [u32; 2],
    pub mount: Mount,
}

/// The picture's contacts from the glass's: mapped and filtered. **A finger
/// that is down when the router starts belongs to nobody**: its contact began
/// before this guest had a picture, so it counts from its next landing.
pub struct Router<F> {
    filter: F,
    surface: Surface,
    log: bool,
    down: Vec<u32>,
    /// The contacts from before the start; `None` until the first `route`.
    early: Option<Vec<u32>>,
}

impl<F: ContactFilter> Router<F> {
    pub fn new(filter: F, surface: Surface, log: bool) -> Self {
        Self { filter, surface, log, down: Vec::new(), early: None }
    }
    /// `contacts` are the glass's, 0..extent on both axes.
    pub fn route(&mut self, contacts: &[Contact], cancelled: &[CancelledContact], out: &mut Vec<Contact>, out_cancelled: &mut Vec<CancelledContact>) {
        let Surface { index, extent, mount } = self.surface;
        let [w, h] = extent.map(|n| n as f32);
        let early = self.early.get_or_insert_with(|| contacts.iter().map(|c| c.id).collect());
        early.retain(|id| contacts.iter().any(|c| c.id == *id));
        let mut points: Vec<(u32, f32, f32)> = contacts
            .iter()
            .filter(|c| !early.contains(&c.id))
            .map(|c| {
                let (u, v) = mount.map(c.x / w, c.y / h);
                (c.id, (u * w).clamp(0.0, w - 1.0), (v * h).clamp(0.0, h - 1.0))
            })
            .collect();
        let before = std::mem::replace(&mut self.down, points.iter().map(|p| p.0).collect());
        if self.log {
            for &(id, x, y) in points.iter().filter(|p| !before.contains(&p.0)) {
                eprintln!("touch {id} down {x:.0},{y:.0}");
            }
            for id in before.iter().filter(|id| !self.down.contains(id)) {
                eprintln!("touch {id} up");
            }
        }
        self.filter.filter(&mut points, &|id| !before.contains(&id));
        out.extend(points.into_iter().map(|(id, x, y)| Contact { surface: index, id, x, y, cancelled: false }));
        out_cancelled.extend(cancelled.iter().map(|c| CancelledContact { surface: index, ..*c }));
    }
}

#[cfg(target_os = "linux")]
pub use device::{Glass, Touch};

#[cfg(target_os = "linux")]
mod device {
    use super::*;
    use pocket_drivers::{InputClasses, InputFrameBuilder, InputSource};
    use pocket_linux_evdev::Evdev;
    use std::{cell::RefCell, path::PathBuf, rc::Rc};

    /// Frames between looks for the panel while it is absent, and between
    /// looks at its node while it is there.
    const LOOK_FRAMES: u32 = 60;

    /// The touch device, shared by the `Touch` of every runtime the program boots.
    #[derive(Clone)]
    pub struct Glass(Rc<RefCell<Device>>);

    struct Device {
        extent: [u32; 2],
        /// The node the caller named; without one the first touch device.
        named: Option<PathBuf>,
        open: Option<(PathBuf, Evdev)>,
        frames: u32,
    }

    impl Glass {
        /// `extent` is the logical size of the picture under the glass. An
        /// absent panel is no error: the glass looks for one once a second.
        pub fn open(named: Option<PathBuf>, extent: [u32; 2]) -> Self {
            let mut device = Device { extent, named, open: None, frames: 0 };
            device.look();
            if device.open.is_none() {
                eprintln!("touch: no panel; looking for one");
            }
            Self(Rc::new(RefCell::new(device)))
        }
    }

    impl Device {
        fn look(&mut self) {
            if self.open.as_ref().is_some_and(|(path, _)| path.exists()) {
                return;
            }
            self.open = None;
            let mut paths: Vec<PathBuf> = match &self.named {
                Some(path) => vec![path.clone()],
                None => std::fs::read_dir("/dev/input")
                    .into_iter()
                    .flatten()
                    .flatten()
                    .map(|entry| entry.path())
                    .filter(|path| path.file_name().is_some_and(|name| name.to_string_lossy().starts_with("event")))
                    .collect(),
            };
            paths.sort();
            for path in paths {
                let Ok(device) = Evdev::open(&path, self.extent, 0, 16) else { continue };
                if device.classes().contains(InputClasses::CONTACT) {
                    eprintln!("touch: panel at {}", path.display());
                    self.open = Some((path, device));
                    return;
                }
            }
        }
        fn poll(&mut self, frame: &mut InputFrameBuilder) {
            self.frames += 1;
            if self.frames >= LOOK_FRAMES {
                self.frames = 0;
                self.look();
            }
            if let Some((_, device)) = &mut self.open {
                device.poll(frame);
            }
        }
    }

    /// One runtime's input source: the glass through the runtime's router.
    pub struct Touch<F> {
        router: Router<F>,
        glass: Glass,
    }

    impl<F: ContactFilter> Touch<F> {
        pub fn new(router: Router<F>, glass: Glass) -> Self {
            Self { router, glass }
        }
    }

    impl<F: ContactFilter> InputSource for Touch<F> {
        fn classes(&self) -> InputClasses {
            InputClasses::CONTACT
        }
        fn poll(&mut self, frame: &mut InputFrameBuilder) {
            let mut glass = InputFrameBuilder::new();
            self.glass.0.borrow_mut().poll(&mut glass);
            self.router.route(&glass.contacts, &glass.cancelled, &mut frame.contacts, &mut frame.cancelled);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn contact(id: u32, x: f32, y: f32) -> Contact {
        Contact { surface: 0, id, x, y, cancelled: false }
    }

    #[test]
    fn a_mount_turns_the_corners() {
        // The glass's top left corner on the picture.
        for (name, corner) in [("0", (0.0, 0.0)), ("90", (1.0, 0.0)), ("180", (1.0, 1.0)), ("270", (0.0, 1.0)), ("0-mirror", (1.0, 0.0))] {
            assert_eq!(Mount::parse(name).unwrap().map(0.0, 0.0), corner, "{name}");
        }
        assert_eq!(Mount::parse("45"), None);
    }

    /// Keeps the contacts that land in the right half.
    struct RightHalf(Vec<u32>);
    impl ContactFilter for &mut RightHalf {
        fn filter(&mut self, contacts: &mut Vec<(u32, f32, f32)>, fresh: &dyn Fn(u32) -> bool) {
            for contact in contacts.iter().filter(|c| fresh(c.0) && c.1 >= 180.0) {
                self.0.push(contact.0);
            }
            contacts.retain(|c| !self.0.contains(&c.0));
        }
    }

    #[test]
    fn contacts_reach_their_surface_and_the_filter_keeps_its_own() {
        let mut kept = RightHalf(Vec::new());
        let surface = Surface { index: 1, extent: [360, 640], mount: Mount::default() };
        let mut router = Router::new(&mut kept, surface, false);
        let (mut out, mut cancelled) = (Vec::new(), Vec::new());
        router.route(&[], &[], &mut out, &mut cancelled);
        router.route(&[contact(0, 100.0, 50.0), contact(1, 324.0, 320.0)], &[], &mut out, &mut cancelled);
        assert_eq!(out.len(), 1);
        assert_eq!((out[0].surface, out[0].id), (1, 0));
        assert!((out[0].x - 100.0).abs() < 0.01 && (out[0].y - 50.0).abs() < 0.01);
        out.clear();
        // Contact 0 slides into the right half: it landed outside, so it stays the guest's.
        router.route(&[contact(0, 300.0, 50.0)], &[CancelledContact { surface: 0, id: 1 }], &mut out, &mut cancelled);
        assert_eq!(out.len(), 1);
        assert_eq!(cancelled[0].surface, 1);
        assert_eq!(kept.0, [1]);
    }

    #[test]
    fn a_finger_from_before_the_start_counts_from_its_next_landing() {
        let surface = Surface { index: 0, extent: [360, 640], mount: Mount::default() };
        let mut router = Router::new((), surface, false);
        let mut ids = |contacts: &[Contact]| {
            let mut out = Vec::new();
            router.route(contacts, &[], &mut out, &mut Vec::new());
            out.iter().map(|c| c.id).collect::<Vec<_>>()
        };
        assert_eq!(ids(&[contact(0, 10.0, 10.0)]), []);
        assert_eq!(ids(&[contact(0, 20.0, 10.0), contact(1, 50.0, 50.0)]), [1]);
        assert_eq!(ids(&[contact(1, 50.0, 50.0)]), [1]);
        assert_eq!(ids(&[contact(0, 20.0, 10.0)]), [0]);
    }
}

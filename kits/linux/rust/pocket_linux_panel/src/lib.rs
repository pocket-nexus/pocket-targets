// SPDX-License-Identifier: MIT
//! A display output and a touch panel of a Linux board, for a PocketJS program
//! without a desktop: `Panel` draws through GLES 2 on KMS, `Touch` reads evdev.
//! Both reach the `pocket-runtime` coordinator through the `pocket-drivers`
//! traits. `touch::Router` and `touch::Mount` build on every platform.
#[cfg(target_os = "linux")]
mod panel;
#[cfg(target_os = "linux")]
pub use panel::{Display, Panel, Renderer};
pub mod touch;

// SPDX-License-Identifier: MIT
//! Places the exported host contract in OUT_DIR. POCKET_LINUX_GL_LIBS names the
//! directory with the libEGL, libGLESv2 and libgbm stubs the kit generates; the
//! board's own libraries take their place at run time.
fn main() {
    pocket_profile_build::emit(pocket_profile_build::Export::Required);
    println!("cargo:rerun-if-env-changed=POCKET_LINUX_GL_LIBS");
    if let Ok(dir) = std::env::var("POCKET_LINUX_GL_LIBS") {
        println!("cargo:rustc-link-search=native={dir}");
    }
}

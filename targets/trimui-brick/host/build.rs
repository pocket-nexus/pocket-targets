// SPDX-License-Identifier: MIT
//! Places the exported host contract in OUT_DIR and links SDL2 and GLES 2
//! (pocket-gles declares the gl* entry points without a library).
//! POCKET_NEXTUI_LIBS names the directory with the stubs the kit generates; the
//! Brick's own libraries take their place at run time. With `--features aot`,
//! POCKET_NEXTUI_AOT names the MicroTS output the program links.
fn main() {
    pocket_profile_build::emit(pocket_profile_build::Export::Required);
    println!("cargo:rerun-if-env-changed=POCKET_NEXTUI_LIBS");
    println!("cargo:rerun-if-env-changed=POCKET_NEXTUI_AOT");
    if std::env::var_os("CARGO_FEATURE_AOT").is_some() {
        let generated = std::env::var("POCKET_NEXTUI_AOT")
            .expect("--features aot needs POCKET_NEXTUI_AOT (pocket compile --aot --out DIR)");
        println!("cargo:rerun-if-changed={generated}");
        println!("cargo:rustc-env=POCKET_NEXTUI_AOT={generated}");
    }
    if std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("linux") {
        if let Ok(libs) = std::env::var("POCKET_NEXTUI_LIBS") {
            println!("cargo:rustc-link-search=native={libs}");
            // The Brick keeps libSDL2 in /usr/trimui/lib, off the loader's default path.
            println!("cargo:rustc-link-arg=-Wl,-rpath,/usr/trimui/lib");
        }
        println!("cargo:rustc-link-lib=dylib=SDL2");
        println!("cargo:rustc-link-lib=dylib=GLESv2");
    }
}

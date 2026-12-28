include_guard(GLOBAL)

set(POCKET_APP_COMPONENT_DIR "${CMAKE_CURRENT_LIST_DIR}")

# pocket_strict_warnings(<target>)
#
# Restore warnings IDF relaxes (`-Wunused-parameter`, `-Wsign-compare`,
# `-Wenum-conversion`, and `-Werror=` for unused/deprecated/extra).
function(pocket_strict_warnings target)
    target_compile_options(${target} PRIVATE
        -Wall -Wextra -Werror
        -Wunused-parameter -Wsign-compare
        $<$<COMPILE_LANGUAGE:C>:-Wenum-conversion>
        -Werror=unused-function -Werror=unused-variable
        -Werror=unused-but-set-variable -Werror=deprecated-declarations
        -Werror=extra)
endfunction()

# pocket_app(TARGET <target> NAME <name>
#               [HOST_CONFIG <file> [PROJECT_ROOT <dir>]]
#               [BUNDLE <file> PROFILE_DIR <dir>]
#               [AOT_DIR <dir> PROFILE_DIR <dir>]
#               [AOT_CRATE <dir>] [DEPENDS <file>...])
#
# Embed the compiled application into TARGET in the mode CONFIG_POCKET_APP_MODE
# selects, and generate pocket_app_embedded().
#
# Supports two workflows:
#   1. Managed Prebuild (`pocket build`): passes precompiled BUNDLE (JS) or
#      AOT_DIR (AOT) alongside pre-exported PROFILE_DIR — no recursive CLI calls.
#   2. Bare Native (`idf.py`): passes HOST_CONFIG — invokes Pocket CLI directly.
function(pocket_app)
    cmake_parse_arguments(APP "" "TARGET;NAME;HOST_CONFIG;PROJECT_ROOT;BUNDLE;AOT_DIR;PROFILE_DIR;AOT_CRATE" "DEPENDS" ${ARGN})
    if(APP_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Unknown pocket_app arguments: ${APP_UNPARSED_ARGUMENTS}")
    endif()
    foreach(required TARGET NAME)
        if(NOT APP_${required})
            message(FATAL_ERROR "pocket_app requires ${required}")
        endif()
    endforeach()
    if(NOT APP_NAME MATCHES "^[a-z][a-z0-9_]*$")
        message(FATAL_ERROR "pocket_app NAME must match [a-z][a-z0-9_]*")
    endif()

    set(generated "${CMAKE_CURRENT_BINARY_DIR}/pocket_app/${APP_NAME}")
    if(APP_PROFILE_DIR)
        get_filename_component(profile_dir "${APP_PROFILE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    else()
        set(profile_dir "${CMAKE_CURRENT_BINARY_DIR}/pocketjs/${APP_NAME}/profile")
    endif()

    set(config "")
    set(project_root "")
    if(APP_HOST_CONFIG)
        get_filename_component(config "${APP_HOST_CONFIG}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(APP_PROJECT_ROOT)
            get_filename_component(project_root "${APP_PROJECT_ROOT}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        else()
            get_filename_component(project_root "${config}" DIRECTORY)
        endif()
    endif()

    if(CONFIG_POCKET_APP_MODE_AOT)
        if(NOT POCKET_APP_AOT_ARCHIVE)
            message(FATAL_ERROR "pocket_app: AOT mode requires the project CMakeLists.txt to include pocket_app/components.cmake before project()")
        endif()
        if(APP_AOT_CRATE)
            get_filename_component(crate "${APP_AOT_CRATE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        else()
            set(crate "${CMAKE_SOURCE_DIR}/aot")
        endif()
        if(APP_AOT_DIR)
            if(NOT EXISTS "${profile_dir}/pocket_profile.h" OR NOT EXISTS "${profile_dir}/pocket_profile.rs")
                message(FATAL_ERROR "pocket_app: AOT_DIR requires pre-exported pocket_profile.h and pocket_profile.rs in PROFILE_DIR (${profile_dir})")
            endif()
            get_filename_component(aot_dir "${APP_AOT_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            target_include_directories("${APP_TARGET}" PUBLIC "${profile_dir}" "${POCKETJS_RUNTIME_HEADERS}")
            _pocket_app_aot_cargo("${APP_TARGET}" "${APP_NAME}" "${crate}" "${profile_dir}" "${aot_dir}")
        else()
            if(NOT config)
                message(FATAL_ERROR "pocket_app: AOT mode requires either AOT_DIR+PROFILE_DIR or HOST_CONFIG")
            endif()
            pocketjs_profile_header(TARGET "${APP_TARGET}" NAME "${APP_NAME}"
                HOST_CONFIG "${config}" PROFILE_EXPORT_DIR "${profile_dir}" DEPENDS ${APP_DEPENDS})
            _pocket_app_aot_compile_and_cargo("${APP_TARGET}" "${APP_NAME}" "${config}" "${project_root}"
                "${crate}" "${profile_dir}" "${generated}" "${APP_DEPENDS}")
        endif()
        set(mode POCKET_APP_MODE_AOT)
        set(bundle_include "")
        set(bundle_fields "")
        set(viewport_fields
            "      .physical_width = pocket_profile.facts->display->physical[0],\n"
            "      .physical_height = pocket_profile.facts->display->physical[1],\n"
            "      .logical_width = pocket_profile.facts->display->logical[0],\n"
            "      .logical_height = pocket_profile.facts->display->logical[1],\n")
    else()
        if(APP_BUNDLE)
            get_filename_component(bundle "${APP_BUNDLE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            pocketjs_embed_bundle(TARGET "${APP_TARGET}" NAME "${APP_NAME}"
                BUNDLE "${bundle}" PROFILE_EXPORT_DIR "${profile_dir}")
        else()
            if(NOT config)
                message(FATAL_ERROR "pocket_app: JS mode requires either BUNDLE+PROFILE_DIR or HOST_CONFIG")
            endif()
            set(compile_args TARGET "${APP_TARGET}" NAME "${APP_NAME}" HOST_CONFIG "${config}"
                PROJECT_ROOT "${project_root}" PROFILE_EXPORT_DIR "${profile_dir}")
            if(APP_DEPENDS)
                list(APPEND compile_args DEPENDS ${APP_DEPENDS})
            endif()
            pocketjs_compile_app(${compile_args})
        endif()
        set(mode POCKET_APP_MODE_JS)
        set(bundle_include "#include \"pocketjs_bundle_${APP_NAME}.h\"\n")
        set(bundle_fields
            "      .bundle = pocketjs_bundle_${APP_NAME}.data,\n"
            "      .bundle_size = pocketjs_bundle_${APP_NAME}.size,\n")
        set(viewport_fields
            "      .physical_width = pocketjs_bundle_${APP_NAME}_contract.physical_width,\n"
            "      .physical_height = pocketjs_bundle_${APP_NAME}_contract.physical_height,\n"
            "      .logical_width = pocketjs_bundle_${APP_NAME}_contract.logical_width,\n"
            "      .logical_height = pocketjs_bundle_${APP_NAME}_contract.logical_height,\n")
    endif()

    string(JOIN "" bundle_fields ${bundle_fields})
    string(JOIN "" viewport_fields ${viewport_fields})
    file(GENERATE OUTPUT "${generated}/pocket_app_image.c" CONTENT
"/* Generated by pocket_app(); do not edit. */
#include \"pocket_app/app.h\"
#include \"pocket_profile.h\"
${bundle_include}
const pocket_app_image *pocket_app_embedded(void) {
  static pocket_app_image image;
  if (!image.struct_size) {
    image = (pocket_app_image){
      .struct_size = sizeof(image),
      .name = \"${APP_NAME}\",
      .mode = ${mode},
${bundle_fields}      .facts = pocket_profile.facts,
      .profile_hash = pocket_profile.profile_hash,
      .host_abi = pocket_profile.host_abi,
      .tick_hz = pocket_profile.tick_hz,
${viewport_fields}    };
  }
  return &image;
}
")
    target_sources("${APP_TARGET}" PRIVATE "${generated}/pocket_app_image.c")
endfunction()

function(_pocket_app_aot_cargo target name crate profile_dir aot_dir)
    if(NOT EXISTS "${crate}/Cargo.toml")
        message(FATAL_ERROR "pocket_app: no AOT crate at ${crate} (AOT_CRATE)")
    endif()
    set(pins "${POCKET_APP_POCKETJS_DIR}/rust-toolchain.toml")
    if(IDF_TARGET STREQUAL "esp32s3")
        set(triple "xtensa-esp32s3-none-elf")
        set(default_toolchain "esp")
        set(unstable "-Zbuild-std=core,alloc")
        # The SLP vectorizer of esp-1.97 keeps comparisons in the boolean
        # registers, and the Xtensa back end loses some of them: PocketJS then
        # takes two different draw lists for equal and does not repaint.
        set(rustflags "-Cno-vectorize-slp")
    elseif(IDF_TARGET STREQUAL "esp32p4")
        set(triple "riscv32imafc-unknown-none-elf")
        file(STRINGS "${pins}" channel REGEX "^channel *=")
        string(REGEX REPLACE "^channel *= *\"([^\"]+)\".*$" "\\1" default_toolchain "${channel}")
        set(unstable "")
        set(rustflags "")
    else()
        message(FATAL_ERROR "pocket_app: AOT mode supports esp32s3 and esp32p4, not ${IDF_TARGET}")
    endif()
    set(POCKET_APP_AOT_TOOLCHAIN "${default_toolchain}" CACHE STRING
        "rustup toolchain that builds the AOT library (esp32s3: Espressif's Xtensa toolchain)")
    find_program(POCKET_APP_RUSTUP rustup HINTS "$ENV{HOME}/.cargo/bin" REQUIRED)

    set(locked_flag "")
    if(EXISTS "${crate}/Cargo.lock")
        set(locked_flag "--locked")
    endif()

    set(cargo_dir "${CMAKE_BINARY_DIR}/pocket_app_aot/cargo")
    set(raw "${cargo_dir}/${triple}/release/libpocket_aot_app.a")
    add_custom_target(pocket_app_aot_${name}
        COMMAND "${CMAKE_COMMAND}" -E env
            "CARGO_TARGET_DIR=${cargo_dir}"
            "POCKETJS_AOT_DIR=${aot_dir}"
            "POCKETJS_PROFILE_RS=${profile_dir}/pocket_profile.rs"
            "RUST_MIN_STACK=16777216"
            "RUSTFLAGS=" "CARGO_ENCODED_RUSTFLAGS=${rustflags}" "RUSTC_WRAPPER=" "RUSTC_WORKSPACE_WRAPPER="
            "${POCKET_APP_RUSTUP}" run "${POCKET_APP_AOT_TOOLCHAIN}"
            cargo build ${unstable} --release ${locked_flag} --target "${triple}"
            --manifest-path "${crate}/Cargo.toml"
        COMMAND "${CMAKE_COMMAND}" "-DRAW=${raw}" "-DOUT=${POCKET_APP_AOT_ARCHIVE}"
            "-DARCHIVER=${CMAKE_AR}" "-DIDF_TARGET=${IDF_TARGET}"
            "-DPREPARE=${POCKET_APP_POCKETJS_DIR}/platforms/esp-idf/pocket_runtime/prepare_archive.cmake"
            -P "${POCKET_APP_COMPONENT_DIR}/aot_archive.cmake"
        BYPRODUCTS "${POCKET_APP_AOT_ARCHIVE}"
        DEPENDS "${aot_dir}/include.rs" "${profile_dir}/pocket_profile.h"
        WORKING_DIRECTORY "${crate}"
        COMMENT "Cargo: building the ${name} AOT library for ${triple}"
        USES_TERMINAL
        VERBATIM)
    add_dependencies("${target}" pocket_app_aot_${name})
    idf_component_get_property(runtime_lib pocket_runtime COMPONENT_LIB)
    add_dependencies("${runtime_lib}" pocket_app_aot_${name})
endfunction()

function(_pocket_app_aot_compile_and_cargo target name config project_root crate profile_dir generated depends)
    set(oracle "${POCKET_APP_POCKETJS_DIR}/platforms/web/pocketjs.wasm")
    if(NOT EXISTS "${oracle}" AND NOT TARGET pocket_app_aot_oracle)
        find_program(POCKET_APP_BUN bun HINTS "$ENV{HOME}/.bun/bin" REQUIRED)
        add_custom_command(
            OUTPUT "${oracle}"
            COMMAND "${POCKET_APP_BUN}" tools/wasm.ts
            WORKING_DIRECTORY "${POCKET_APP_POCKETJS_DIR}"
            COMMENT "PocketJS: building the MicroTS layout oracle (bun tools/wasm.ts)"
            USES_TERMINAL
            VERBATIM)
        add_custom_target(pocket_app_aot_oracle DEPENDS "${oracle}")
    endif()

    set(aot_dir "${generated}/aot")
    add_custom_command(
        OUTPUT "${aot_dir}/include.rs"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${aot_dir}"
        COMMAND "${POCKETJS_CLI}" compile --config "${config}" --project-root "${project_root}"
            --plan-dir "${generated}/plans" --aot --out "${aot_dir}" --depfile "${aot_dir}.d"
        DEPFILE "${aot_dir}.d"
        DEPENDS "${config}" "${POCKETJS_CLI}" "${oracle}" ${depends}
        COMMENT "MicroTS: compiling ${name} to Rust"
        VERBATIM)
    _pocket_app_aot_cargo("${target}" "${name}" "${crate}" "${profile_dir}" "${aot_dir}")
endfunction()

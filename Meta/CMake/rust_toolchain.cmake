include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/vcpkg/base-triplets/lld-version.cmake")

# Do not assume this is the top-level CMake project: embedders such as the
# Flutter Android wrapper include Ladybird as a subdirectory, so the toolchain
# file lives in LADYBIRD_SOURCE_DIR rather than CMAKE_SOURCE_DIR.
set(rust_toolchain_file "${CMAKE_SOURCE_DIR}/rust-toolchain.toml")
if (DEFINED LADYBIRD_SOURCE_DIR)
    set(rust_toolchain_file "${LADYBIRD_SOURCE_DIR}/rust-toolchain.toml")
endif()

# The build directory is outside the Ladybird checkout in embedder builds, so
# rustup cannot discover rust-toolchain.toml on its own. Pass the pinned
# channel to cargo explicitly.
file(READ "${rust_toolchain_file}" rust_toolchain_contents)
string(REGEX MATCH "channel[ \t]*=[ \t]*\"([^\"]+)\"" _ "${rust_toolchain_contents}")
set(RUST_TOOLCHAIN_CHANNEL "${CMAKE_MATCH_1}")

# This file is included once, and not always in a directory that all of its users are under.
set(RUST_TOOLCHAIN_CHANNEL "${RUST_TOOLCHAIN_CHANNEL}" CACHE INTERNAL "Rust toolchain channel")
set(rust_toolchain_file "${rust_toolchain_file}" CACHE INTERNAL "Path to rust-toolchain.toml")

# Detect the Rust toolchain.
find_program(RUST_CARGO cargo REQUIRED)
find_program(RUST_RUSTC rustc REQUIRED)

if (NOT DEFINED RUSTC_WRAPPER)
    set(RUSTC_WRAPPER "$ENV{RUSTC_WRAPPER}" CACHE FILEPATH "Path to a rustc wrapper program, e.g. sccache")
endif()
if (NOT RUSTC_WRAPPER)
    find_program(SCCACHE_PROGRAM sccache)
    if (SCCACHE_PROGRAM)
        set(RUSTC_WRAPPER "${SCCACHE_PROGRAM}" CACHE FILEPATH "Path to a rustc wrapper program, e.g. sccache" FORCE)
    endif()
endif()

set(rust_is_android_build FALSE)
if (CMAKE_SYSTEM_NAME STREQUAL "Android" OR ANDROID OR VCPKG_TARGET_ANDROID OR CMAKE_ANDROID_ARCH_ABI OR ANDROID_ABI)
    set(rust_is_android_build TRUE)
endif()

# An Android build must replace a host triple left in the cache by an earlier
# configure of the same build tree.
if (rust_is_android_build OR NOT DEFINED CACHE{RUST_TARGET_TRIPLE})
    if (rust_is_android_build)
        set(android_abi "${CMAKE_ANDROID_ARCH_ABI}")
        if (NOT android_abi)
            set(android_abi "${ANDROID_ABI}")
        endif()

        if (android_abi STREQUAL "arm64-v8a")
            set(target_triple "aarch64-linux-android")
        elseif (android_abi STREQUAL "x86_64")
            set(target_triple "x86_64-linux-android")
        elseif (android_abi STREQUAL "armeabi-v7a")
            set(target_triple "armv7-linux-androideabi")
        elseif (android_abi STREQUAL "x86")
            set(target_triple "i686-linux-android")
        else()
            message(FATAL_ERROR "Unsupported Android ABI: ${android_abi}")
        endif()
    else()
        execute_process(COMMAND "${RUST_RUSTC}" -vV OUTPUT_VARIABLE rustc_verbose)
        string(REGEX MATCH "host: ([^\n]+)" _ "${rustc_verbose}")
        string(STRIP "${CMAKE_MATCH_1}" target_triple)
    endif()

    set(RUST_TARGET_TRIPLE "${target_triple}" CACHE INTERNAL "Rust target triple" FORCE)
endif()

function(rust_llvm_major_version result_var)
    execute_process(
        COMMAND "${RUST_RUSTC}" -vV
        OUTPUT_VARIABLE rustc_verbose
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    )
    if (rustc_verbose MATCHES "LLVM version: ([0-9]+)")
        set(${result_var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
    else()
        set(${result_var} "" PARENT_SCOPE)
    endif()
endfunction()

function(rust_check_linker_plugin_lto result_var reason_var)
    set(${result_var} FALSE PARENT_SCOPE)

    rust_llvm_major_version(rustc_llvm_version)
    if (NOT rustc_llvm_version)
        set(${reason_var} "rustc does not name its LLVM version" PARENT_SCOPE)
        return()
    endif()

    # CMake identifies the linker once for a build directory, so this asks the compiler about the one selected now.
    set(linker_option "")
    if (LAGOM_USE_LINKER)
        set(linker_option "-fuse-ld=${LAGOM_USE_LINKER}")
    endif()
    ladybird_lld_version("${CMAKE_CXX_COMPILER}" "${linker_option}" lld_version)
    if (NOT lld_version)
        set(${reason_var} "the linker is not LLD" PARENT_SCOPE)
        return()
    endif()
    if (lld_version VERSION_LESS rustc_llvm_version)
        set(${reason_var}
            "LLD ${lld_version} is older than LLVM ${rustc_llvm_version}, which rustc is built on"
            PARENT_SCOPE)
        return()
    endif()

    set(${result_var} TRUE PARENT_SCOPE)
endfunction()

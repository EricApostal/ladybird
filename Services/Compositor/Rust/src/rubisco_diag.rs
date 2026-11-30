/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! TEMPORARY: what frames and their tiles needed, reported to RubiscoDiag.cpp, which logs it on Android. The kinds are
//! in the order of its CoreKind.

pub(crate) const BLOCKED_BY_RENDERING: u32 = 1;
pub(crate) const BLOCKED_BY_FRAME_IN_FLIGHT: u32 = 2;
pub(crate) const BLOCKED_WITH_NO_FREE_STORE: u32 = 3;
pub(crate) const TILE_OF_NEW_CELL: u32 = 4;
pub(crate) const TILE_OF_CHANGED_CONTENT: u32 = 5;
pub(crate) const TILE_OF_SAME_CONTENT: u32 = 6;
pub(crate) const TILE_REPAINTED_IN_ITS_SURFACE: u32 = 7;
pub(crate) const TILE_KEPT_ITS_SURFACE: u32 = 8;
pub(crate) const TILE_TOOK_SPARE_SURFACE: u32 = 9;
pub(crate) const TILE_GOT_NEW_SURFACE: u32 = 10;
pub(crate) const SCRATCH_REUSED: u32 = 11;
pub(crate) const SCRATCH_CREATED: u32 = 12;
pub(crate) const SPARE_SURFACES_DROPPED: u32 = 13;
pub(crate) const BATCH_DRAWN_STRAIGHT: u32 = 14;
pub(crate) const BATCH_DRAWN_THROUGH_SCRATCH: u32 = 15;
pub(crate) const NEAREST_SPARE_SURFACE: u32 = 16;

// The tests link the crate alone, without the C++ that defines this.
#[cfg(not(test))]
unsafe extern "C" {
    fn rubisco_diag_core_event(kind: u32, width: i32, height: i32, first: i32, second: i32);
}

pub(crate) fn event(kind: u32) {
    sized_event(kind, 0, 0, 0, 0);
}

#[cfg(not(test))]
pub(crate) fn sized_event(kind: u32, width: i32, height: i32, first: i32, second: i32) {
    // SAFETY: The function takes only plain numbers, and the Compositor, which this crate is linked into, defines it.
    unsafe { rubisco_diag_core_event(kind, width, height, first, second) };
}

#[cfg(test)]
pub(crate) fn sized_event(_kind: u32, _width: i32, _height: i32, _first: i32, _second: i32) {}

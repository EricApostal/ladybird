/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

// TEMPORARY: where frame time goes on Android, written to the system log under the tag "RubiscoDiag". Nothing it writes
// says what a page holds: only counts, sizes, times and the names of kinds of drawing. Remove with the commit that
// added it. Everything here does nothing off Android.
//
// Written out are a summary of each second in which the compositor was ticked or drew, and for each frame that came late
// while frames were being drawn, what happened since the frame before it.
namespace Compositor::RubiscoDiag {

int64_t now_microseconds();

// A tick of a display reaches the compositor, and the work it led to is done.
void tick_began();
void tick_ended();

// Skia is handed what was recorded for the frame, which is when it makes what it still needs for it.
void flush_took(int64_t microseconds);

// The frame was handed to the GPU, and the GPU is done with it.
void frame_submitted(uint64_t token);
void gpu_work_finished(uint64_t token);

// Whoever shows the frames let go of a backing store.
void store_released();

// Skia asked for, or gave back, memory for an image or a buffer.
void skia_allocation(char const* what, uint64_t bytes, bool dedicated, int64_t microseconds);
void skia_free(uint64_t bytes, int64_t microseconds);

// Memory was really taken from, or given back to, the GPU's driver.
void device_memory(bool allocated, uint64_t bytes);

// The compositor made a surface of its own.
void surface_created(int width, int height, int64_t microseconds);

// A layer was opened to draw an effect into. The clip is what the canvas was clipped to, and the bounds are those of
// the layer's content where they are known, both in pixels of the surface.
void layer_opened(char const* kind, char const* filter, int clip_width, int clip_height, int bounds_width, int bounds_height);

// An image of a page was made ready to draw.
void image_prepared(int width, int height, bool copied_into_a_texture, int64_t microseconds);

void cache_usage(size_t bytes, int count, size_t purgeable_bytes, size_t limit_bytes);
void cache_cleanup(char const* kind, size_t bytes_before, size_t bytes_after, int64_t microseconds);

// A backing store, which a frame is shown from, was allocated.
void backing_store_created(int width, int height, int64_t microseconds);

}

// What the compositor's Rust core reports. The kinds are listed in Rust/src/rubisco_diag.rs.
extern "C" void rubisco_diag_core_event(uint32_t kind, int32_t width, int32_t height, int32_t first, int32_t second);

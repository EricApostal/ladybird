/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Compositor/RubiscoDiag.h>

#ifdef __ANDROID__
#    include <android/log.h>
#    include <pthread.h>
#    include <stdarg.h>
#    include <stdio.h>
#    include <string.h>
#    include <time.h>
#endif

namespace Compositor::RubiscoDiag {

#ifdef __ANDROID__

namespace {

constexpr int64_t SECOND = 1'000'000;
// A frame is late when it follows the one before it by this much, unless nothing was being drawn in between.
constexpr int64_t LATE_AFTER = 20'000;
constexpr int64_t PAUSE_AFTER = 400'000;
constexpr int MAXIMUM_LATE_FRAMES_REPORTED_A_SECOND = 6;
constexpr uint64_t MEBIBYTE = 1024 * 1024;

struct Duration {
    uint32_t count;
    int64_t total;
    int64_t longest;

    void add(int64_t microseconds)
    {
        ++count;
        total += microseconds;
        if (microseconds > longest)
            longest = microseconds;
    }
    double average_ms() const { return count ? static_cast<double>(total) / count / 1000.0 : 0.0; }
    double longest_ms() const { return static_cast<double>(longest) / 1000.0; }
    double total_ms() const { return static_cast<double>(total) / 1000.0; }
};

struct Amount {
    uint32_t count;
    uint64_t bytes;

    void add(uint64_t more)
    {
        ++count;
        bytes += more;
    }
    double mb() const { return static_cast<double>(bytes) / MEBIBYTE; }
};

// Why a frame waiting to be drawn was not drawn on a tick, and what the tiles of a frame needed. The order is that of the
// kinds in Rust/src/rubisco_diag.rs, which start at 1.
enum CoreKind : uint32_t {
    BlockedByRendering = 1,
    BlockedByFrameInFlight,
    BlockedWithNoFreeStore,
    TileOfNewCell,
    TileOfChangedContent,
    TileOfSameContent,
    TileRepaintedInItsSurface,
    TileKeptItsSurface,
    TileTookSpareSurface,
    TileGotNewSurface,
    ScratchReused,
    ScratchCreated,
    SpareSurfacesDropped,
    BatchDrawnStraight,
    BatchDrawnThroughScratch,
    NearestSpareSurface,
    CoreKindCount,
};

struct Counters {
    uint32_t ticks;
    uint32_t frames;
    Duration tick_work;
    Duration flush;
    Duration gpu;
    uint32_t releases;
    Duration release_after_gpu;
    Amount device_allocations;
    Amount device_frees;
    Duration skia_allocation_calls;
    Duration skia_free_calls;
    Amount skia_allocations;
    Amount skia_dedicated_allocations;
    Amount surfaces;
    Duration surface_calls;
    uint32_t layers;
    Amount images_copied;
    Amount images_shared;
    Duration image_calls;
    Amount cleaned;
    Duration cleanup_calls;
    Amount backing_stores;
    uint32_t core[CoreKindCount];
    uint32_t scratch_created_for_another_size;
    uint32_t new_tile_surfaces_with_spares_waiting;
};

struct LayerKind {
    char name[80];
    uint32_t count;
    int clip_width;
    int clip_height;
    int bounds_width;
    int bounds_height;
};

struct SizeCount {
    int width;
    int height;
    uint32_t count;
};

constexpr int MAXIMUM_LAYER_KINDS = 24;
constexpr int MAXIMUM_SIZES = 48;
constexpr int MAXIMUM_NOTES = 48;
constexpr int NOTE_LENGTH = 128;
constexpr int GPU_TOKENS = 16;

struct State {
    // The second being summed up.
    Counters second;
    int64_t second_started;
    LayerKind layer_kinds[MAXIMUM_LAYER_KINDS];
    int layer_kind_count;
    SizeCount surface_sizes[MAXIMUM_SIZES];
    int surface_size_count;

    // What happened since the frame before the one being made.
    Counters frame;
    char notes[MAXIMUM_NOTES][NOTE_LENGTH];
    int note_count;
    int notes_left_out;

    int64_t last_frame_submitted;
    int late_frames_reported;
    int late_frames_left_out;

    int64_t tick_started;
    struct {
        uint64_t token;
        int64_t submitted;
    } gpu_tokens[GPU_TOKENS];
    int64_t last_gpu_finished;

    size_t cache_bytes;
    int cache_count;
    size_t cache_purgeable_bytes;
    size_t cache_limit_bytes;
};

State s_state;
pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;

struct Locker {
    Locker() { pthread_mutex_lock(&s_mutex); }
    ~Locker() { pthread_mutex_unlock(&s_mutex); }
};

__attribute__((format(printf, 1, 2))) void write_line(char const* format, ...)
{
    char line[1000];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    __android_log_write(ANDROID_LOG_INFO, "RubiscoDiag", line);
}

__attribute__((format(printf, 1, 2))) void note(char const* format, ...)
{
    if (s_state.note_count >= MAXIMUM_NOTES) {
        ++s_state.notes_left_out;
        return;
    }
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(s_state.notes[s_state.note_count++], NOTE_LENGTH, format, arguments);
    va_end(arguments);
}

template<typename Change>
void count(Change change)
{
    change(s_state.second);
    change(s_state.frame);
}

void write_counters(char const* title, Counters const& counters)
{
    write_line("%s frames=%u ticks=%u | tick work avg=%.1fms max=%.1fms | flush avg=%.1fms max=%.1fms | gpu avg=%.1fms max=%.1fms | releases=%u after-gpu avg=%.1fms max=%.1fms | blocked: rendering=%u frameInFlight=%u noFreeStore=%u",
        title, counters.frames, counters.ticks,
        counters.tick_work.average_ms(), counters.tick_work.longest_ms(),
        counters.flush.average_ms(), counters.flush.longest_ms(),
        counters.gpu.average_ms(), counters.gpu.longest_ms(),
        counters.releases, counters.release_after_gpu.average_ms(), counters.release_after_gpu.longest_ms(),
        counters.core[BlockedByRendering], counters.core[BlockedByFrameInFlight], counters.core[BlockedWithNoFreeStore]);
    write_line("%s memory: driver alloc=%u/%.1fMB free=%u/%.1fMB | skia alloc=%u/%.1fMB (dedicated %u/%.1fMB) calls total=%.1fms max=%.1fms | skia free calls=%u total=%.1fms max=%.1fms | cleanups freed=%u/%.1fMB total=%.1fms | backing stores=%u/%.1fMB",
        title,
        counters.device_allocations.count, counters.device_allocations.mb(),
        counters.device_frees.count, counters.device_frees.mb(),
        counters.skia_allocations.count, counters.skia_allocations.mb(),
        counters.skia_dedicated_allocations.count, counters.skia_dedicated_allocations.mb(),
        counters.skia_allocation_calls.total_ms(), counters.skia_allocation_calls.longest_ms(),
        counters.skia_free_calls.count, counters.skia_free_calls.total_ms(), counters.skia_free_calls.longest_ms(),
        counters.cleaned.count, counters.cleaned.mb(), counters.cleanup_calls.total_ms(),
        counters.backing_stores.count, counters.backing_stores.mb());
    write_line("%s tiles: because newCell=%u changedContent=%u sameContent=%u repaintedInPlace=%u | surface keptOwn=%u tookSpare=%u NEW=%u (with spares waiting %u) | batches straight=%u viaScratch=%u | scratch reused=%u NEW=%u (size changed %u) | spares dropped=%u | surfaces made=%u/%.1fMB in %.1fms | layers=%u | images copiedToTexture=%u/%.1fMB shared=%u total=%.1fms",
        title,
        counters.core[TileOfNewCell], counters.core[TileOfChangedContent], counters.core[TileOfSameContent], counters.core[TileRepaintedInItsSurface],
        counters.core[TileKeptItsSurface], counters.core[TileTookSpareSurface], counters.core[TileGotNewSurface], counters.new_tile_surfaces_with_spares_waiting,
        counters.core[BatchDrawnStraight], counters.core[BatchDrawnThroughScratch],
        counters.core[ScratchReused], counters.core[ScratchCreated], counters.scratch_created_for_another_size,
        counters.core[SpareSurfacesDropped],
        counters.surfaces.count, counters.surfaces.mb(), counters.surface_calls.total_ms(), counters.layers,
        counters.images_copied.count, counters.images_copied.mb(), counters.images_shared.count, counters.image_calls.total_ms());
}

void write_second_if_over(int64_t now)
{
    if (s_state.second_started == 0)
        s_state.second_started = now;
    if (now - s_state.second_started < SECOND)
        return;

    char title[48];
    snprintf(title, sizeof(title), "SEC %.1fs", static_cast<double>(now - s_state.second_started) / SECOND);
    write_counters(title, s_state.second);
    write_line("SEC cache: %.1fMB in %d resources, purgeable %.1fMB, limit %.1fMB | late frames not reported=%d",
        static_cast<double>(s_state.cache_bytes) / MEBIBYTE, s_state.cache_count,
        static_cast<double>(s_state.cache_purgeable_bytes) / MEBIBYTE,
        static_cast<double>(s_state.cache_limit_bytes) / MEBIBYTE, s_state.late_frames_left_out);
    for (int i = 0; i < s_state.layer_kind_count; ++i) {
        auto const& kind = s_state.layer_kinds[i];
        write_line("SEC layer %s x%u largest clip=%dx%d bounds=%dx%d", kind.name, kind.count, kind.clip_width, kind.clip_height, kind.bounds_width, kind.bounds_height);
    }
    if (s_state.surface_size_count > 0) {
        char line[900];
        int length = snprintf(line, sizeof(line), "SEC surface sizes made:");
        for (int i = 0; i < s_state.surface_size_count && length < static_cast<int>(sizeof(line)) - 32; ++i) {
            auto const& size = s_state.surface_sizes[i];
            length += snprintf(line + length, sizeof(line) - length, " %dx%d x%u", size.width, size.height, size.count);
        }
        write_line("%s", line);
    }

    s_state.second = {};
    s_state.second_started = now;
    s_state.layer_kind_count = 0;
    s_state.surface_size_count = 0;
    s_state.late_frames_reported = 0;
    s_state.late_frames_left_out = 0;
}

}

int64_t now_microseconds()
{
    timespec time {};
    clock_gettime(CLOCK_MONOTONIC, &time);
    return static_cast<int64_t>(time.tv_sec) * SECOND + time.tv_nsec / 1000;
}

void tick_began()
{
    Locker locker;
    s_state.tick_started = now_microseconds();
    count([](auto& counters) { ++counters.ticks; });
}

void tick_ended()
{
    Locker locker;
    auto now = now_microseconds();
    if (s_state.tick_started != 0) {
        auto took = now - s_state.tick_started;
        count([&](auto& counters) { counters.tick_work.add(took); });
        s_state.tick_started = 0;
    }
    write_second_if_over(now);
}

void flush_took(int64_t microseconds)
{
    Locker locker;
    count([&](auto& counters) { counters.flush.add(microseconds); });
}

void frame_submitted(uint64_t token)
{
    Locker locker;
    auto now = now_microseconds();
    auto& slot = s_state.gpu_tokens[token % GPU_TOKENS];
    slot.token = token;
    slot.submitted = now;
    count([](auto& counters) { ++counters.frames; });

    auto gap = s_state.last_frame_submitted ? now - s_state.last_frame_submitted : 0;
    if (gap >= LATE_AFTER && gap < PAUSE_AFTER) {
        if (s_state.late_frames_reported < MAXIMUM_LATE_FRAMES_REPORTED_A_SECOND) {
            ++s_state.late_frames_reported;
            char title[64];
            snprintf(title, sizeof(title), "LATE gap=%.1fms thisTickSoFar=%.1fms",
                static_cast<double>(gap) / 1000.0,
                s_state.tick_started ? static_cast<double>(now - s_state.tick_started) / 1000.0 : 0.0);
            write_counters(title, s_state.frame);
            for (int i = 0; i < s_state.note_count; ++i)
                write_line("LATE   %s", s_state.notes[i]);
            if (s_state.notes_left_out > 0)
                write_line("LATE   (%d more not kept)", s_state.notes_left_out);
        } else {
            ++s_state.late_frames_left_out;
        }
    }

    s_state.last_frame_submitted = now;
    s_state.frame = {};
    s_state.note_count = 0;
    s_state.notes_left_out = 0;
}

void gpu_work_finished(uint64_t token)
{
    Locker locker;
    auto now = now_microseconds();
    s_state.last_gpu_finished = now;
    auto& slot = s_state.gpu_tokens[token % GPU_TOKENS];
    if (slot.token != token || slot.submitted == 0)
        return;
    auto took = now - slot.submitted;
    slot.submitted = 0;
    count([&](auto& counters) { counters.gpu.add(took); });
    if (took >= 8'000)
        note("gpu took %.1fms for frame %llu", static_cast<double>(took) / 1000.0, static_cast<unsigned long long>(token));
}

void store_released()
{
    Locker locker;
    auto now = now_microseconds();
    auto after_gpu = s_state.last_gpu_finished ? now - s_state.last_gpu_finished : 0;
    count([&](auto& counters) {
        ++counters.releases;
        if (after_gpu > 0)
            counters.release_after_gpu.add(after_gpu);
    });
}

void skia_allocation(char const* what, uint64_t bytes, bool dedicated, int64_t microseconds)
{
    Locker locker;
    count([&](auto& counters) {
        counters.skia_allocations.add(bytes);
        if (dedicated)
            counters.skia_dedicated_allocations.add(bytes);
        counters.skia_allocation_calls.add(microseconds);
    });
    if (bytes >= 4 * MEBIBYTE || microseconds >= 1'000)
        note("skia %s alloc %.1fMB%s %.1fms", what, static_cast<double>(bytes) / MEBIBYTE, dedicated ? " dedicated" : "", static_cast<double>(microseconds) / 1000.0);
}

void skia_free(uint64_t bytes, int64_t microseconds)
{
    Locker locker;
    count([&](auto& counters) { counters.skia_free_calls.add(microseconds); });
    if (microseconds >= 1'000)
        note("skia free %.1fMB %.1fms", static_cast<double>(bytes) / MEBIBYTE, static_cast<double>(microseconds) / 1000.0);
}

void device_memory(bool allocated, uint64_t bytes)
{
    Locker locker;
    count([&](auto& counters) {
        if (allocated)
            counters.device_allocations.add(bytes);
        else
            counters.device_frees.add(bytes);
    });
}

void surface_created(int width, int height, int64_t microseconds)
{
    Locker locker;
    auto bytes = static_cast<uint64_t>(width) * height * 4;
    count([&](auto& counters) {
        counters.surfaces.add(bytes);
        counters.surface_calls.add(microseconds);
    });
    bool counted = false;
    for (int i = 0; i < s_state.surface_size_count && !counted; ++i) {
        auto& size = s_state.surface_sizes[i];
        if (size.width == width && size.height == height) {
            ++size.count;
            counted = true;
        }
    }
    if (!counted && s_state.surface_size_count < MAXIMUM_SIZES)
        s_state.surface_sizes[s_state.surface_size_count++] = { width, height, 1 };
    if (bytes >= 2 * MEBIBYTE)
        note("surface %dx%d %.1fms", width, height, static_cast<double>(microseconds) / 1000.0);
}

void layer_opened(char const* kind, char const* filter, int clip_width, int clip_height, int bounds_width, int bounds_height)
{
    Locker locker;
    count([](auto& counters) { ++counters.layers; });
    char name[80];
    snprintf(name, sizeof(name), "%s filter=%s", kind, filter ? filter : "none");
    LayerKind* found = nullptr;
    for (int i = 0; i < s_state.layer_kind_count && !found; ++i) {
        if (strcmp(s_state.layer_kinds[i].name, name) == 0)
            found = &s_state.layer_kinds[i];
    }
    if (!found && s_state.layer_kind_count < MAXIMUM_LAYER_KINDS) {
        found = &s_state.layer_kinds[s_state.layer_kind_count++];
        *found = {};
        snprintf(found->name, sizeof(found->name), "%s", name);
    }
    if (found) {
        ++found->count;
        if (static_cast<int64_t>(clip_width) * clip_height > static_cast<int64_t>(found->clip_width) * found->clip_height) {
            found->clip_width = clip_width;
            found->clip_height = clip_height;
        }
        if (static_cast<int64_t>(bounds_width) * bounds_height > static_cast<int64_t>(found->bounds_width) * found->bounds_height) {
            found->bounds_width = bounds_width;
            found->bounds_height = bounds_height;
        }
    }
    if (static_cast<int64_t>(clip_width) * clip_height >= 512 * 1024)
        note("layer %s clip=%dx%d bounds=%dx%d", name, clip_width, clip_height, bounds_width, bounds_height);
}

void image_prepared(int width, int height, bool copied_into_a_texture, int64_t microseconds)
{
    Locker locker;
    auto bytes = static_cast<uint64_t>(width) * height * 4;
    count([&](auto& counters) {
        if (copied_into_a_texture)
            counters.images_copied.add(bytes);
        else
            counters.images_shared.add(bytes);
        counters.image_calls.add(microseconds);
    });
    if (bytes >= MEBIBYTE || microseconds >= 1'000)
        note("image %dx%d %s %.1fms", width, height, copied_into_a_texture ? "copied to texture" : "not copied", static_cast<double>(microseconds) / 1000.0);
}

void cache_usage(size_t bytes, int resource_count, size_t purgeable_bytes, size_t limit_bytes)
{
    Locker locker;
    s_state.cache_bytes = bytes;
    s_state.cache_count = resource_count;
    s_state.cache_purgeable_bytes = purgeable_bytes;
    s_state.cache_limit_bytes = limit_bytes;
}

void cache_cleanup(char const* kind, size_t bytes_before, size_t bytes_after, int64_t microseconds)
{
    Locker locker;
    auto freed = bytes_before > bytes_after ? bytes_before - bytes_after : 0;
    count([&](auto& counters) {
        if (freed > 0)
            counters.cleaned.add(freed);
        counters.cleanup_calls.add(microseconds);
    });
    if (freed >= MEBIBYTE || microseconds >= 1'000) {
        note("cleanup %s freed %.1fMB (cache %.1fMB) %.1fms", kind, static_cast<double>(freed) / MEBIBYTE, static_cast<double>(bytes_after) / MEBIBYTE, static_cast<double>(microseconds) / 1000.0);
        write_line("CLEANUP %s freed %.1fMB, cache %.1fMB -> %.1fMB, %.1fms", kind, static_cast<double>(freed) / MEBIBYTE,
            static_cast<double>(bytes_before) / MEBIBYTE, static_cast<double>(bytes_after) / MEBIBYTE, static_cast<double>(microseconds) / 1000.0);
    }
}

void backing_store_created(int width, int height, int64_t microseconds)
{
    Locker locker;
    auto bytes = static_cast<uint64_t>(width) * height * 4;
    count([&](auto& counters) { counters.backing_stores.add(bytes); });
    note("backing store %dx%d %.1fms", width, height, static_cast<double>(microseconds) / 1000.0);
    write_line("BACKINGSTORE %dx%d %.1fms", width, height, static_cast<double>(microseconds) / 1000.0);
}

#else

int64_t now_microseconds() { return 0; }
void tick_began() { }
void tick_ended() { }
void flush_took(int64_t) { }
void frame_submitted(uint64_t) { }
void gpu_work_finished(uint64_t) { }
void store_released() { }
void skia_allocation(char const*, uint64_t, bool, int64_t) { }
void skia_free(uint64_t, int64_t) { }
void device_memory(bool, uint64_t) { }
void surface_created(int, int, int64_t) { }
void layer_opened(char const*, char const*, int, int, int, int) { }
void image_prepared(int, int, bool, int64_t) { }
void cache_usage(size_t, int, size_t, size_t) { }
void cache_cleanup(char const*, size_t, size_t, int64_t) { }
void backing_store_created(int, int, int64_t) { }

#endif

}

extern "C" void rubisco_diag_core_event([[maybe_unused]] uint32_t kind, [[maybe_unused]] int32_t width, [[maybe_unused]] int32_t height, [[maybe_unused]] int32_t first, [[maybe_unused]] int32_t second)
{
#ifdef __ANDROID__
    using namespace Compositor::RubiscoDiag;
    if (kind == 0 || kind >= CoreKindCount)
        return;
    Locker locker;
    count([&](auto& counters) {
        // Dropped spare surfaces come several at a time.
        counters.core[kind] += kind == SpareSurfacesDropped ? static_cast<uint32_t>(first) : 1;
        if (kind == ScratchCreated && first > 0 && (first != width || second != height))
            ++counters.scratch_created_for_another_size;
        if (kind == TileGotNewSurface && first > 0)
            ++counters.new_tile_surfaces_with_spares_waiting;
    });
    if (kind == TileGotNewSurface)
        note("tile gets NEW surface %dx%d; spares waiting=%d, of its size but busy=%d", width, height, first, second);
    else if (kind == NearestSpareSurface)
        note("  the spare surface nearest to it in size is %dx%d", width, height);
    else if (kind == ScratchCreated)
        note("scratch NEW %dx%d, was %dx%d", width, height, first, second);
#endif
}

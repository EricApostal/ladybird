/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Forward.h>
#include <AK/NonnullRefPtr.h>
#include <AK/Optional.h>
#include <AK/OwnPtr.h>
#include <AK/RefPtr.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibCore/Export.h>
#include <LibCore/Timer.h>
#include <sys/types.h>

#ifdef AK_OS_ANDROID

namespace Core {

class Timer;

// AD-HOC: Android decides how fast a core runs, and which one, from how busy the threads on it have been. A thread
//         that works in short bursts every 8 ms, as one that makes frames does, looks idle to it, and runs on a slow
//         core at a low clock, so that now and then a frame is late. Chromium's frame threads tell it what they are
//         (display priority) and how long a frame of theirs takes (the performance hint API), and are run to suit.
namespace AndroidPerformance {

// Nice -4, which Android calls THREAD_PRIORITY_DISPLAY. Does nothing when the system does not allow it.
CORE_API void raise_current_thread_to_display_priority();

CORE_API pid_t current_thread_id();

// A performance hint session for the thread that makes it, and any helpers of it that are named, which says how long
// each frame of their work has taken. Frames are not marked by the thread: it says when each begins, and the work of
// the one before is how much CPU time it used since the one before that.
class CORE_API FrameHints {
public:
    explicit FrameHints(Vector<pid_t> helper_thread_ids = {});
    ~FrameHints();

    // How often a frame comes. The session is made on the first frame after this is known.
    void set_frame_interval(AK::Duration);

    // Call on the thread, as each frame begins.
    void frame_began();

    // Call on the same thread, when the GPU work of the frame has finished. The frame then counts as the time from its
    // beginning to now, which is what the screen waits for, rather than the CPU time alone, which leaves out the GPU's
    // share and tells the system that the frame is cheaper than it is.
    void frame_ended();

private:
    struct Session;

    void close_session();

    Vector<pid_t> m_helper_thread_ids;
    pid_t m_thread_id { 0 };
    AK::Duration m_frame_interval;
    OwnPtr<Session> m_session;
    RefPtr<Timer> m_idle_timer;
    Optional<MonotonicTime> m_previous_frame_time;
    i64 m_previous_cpu_nanoseconds { 0 };
    Optional<MonotonicTime> m_unreported_frame_start;
};

}

}

#endif

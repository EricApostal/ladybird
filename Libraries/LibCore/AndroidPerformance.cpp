/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Debug.h>
#include <AK/Format.h>
#include <LibCore/AndroidPerformance.h>
#include <LibCore/Timer.h>
#include <dlfcn.h>
#include <errno.h>
#include <sys/resource.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef AK_OS_ANDROID

namespace Core::AndroidPerformance {

// How long without a frame ends the session. The system only has so many of them for an app, and a page that is not
// being drawn should not hold one.
static constexpr int idle_close_delay_ms = 1500;
// A frame a good while after the one before is the first of a burst, not the answer to it.
static constexpr int longest_frame_gap_in_intervals = 4;
static constexpr int display_priority_nice = -4;

// The performance hint API of the NDK (API level 33), looked up at run time, so that a device or a build without it
// goes on as before.
struct HintApi {
    using GetManager = void* (*)();
    using CreateSession = void* (*)(void*, int32_t const*, size_t, int64_t);
    using UpdateTarget = int (*)(void*, int64_t);
    using ReportActual = int (*)(void*, int64_t);
    using CloseSession = void (*)(void*);

    GetManager get_manager { nullptr };
    CreateSession create_session { nullptr };
    UpdateTarget update_target { nullptr };
    ReportActual report_actual { nullptr };
    CloseSession close_session { nullptr };
    void* manager { nullptr };

    bool usable() const { return manager && create_session && update_target && report_actual && close_session; }
};

static HintApi const& hint_api()
{
    static HintApi api = [] {
        HintApi api;
        void* library = dlopen("libandroid.so", RTLD_NOW | RTLD_NOLOAD);
        if (!library)
            library = dlopen("libandroid.so", RTLD_NOW);
        if (!library)
            return api;
        api.get_manager = reinterpret_cast<HintApi::GetManager>(dlsym(library, "APerformanceHint_getManager"));
        api.create_session = reinterpret_cast<HintApi::CreateSession>(dlsym(library, "APerformanceHint_createSession"));
        api.update_target = reinterpret_cast<HintApi::UpdateTarget>(dlsym(library, "APerformanceHint_updateTargetWorkDuration"));
        api.report_actual = reinterpret_cast<HintApi::ReportActual>(dlsym(library, "APerformanceHint_reportActualWorkDuration"));
        api.close_session = reinterpret_cast<HintApi::CloseSession>(dlsym(library, "APerformanceHint_closeSession"));
        if (api.get_manager)
            api.manager = api.get_manager();
        return api;
    }();
    return api;
}

pid_t current_thread_id()
{
    return gettid();
}

void raise_current_thread_to_display_priority()
{
    if (setpriority(PRIO_PROCESS, gettid(), display_priority_nice) != 0)
        dbgln("AndroidPerformance: thread {} stays at its priority: {}", gettid(), strerror(errno));
    else
        dbgln("AndroidPerformance: thread {} is at display priority", gettid());
}

static i64 current_thread_cpu_nanoseconds()
{
    timespec time {};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) != 0)
        return 0;
    return static_cast<i64>(time.tv_sec) * 1'000'000'000 + time.tv_nsec;
}

struct FrameHints::Session {
    AK_ALLOC_WITH_KMALLOC;
    void* handle { nullptr };
};

FrameHints::FrameHints(Vector<pid_t> helper_thread_ids)
    : m_helper_thread_ids(move(helper_thread_ids))
    , m_thread_id(gettid())
{
}

FrameHints::~FrameHints()
{
    if (m_idle_timer)
        m_idle_timer->stop();
    close_session();
}

void FrameHints::set_frame_interval(AK::Duration interval)
{
    if (interval <= AK::Duration::zero() || interval == m_frame_interval)
        return;
    m_frame_interval = interval;
    if (m_session)
        hint_api().update_target(m_session->handle, interval.to_nanoseconds());
}

void FrameHints::close_session()
{
    if (!m_session)
        return;
    hint_api().close_session(m_session->handle);
    m_session = nullptr;
    m_previous_frame_time.clear();
    m_unreported_frame_start.clear();
}

void FrameHints::frame_began()
{
    if (m_frame_interval <= AK::Duration::zero())
        return;
    auto const& api = hint_api();
    if (!api.usable())
        return;

    auto now = MonotonicTime::now();
    auto cpu = current_thread_cpu_nanoseconds();

    if (!m_session) {
        Vector<int32_t> thread_ids;
        thread_ids.append(m_thread_id);
        for (auto id : m_helper_thread_ids)
            thread_ids.append(id);
        auto* handle = api.create_session(api.manager, thread_ids.data(), thread_ids.size(), m_frame_interval.to_nanoseconds());
        static bool reported = false;
        if (!reported) {
            reported = true;
            dbgln("AndroidPerformance: performance hint session for {} thread(s): {}", thread_ids.size(), handle ? "made"sv : "refused"sv);
        }
        if (handle) {
            m_session = make<Session>();
            m_session->handle = handle;
        }
    }

    if (m_session && m_previous_frame_time.has_value()) {
        auto gap = now - *m_previous_frame_time;
        auto work = cpu - m_previous_cpu_nanoseconds;
        // A frame whose end was reported has been reported already, with the GPU's time in it.
        if (m_unreported_frame_start.has_value() && gap.to_nanoseconds() <= m_frame_interval.to_nanoseconds() * longest_frame_gap_in_intervals && work > 0)
            api.report_actual(m_session->handle, work);
    }
    m_unreported_frame_start = now;
    m_previous_frame_time = now;
    m_previous_cpu_nanoseconds = cpu;

    if (!m_idle_timer) {
        m_idle_timer = Timer::create_single_shot(AK::Duration::from_milliseconds(idle_close_delay_ms), [this] {
            close_session();
        });
    }
    m_idle_timer->restart();
}

void FrameHints::frame_ended()
{
    if (!m_session || !m_unreported_frame_start.has_value())
        return;
    auto duration = MonotonicTime::now() - *m_unreported_frame_start;
    m_unreported_frame_start.clear();
    if (duration.to_nanoseconds() <= 0 || duration.to_nanoseconds() > m_frame_interval.to_nanoseconds() * longest_frame_gap_in_intervals)
        return;
    hint_api().report_actual(m_session->handle, duration.to_nanoseconds());
}

}

#endif

/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibMediaCodecs/CodedFrame.h>
#include <LibMediaCodecs/FFmpeg/VideoFramesAwaitingOutput.h>

namespace Media::FFmpeg {

// Frames that FFmpeg never output, such as ones it drops for corruption, stop being kept once this many later ones
// have gone in.
static constexpr u64 MAXIMUM_FRAMES_AWAITING_OUTPUT = 256;

DecoderErrorOr<u64> VideoFramesAwaitingOutput::add(CodedFrame const& coded_frame, DecodeIntent intent)
{
#ifdef AK_OS_ANDROID
    // AD-HOC: Android's decoders take what is handed to them as a time, and some order or pace their output by it. So
    //         the key is the frame's own time, offset to stay positive, and nudged where two frames share one.
    static constexpr i64 key_offset = 1'000'000'000;
    auto key = static_cast<u64>(max<i64>(0, coded_frame.presentation_timestamp().to_microseconds() + key_offset));
    while (m_frames.contains(key))
        ++key;
    if (m_frames.size() >= MAXIMUM_FRAMES_AWAITING_OUTPUT) {
        dbgln("FFmpeg: {} frames were never output", m_frames.size());
        m_frames.clear();
    }
#else
    auto key = m_next_key++;
    if (m_frames.size() >= MAXIMUM_FRAMES_AWAITING_OUTPUT) {
        auto stale_frame_count = m_frames.size();
        m_frames.remove_all_matching([&](u64 frame_key, auto const&) { return frame_key + MAXIMUM_FRAMES_AWAITING_OUTPUT <= key; });
        stale_frame_count -= m_frames.size();
        if (stale_frame_count > 0)
            dbgln("FFmpeg: {} frames were never output", stale_frame_count);
    }
#endif
    auto const& high_dynamic_range_metadata = m_bitstream_metadata_tracker.apply_coded_frame(coded_frame);
    DECODER_TRY_ALLOC(m_frames.try_set(key, { coded_frame.presentation_timestamp(), coded_frame.duration(), intent, high_dynamic_range_metadata, m_bitstream_metadata_tracker.alpha_type_declared_by_frame(), m_bitstream_metadata_tracker.alpha_type_of_configuration() }));
    return key;
}

Optional<VideoFramesAwaitingOutput::Frame> VideoFramesAwaitingOutput::take(i64 key)
{
    auto frame = m_frames.take(static_cast<u64>(key));
    if (!frame.has_value())
        return {};
    if (frame.value().declared_alpha_type.has_value())
        m_alpha_type_in_output_order = frame.value().declared_alpha_type;
    frame.value().alpha_type = m_alpha_type_in_output_order.value_or(frame.value().alpha_type);
    return frame;
}

}

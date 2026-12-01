/*
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

// AD-HOC: Reads the size of a video from the parameter sets that come with it, for a decoder that has to be told the
//         size before it opens, as Android's does. The decoders that Ladybird builds in find it in the same data
//         themselves, so none of them needs this.

#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/Types.h>
#include <AK/Vector.h>
#include <LibMediaCodecs/CodecID.h>

namespace Media {

struct CodedVideoSize {
    u32 width { 0 };
    u32 height { 0 };
};

namespace ParameterSetDimensions {

// Reads bits from the front of some bytes, most significant first.
class BitReader {
public:
    explicit BitReader(ReadonlyBytes data)
        : m_data(data)
    {
    }

    Optional<u32> read_bit()
    {
        if (m_position >= m_data.size() * 8)
            return {};
        auto bit = (m_data[m_position / 8] >> (7 - m_position % 8)) & 1;
        m_position++;
        return static_cast<u32>(bit);
    }

    Optional<u32> read_bits(u8 count)
    {
        u32 value = 0;
        for (u8 i = 0; i < count; i++) {
            auto bit = read_bit();
            if (!bit.has_value())
                return {};
            value = (value << 1) | *bit;
        }
        return value;
    }

    bool skip_bits(size_t count)
    {
        if (m_position + count > m_data.size() * 8)
            return false;
        m_position += count;
        return true;
    }

    // An unsigned Exp-Golomb code.
    Optional<u32> read_ue()
    {
        u8 zeros = 0;
        while (true) {
            auto bit = read_bit();
            if (!bit.has_value())
                return {};
            if (*bit == 1)
                break;
            if (++zeros > 31)
                return {};
        }
        auto rest = read_bits(zeros);
        if (!rest.has_value())
            return {};
        return ((1u << zeros) - 1) + *rest;
    }

    // A signed Exp-Golomb code. Only whether it was there is of use here.
    Optional<i32> read_se()
    {
        auto code = read_ue();
        if (!code.has_value())
            return {};
        auto magnitude = static_cast<i32>((*code + 1) / 2);
        return (*code & 1) ? magnitude : -magnitude;
    }

private:
    ReadonlyBytes m_data;
    size_t m_position { 0 };
};

// The bytes of a NAL unit's payload as the codec reads them, without the 0x03 that keeps a start code from appearing in
// them.
inline Vector<u8> remove_emulation_prevention(ReadonlyBytes payload)
{
    Vector<u8> bytes;
    bytes.ensure_capacity(payload.size());
    size_t zeros = 0;
    for (auto byte : payload) {
        if (zeros >= 2 && byte == 3) {
            zeros = 0;
            continue;
        }
        bytes.unchecked_append(byte);
        zeros = byte == 0 ? zeros + 1 : 0;
    }
    return bytes;
}

// A NAL unit of the given type: from a configuration record, which holds them each with a length, or else from a
// stream of them that start with start codes.
enum class Codec {
    H264,
    H265,
};

inline u8 nal_unit_type(Codec codec, u8 first_byte)
{
    return codec == Codec::H264 ? (first_byte & 0x1f) : ((first_byte >> 1) & 0x3f);
}

inline Optional<ReadonlyBytes> find_sps_in_configuration_record(Codec codec, ReadonlyBytes data)
{
    auto sps_type = codec == Codec::H264 ? 7 : 33;
    auto be16 = [&](size_t at) { return static_cast<size_t>((data[at] << 8) | data[at + 1]); };

    if (codec == Codec::H264) {
        // https://www.iso.org/standard/74429.html (ISO/IEC 14496-15), AVCDecoderConfigurationRecord.
        size_t position = 5;
        if (data.size() < 7)
            return {};
        auto count = data[position] & 0x1f;
        position++;
        for (auto i = 0; i < count; i++) {
            if (position + 2 > data.size())
                return {};
            auto length = be16(position);
            position += 2;
            if (length == 0 || position + length > data.size())
                return {};
            if (nal_unit_type(codec, data[position]) == sps_type)
                return data.slice(position, length);
            position += length;
        }
        return {};
    }

    // HEVCDecoderConfigurationRecord: 22 bytes, then the arrays of NAL units, each of one type.
    if (data.size() < 23)
        return {};
    size_t position = 22;
    auto arrays = data[position];
    position++;
    for (auto i = 0; i < arrays; i++) {
        if (position + 3 > data.size())
            return {};
        auto type = data[position] & 0x3f;
        auto count = be16(position + 1);
        position += 3;
        for (size_t j = 0; j < count; j++) {
            if (position + 2 > data.size())
                return {};
            auto length = be16(position);
            position += 2;
            if (length == 0 || position + length > data.size())
                return {};
            if (type == sps_type)
                return data.slice(position, length);
            position += length;
        }
    }
    return {};
}

inline Optional<ReadonlyBytes> find_sps_in_start_code_stream(Codec codec, ReadonlyBytes data)
{
    auto sps_type = codec == Codec::H264 ? 7 : 33;
    auto starts_at = [&](size_t at) { return at + 3 <= data.size() && data[at] == 0 && data[at + 1] == 0 && data[at + 2] == 1; };

    for (size_t i = 0; i + 3 < data.size(); i++) {
        if (!starts_at(i))
            continue;
        auto begin = i + 3;
        auto end = data.size();
        for (size_t j = begin; j + 3 <= data.size(); j++) {
            if (starts_at(j)) {
                end = j;
                break;
            }
        }
        // The zero that begins a four-byte start code belongs to the next unit.
        while (end > begin && data[end - 1] == 0)
            end--;
        if (end > begin && nal_unit_type(codec, data[begin]) == sps_type)
            return data.slice(begin, end - begin);
        i = begin;
    }
    return {};
}

inline Optional<ReadonlyBytes> find_sps(Codec codec, ReadonlyBytes data)
{
    if (data.size() >= 7 && data[0] == 1)
        return find_sps_in_configuration_record(codec, data);
    return find_sps_in_start_code_stream(codec, data);
}

inline bool skip_h264_scaling_list(BitReader& reader, size_t size)
{
    i32 last = 8;
    i32 next = 8;
    for (size_t i = 0; i < size; i++) {
        if (next != 0) {
            auto delta = reader.read_se();
            if (!delta.has_value())
                return false;
            next = (last + *delta + 256) % 256;
        }
        last = next == 0 ? last : next;
    }
    return true;
}

inline Optional<CodedVideoSize> checked_size(i64 width, i64 height)
{
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384)
        return {};
    return CodedVideoSize { static_cast<u32>(width), static_cast<u32>(height) };
}

// https://www.itu.int/rec/T-REC-H.264, 7.3.2.1.1: seq_parameter_set_data().
inline Optional<CodedVideoSize> h264_size_from_sps(ReadonlyBytes nal_unit)
{
    if (nal_unit.size() < 5)
        return {};
    auto rbsp = remove_emulation_prevention(nal_unit.slice(1));
    BitReader reader { rbsp.span() };

    auto profile_idc = reader.read_bits(8);
    // constraint_set flags, reserved bits, and level_idc.
    if (!profile_idc.has_value() || !reader.skip_bits(16))
        return {};
    if (!reader.read_ue().has_value()) // seq_parameter_set_id
        return {};

    u32 chroma_format_idc = 1;
    switch (*profile_idc) {
    case 100:
    case 110:
    case 122:
    case 244:
    case 44:
    case 83:
    case 86:
    case 118:
    case 128:
    case 138:
    case 139:
    case 134:
    case 135: {
        auto chroma = reader.read_ue();
        if (!chroma.has_value())
            return {};
        chroma_format_idc = *chroma;
        if (chroma_format_idc == 3 && !reader.skip_bits(1)) // separate_colour_plane_flag
            return {};
        if (!reader.read_ue().has_value() || !reader.read_ue().has_value()) // bit depths
            return {};
        if (!reader.skip_bits(1)) // qpprime_y_zero_transform_bypass_flag
            return {};
        auto has_scaling_matrix = reader.read_bit();
        if (!has_scaling_matrix.has_value())
            return {};
        if (*has_scaling_matrix) {
            for (size_t i = 0; i < (chroma_format_idc != 3 ? 8u : 12u); i++) {
                auto present = reader.read_bit();
                if (!present.has_value())
                    return {};
                if (*present && !skip_h264_scaling_list(reader, i < 6 ? 16 : 64))
                    return {};
            }
        }
        break;
    }
    default:
        break;
    }

    if (!reader.read_ue().has_value()) // log2_max_frame_num_minus4
        return {};
    auto pic_order_cnt_type = reader.read_ue();
    if (!pic_order_cnt_type.has_value())
        return {};
    if (*pic_order_cnt_type == 0) {
        if (!reader.read_ue().has_value())
            return {};
    } else if (*pic_order_cnt_type == 1) {
        if (!reader.skip_bits(1) || !reader.read_se().has_value() || !reader.read_se().has_value())
            return {};
        auto cycle_length = reader.read_ue();
        if (!cycle_length.has_value() || *cycle_length > 255)
            return {};
        for (u32 i = 0; i < *cycle_length; i++) {
            if (!reader.read_se().has_value())
                return {};
        }
    }
    if (!reader.read_ue().has_value() || !reader.skip_bits(1)) // max_num_ref_frames, gaps_in_frame_num_value_allowed_flag
        return {};

    auto width_in_macroblocks = reader.read_ue();
    auto height_in_map_units = reader.read_ue();
    auto frame_mbs_only = reader.read_bit();
    if (!width_in_macroblocks.has_value() || !height_in_map_units.has_value() || !frame_mbs_only.has_value())
        return {};
    if (!*frame_mbs_only && !reader.skip_bits(1)) // mb_adaptive_frame_field_flag
        return {};
    if (!reader.skip_bits(1)) // direct_8x8_inference_flag
        return {};

    i64 crop_left = 0;
    i64 crop_right = 0;
    i64 crop_top = 0;
    i64 crop_bottom = 0;
    auto has_cropping = reader.read_bit();
    if (!has_cropping.has_value())
        return {};
    if (*has_cropping) {
        auto left = reader.read_ue();
        auto right = reader.read_ue();
        auto top = reader.read_ue();
        auto bottom = reader.read_ue();
        if (!left.has_value() || !right.has_value() || !top.has_value() || !bottom.has_value())
            return {};
        crop_left = *left;
        crop_right = *right;
        crop_top = *top;
        crop_bottom = *bottom;
    }

    i64 crop_unit_x = chroma_format_idc == 0 ? 1 : (chroma_format_idc == 3 ? 1 : 2);
    i64 crop_unit_y = (chroma_format_idc == 1 ? 2 : 1) * (*frame_mbs_only ? 1 : 2);

    i64 width = (static_cast<i64>(*width_in_macroblocks) + 1) * 16 - crop_unit_x * (crop_left + crop_right);
    i64 height = (*frame_mbs_only ? 1 : 2) * (static_cast<i64>(*height_in_map_units) + 1) * 16 - crop_unit_y * (crop_top + crop_bottom);
    return checked_size(width, height);
}

// https://www.itu.int/rec/T-REC-H.265, 7.3.2.2.1: seq_parameter_set_rbsp().
inline Optional<CodedVideoSize> h265_size_from_sps(ReadonlyBytes nal_unit)
{
    if (nal_unit.size() < 6)
        return {};
    auto rbsp = remove_emulation_prevention(nal_unit.slice(2));
    BitReader reader { rbsp.span() };

    // sps_video_parameter_set_id.
    if (!reader.skip_bits(4))
        return {};
    auto max_sub_layers_minus1 = reader.read_bits(3);
    // sps_temporal_id_nesting_flag.
    if (!max_sub_layers_minus1.has_value() || !reader.skip_bits(1) || *max_sub_layers_minus1 > 6)
        return {};

    // profile_tier_level(1, sps_max_sub_layers_minus1): the general part takes 88 bits and the level 8.
    if (!reader.skip_bits(88 + 8))
        return {};
    bool sub_layer_profile_present[8] {};
    bool sub_layer_level_present[8] {};
    for (u32 i = 0; i < *max_sub_layers_minus1; i++) {
        auto profile = reader.read_bit();
        auto level = reader.read_bit();
        if (!profile.has_value() || !level.has_value())
            return {};
        sub_layer_profile_present[i] = *profile;
        sub_layer_level_present[i] = *level;
    }
    if (*max_sub_layers_minus1 > 0) {
        for (u32 i = *max_sub_layers_minus1; i < 8; i++) {
            if (!reader.skip_bits(2))
                return {};
        }
    }
    for (u32 i = 0; i < *max_sub_layers_minus1; i++) {
        if (sub_layer_profile_present[i] && !reader.skip_bits(88))
            return {};
        if (sub_layer_level_present[i] && !reader.skip_bits(8))
            return {};
    }

    if (!reader.read_ue().has_value()) // sps_seq_parameter_set_id
        return {};
    auto chroma_format_idc = reader.read_ue();
    if (!chroma_format_idc.has_value())
        return {};
    if (*chroma_format_idc == 3 && !reader.skip_bits(1)) // separate_colour_plane_flag
        return {};
    auto width = reader.read_ue();
    auto height = reader.read_ue();
    auto has_conformance_window = reader.read_bit();
    if (!width.has_value() || !height.has_value() || !has_conformance_window.has_value())
        return {};

    i64 crop_left = 0;
    i64 crop_right = 0;
    i64 crop_top = 0;
    i64 crop_bottom = 0;
    if (*has_conformance_window) {
        auto left = reader.read_ue();
        auto right = reader.read_ue();
        auto top = reader.read_ue();
        auto bottom = reader.read_ue();
        if (!left.has_value() || !right.has_value() || !top.has_value() || !bottom.has_value())
            return {};
        crop_left = *left;
        crop_right = *right;
        crop_top = *top;
        crop_bottom = *bottom;
    }

    i64 unit_x = (*chroma_format_idc == 1 || *chroma_format_idc == 2) ? 2 : 1;
    i64 unit_y = *chroma_format_idc == 1 ? 2 : 1;
    return checked_size(static_cast<i64>(*width) - unit_x * (crop_left + crop_right), static_cast<i64>(*height) - unit_y * (crop_top + crop_bottom));
}

}

// The size of the pictures of a video, from the data that sets its decoder up: the configuration record that a
// container holds, or parameter sets that start with start codes. Nothing for a codec that this does not read, or data
// that does not hold a size.
inline Optional<CodedVideoSize> video_size_from_codec_initialization_data(CodecID codec_id, ReadonlyBytes data)
{
    using namespace ParameterSetDimensions;
    switch (codec_id) {
    case CodecID::H264:
        if (auto sps = find_sps(Codec::H264, data); sps.has_value())
            return h264_size_from_sps(*sps);
        return {};
    case CodecID::H265:
        if (auto sps = find_sps(Codec::H265, data); sps.has_value())
            return h265_size_from_sps(*sps);
        return {};
    default:
        return {};
    }
}

}

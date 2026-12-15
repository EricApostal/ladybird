/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <LibGfx/Font/Font.h>
#include <LibGfx/Font/SystemFontMatcher.h>

#include <android/font.h>
#include <android/font_matcher.h>

namespace Gfx::SystemFontMatcher {

// The families of a page are matched against the catalog of /system/fonts, so only fallback is the platform's.
Optional<SystemFontMatch> match_family_style(StringView, u16, u16, u8)
{
    return {};
}

Optional<SystemFontMatch> match_code_point(u32 code_point, StringView, u16 weight, u16, u8 slope, bool prefer_color_emoji)
{
    if (code_point > 0x10FFFF || (code_point >= 0xD800 && code_point <= 0xDFFF))
        return {};

    Array<u16, 3> text {};
    u32 length = 0;
    if (code_point < 0x10000) {
        text[length++] = static_cast<u16>(code_point);
    } else {
        text[length++] = static_cast<u16>(0xD800 + ((code_point - 0x10000) >> 10));
        text[length++] = static_cast<u16>(0xDC00 + ((code_point - 0x10000) & 0x3FF));
    }
    // https://www.unicode.org/reports/tr51/#Emoji_Variation_Sequences
    // The emoji presentation selector asks for a color emoji font.
    if (prefer_color_emoji)
        text[length++] = 0xFE0F;

    auto* matcher = AFontMatcher_create();
    AFontMatcher_setStyle(matcher, clamp<u16>(weight, 1, 1000), slope != 0);
    auto* font = AFontMatcher_match(matcher, "sans-serif", text.data(), length, nullptr);
    AFontMatcher_destroy(matcher);

    auto file = loadable_file({ AFont_getFontFilePath(font), strlen(AFont_getFontFilePath(font)) }, AFont_getCollectionIndex(font));
    AFont_close(font);
    if (!file.has_value())
        return {};

    // Android answers with a font even where none has the code point.
    auto typeface = load(*file);
    if (typeface.is_error() || !typeface.value()->font(1, {})->horizontal_advance_of_code_point(code_point).has_value())
        return {};
    return SystemFontMatch { file.release_value() };
}

// The matcher of the platform answers for the font that the text is in, not for a family's own fallback list.
bool code_point_match_depends_on_base_family()
{
    return false;
}

Optional<Utf16FlyString> resolve_family(StringView, u16, u8)
{
    return {};
}

}

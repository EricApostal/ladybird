/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/CrashHandler.h>

namespace Core::CrashHandler {

ErrorOr<void> initialize(Handle const&)
{
    return Error::from_string_literal("Native crash capture is not implemented on this platform");
}

ErrorOr<void> initialize(int)
{
    return Error::from_string_literal("Native crash capture is not implemented on this platform");
}

#if defined(AK_OS_LINUX) || defined(AK_OS_MACOS)
// AD-HOC: AK_OS_LINUX is true on Android, which CMake's LINUX is not, so Android builds this file and the callers of the
//         declarations above still link.
void record_vulkan_device(StringView)
{
}

void record_webgl_device(StringView, StringView)
{
}
#endif

void refresh_loaded_images()
{
}

void set_main_error_detail(StringView)
{
}

}

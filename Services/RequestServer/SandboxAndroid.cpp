/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <RequestServer/Sandbox.h>

namespace RequestServer {

// AD-HOC: Android's compiler defines AK_OS_LINUX, so the header expects a sandbox of Linux's kind, while its CMake does
//         not count as Linux. Android confines the processes of an app itself.
ErrorOr<void> apply_sandbox(StringView, Vector<ByteString> const&, Vector<ByteString> const&, Optional<StringView>)
{
    return {};
}

}

/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibSandbox/FileBroker.h>

namespace Sandbox {

// AD-HOC: Android's compiler defines AK_OS_LINUX, so Sandbox.cpp has restrict_filesystem() and its call to the broker,
//         while its CMake does not count as Linux and builds no broker. Nothing on Android restricts the file system,
//         but the engine's shared library keeps every function, and has to link.
ErrorOr<void> start_file_broker(ReadonlySpan<PathRule>)
{
    return Error::from_string_literal("There is no file broker on Android");
}

}

/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Platform.h>
#include <AK/StringView.h>
#include <LibIPC/Forward.h>

#if defined(AK_OS_IOS)
#    include <LibCore/MachPort.h>
#elif defined(AK_OS_WINDOWS)
#    include <LibCore/Handle.h>
#endif

namespace IPC {

// Takes over the connection to the Browser that this process was spawned with. On Windows, this also takes over the
// line to the Browser's handle broker, which becomes this process's HandleBroker.
ErrorOr<NonnullOwnPtr<Transport>> take_over_startup_transport(StringView mach_server_name);

#if defined(AK_OS_IOS)
// A helper on iOS is an extension of the app, which has no server to ask for its transport. Whatever runs the extension
// swaps the ports with the app and hands them over here, before it calls the service's main.
void set_startup_transport_ports(Core::MachPort receive_right, Core::MachPort send_right);
#endif

#if defined(AK_OS_WINDOWS)
ErrorOr<Core::Handle> take_over_startup_descriptor();

// Takes over the line to the Browser's handle broker, if this process was spawned with one and has not taken it over
// yet. A process that enters a sandbox does this first, because from then on the broker is how it gets its pipes, and
// the files it may still open.
ErrorOr<void> take_over_startup_handle_broker();
#endif

}

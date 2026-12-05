/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibIPC/StartupTransport.h>
#include <LibIPC/Transport.h>

#if defined(AK_OS_MACOS)
#    include <LibIPC/TransportBootstrapMach.h>
#elif defined(AK_OS_IOS)
#    include <AK/NeverDestroyed.h>
#    include <AK/Optional.h>
#else
#    include <LibCore/InheritedHandles.h>
#endif

#if !defined(AK_OS_MACOS) && !defined(AK_OS_WINDOWS)
#    include <LibCore/Socket.h>
#endif

#if defined(AK_OS_WINDOWS)
#    include <LibCore/AccessBroker.h>
#    include <LibIPC/HandleBroker.h>
#endif

namespace IPC {

#if defined(AK_OS_MACOS)

ErrorOr<NonnullOwnPtr<Transport>> take_over_startup_transport(StringView mach_server_name)
{
    auto ports = TRY(bootstrap_transport_from_mach_server(mach_server_name));
    return Transport::create(move(ports.receive_right), move(ports.send_right));
}

#elif defined(AK_OS_IOS)

struct StartupPorts {
    Core::MachPort receive_right;
    Core::MachPort send_right;
};

static NeverDestroyed<Optional<StartupPorts>> s_startup_ports;

void set_startup_transport_ports(Core::MachPort receive_right, Core::MachPort send_right)
{
    *s_startup_ports = StartupPorts { move(receive_right), move(send_right) };
}

// RequestServer is written in Rust, which takes the ports from here and keeps them.
extern "C" bool ipc_ios_take_startup_transport_ports(mach_port_t* receive_right, mach_port_t* send_right);
extern "C" bool ipc_ios_take_startup_transport_ports(mach_port_t* receive_right, mach_port_t* send_right)
{
    if (!s_startup_ports->has_value())
        return false;
    auto ports = s_startup_ports->release_value();
    *receive_right = ports.receive_right.release();
    *send_right = ports.send_right.release();
    return true;
}

ErrorOr<NonnullOwnPtr<Transport>> take_over_startup_transport(StringView)
{
    if (!s_startup_ports->has_value())
        return Error::from_string_literal("The app has not given this process its ports");
    auto ports = s_startup_ports->release_value();
    return Transport::create(move(ports.receive_right), move(ports.send_right));
}

#else

#    if defined(AK_OS_WINDOWS)
// NB: A process takes over what it was spawned with on its main thread, before it starts any other.
static bool s_took_over_handle_broker { false };

ErrorOr<void> take_over_startup_handle_broker()
{
    if (s_took_over_handle_broker)
        return {};

    auto channel = TRY(Core::take_inherited_handle("handle-broker"sv));
    auto broker = TRY(HandleBrokerClient::create(move(channel)));
    // NB: The broker lives for as long as this process does.
    Core::AccessBroker::install(*broker);
    HandleBroker::install(move(broker));
    s_took_over_handle_broker = true;
    return {};
}

ErrorOr<Core::Handle> take_over_startup_descriptor()
{
    TRY(take_over_startup_handle_broker());
    return Core::take_inherited_handle("ipc"sv);
}
#    endif

ErrorOr<NonnullOwnPtr<Transport>> take_over_startup_transport(StringView)
{
#    if defined(AK_OS_WINDOWS)
    return Transport::adopt_pipe(TRY(take_over_startup_descriptor()));
#    else
    auto socket = TRY(Core::LocalSocket::adopt(TRY(Core::take_inherited_socket("ipc"sv))));
    return Transport::from_socket(move(socket));
#    endif
}

#endif

}

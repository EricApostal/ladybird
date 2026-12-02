/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibFetch/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibJS/Runtime/VM.h>
#include <LibWeb/HTML/ExtensionHooks.h>

namespace Web::HTML {

static ExtensionHooks* s_extension_hooks = nullptr;

ExtensionHooks* ExtensionHooks::the()
{
    return s_extension_hooks;
}

void ExtensionHooks::install(ExtensionHooks* hooks)
{
    s_extension_hooks = hooks;
}

Optional<String> ExtensionHooks::content_script_extension_running()
{
    auto* hooks = the();
    if (!hooks)
        return {};
    auto& vm = JS::VM::the();
    if (!vm.has_running_execution_context())
        return {};
    auto* realm = vm.current_realm();
    if (!realm)
        return {};
    return hooks->content_script_extension(*realm);
}

}

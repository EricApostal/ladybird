/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibFetch/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibJS/Module.h>
#include <LibJS/Runtime/Realm.h>
#include <LibJS/Runtime/VM.h>
#include <LibWeb/HTML/ExtensionHooks.h>

// NB: Both are defined in the Rust bindings, whose symbols only LibWeb itself can reach: a Windows DLL does not export
//     them to the processes that link it.
extern "C" {
// Defined in Libraries/LibWeb/Bindings/Rust/src/html/environments.rs.
void* web_html_realm_of_realm_execution_context(GC::Cell*);
// Defined in Libraries/LibWeb/Bindings/Rust/src/html/scripts.rs.
void* web_html_parse_extension_module(JS::Realm&, FlatPtr filename, FlatPtr source);
}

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

JS::Realm& ExtensionHooks::realm_of_content_script_world(GC::Cell& realm_execution_context)
{
    return *static_cast<JS::Realm*>(web_html_realm_of_realm_execution_context(&realm_execution_context));
}

GC::Ptr<JS::Module> ExtensionHooks::parse_module(JS::Realm& realm, Utf16String const& filename, Utf16String const& source)
{
    return static_cast<JS::Module*>(web_html_parse_extension_module(realm, filename.raw_identity(), source.raw_identity()));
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

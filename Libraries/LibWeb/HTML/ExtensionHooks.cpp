/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibFetch/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibJS/Module.h>
#include <LibJS/Runtime/Realm.h>
#include <LibJS/Runtime/VM.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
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

// Called by the HTML and XML parsers, in Libraries/LibWeb/Rust/src/html.
extern "C" void web_html_extension_document_element_inserted(DOM::Document&);

extern "C" void web_html_extension_document_element_inserted(DOM::Document& document)
{
    if (auto* hooks = ExtensionHooks::the())
        hooks->document_element_inserted(document);
}

ExtensionHooks* ExtensionHooks::the()
{
    return s_extension_hooks;
}

void ExtensionHooks::install(ExtensionHooks* hooks)
{
    s_extension_hooks = hooks;
}

JS::Realm& ExtensionHooks::realm_of_execution_context(GC::Cell& realm_execution_context)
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
    if (javascript_execution_context_stack_is_empty())
        return {};
    auto realm = JS::VM::the().running_execution_context().realm();
    if (!realm)
        return {};
    return hooks->content_script_extension(*realm);
}

}

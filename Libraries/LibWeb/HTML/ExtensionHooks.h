/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <AK/Utf16View.h>
#include <AK/Vector.h>
#include <LibFetch/Fetch/Engine/ExtensionInterception.h>
#include <LibGC/Function.h>
#include <LibHTTP/Header.h>
#include <LibJS/Forward.h>
#include <LibJS/Module.h>
#include <LibJS/Runtime/Completion.h>
#include <LibURL/Forward.h>
#include <LibURL/URL.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/Page/PageId.h>

namespace Web::HTML {

// Lets an embedder react to documents coming and going without LibWeb knowing what it does with them. Browser
// extensions use it to run content scripts.
class WEB_API ExtensionHooks {
public:
    virtual ~ExtensionHooks() = default;

    // The document has its window, URL and origin, and has not started parsing yet.
    virtual void document_did_start(DOM::Document&) = 0;

    // The document is being destroyed. Whatever was held on its behalf must be released now.
    virtual void document_will_be_destroyed(DOM::Document&) = 0;

    // The contents of a file of a browser extension, as the browser process read them.
    struct ExtensionResource {
        ByteBuffer data;
        Optional<time_t> modified_time;
    };

    // The document got its root element. This is when a browser extension's document_start scripts run, before the
    // parser adds anything to it and so before any script of the page's.
    virtual void document_element_inserted(DOM::Document&) = 0;

    // The uuid of the extension whose content script world `realm` is, if it is one.
    virtual Optional<String> content_script_extension(JS::Realm& realm) = 0;

    // The same, of the code that is running, if any is. What a page's policies forbid its own scripts, a content script
    // may do, as in Firefox.
    static Optional<String> content_script_extension_running();

    // Whether a document of `requesting_origin` (null when the request has no origin) may load the extension resource
    // that `url` names. An extension's own pages may; a web page may only reach what the extension made web accessible.
    virtual bool allows_extension_resource(URL::URL const& url, URL::Origin const* requesting_origin) = 0;

    // Whether the extension whose pages have `origin` was granted the host of `url`, which lets those pages read
    // from it without CORS.
    virtual bool allows_cross_origin_request(URL::Origin const& origin, URL::URL const& url) = 0;

    // Reads the file that a `moz-extension:` URL names. The browser process does, because this process may not read
    // the extension's files, so the answer arrives later. The callback is given null when the file cannot be read.
    virtual void load_extension_resource(URL::URL const& url, PageId, Function<void(Optional<ExtensionResource>)> callback) = 0;

    // Called with an imported module, or with what to reject the import() with.
    using ModuleLoadCompletion = GC::Function<void(JS::ThrowCompletionOr<GC::Ref<JS::Module>>)>;

    // An import() made in `realm`. If that is the world of an extension's content scripts, this takes the import over
    // and returns true, calling `on_loaded` now or later. Such a world imports files of its extension, as modules of
    // its own, which the loading of a page's modules knows nothing about.
    virtual bool load_extension_module(JS::Realm&, Utf16View specifier, GC::Ref<ModuleLoadCompletion> on_loaded) = 0;

    // A request an extension's `webRequest` listener is shown, and what the extensions decided about it.
    using InterceptedRequest = Fetch::Engine::ExtensionInterceptedRequest;
    using InterceptVerdict = Fetch::Engine::ExtensionInterceptVerdict;

    // Whether any extension wants to see requests, so that the common case costs nothing.
    virtual bool wants_request_interception() = 0;

    // The same for the headers of responses.
    virtual bool wants_response_interception() = 0;

    // Asks the browser what its extensions want done with `request`. The answer arrives later, and the request is
    // held until it does.
    virtual void intercept_request(InterceptedRequest, Function<void(InterceptVerdict)>) = 0;

    // The `webRequest` resource type of a request: what it is a request for.

    // The realm of a realm execution context: an environment settings object's, or a content script world's, as
    // Bindings::realm_execution_context_of_wrapper_world_for_window() returns it.
    static JS::Realm& realm_of_execution_context(GC::Cell& realm_execution_context);

    // Parses a module of an extension in `realm`. Returns null if the source does not parse.
    static GC::Ptr<JS::Module> parse_module(JS::Realm&, Utf16String const& filename, Utf16String const& source);

    // The installed hooks, or null when the embedder installed none.
    static ExtensionHooks* the();
    static void install(ExtensionHooks*);
};

}

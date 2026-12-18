/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/RefCounted.h>
#include <AK/RefPtr.h>
#include <AK/StringView.h>
#include <LibCore/ImmutableBytes.h>
#include <LibFetch/Export.h>
#include <LibFetch/Fetch/Engine/ExtensionInterception.h>
#include <LibFetch/Fetch/Engine/NetworkLoadRequest.h>
#include <LibFetch/Fetch/Engine/NetworkTransportHandle.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/CacheState.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/RequestClient.h>
#include <LibRequests/RequestTimingInfo.h>
#include <LibURL/Origin.h>
#include <LibWebCommon/Fetch/Engine/Ids.h>

namespace Web::Fetch::Infrastructure {

class Request;

}

namespace Web::Fetch::Engine {

// Loads the requests of one fetch's network step.
class FETCH_API NetworkLoader : public RefCounted<NetworkLoader> {
public:
    // A callback's transport is that of the RequestServer request the load started, or null if it started none.
    using OnHeadersReceived = Function<void(NetworkTransportHandle*, HTTP::HeaderList const& response_headers, Optional<u32> status_code, Optional<String> const& reason_phrase, Requests::CacheState cache_state)>;
    using OnDataReceived = Function<void(NetworkTransportHandle*, Requests::ResponseData data)>;
    using OnCachedBodyAvailable = Function<void(Core::ImmutableBytes data)>;

    // What RequestServer reported at the end of the request a load started.
    struct NetworkRequestEnd {
        RequestId request_id;
        TransportId transport_id;
        u64 total_size { 0 };
        Optional<Requests::NetworkError> network_error;
    };
    using OnComplete = Function<void(bool success, Requests::RequestTimingInfo const& timing_info, Optional<StringView> error_message, Optional<NetworkRequestEnd> const& network_request_end)>;

    virtual ~NetworkLoader() = default;

    [[nodiscard]] virtual bool can_load() const = 0;
    virtual bool content_blocking_enabled_for_url(Optional<URL::URL> const&) const { return false; }
    virtual bool allows_content_blocker_redirects() const { return true; }
    virtual void did_block_resource(URL::URL const&, Optional<Infrastructure::Request::Destination> const&) { }

    virtual RefPtr<NetworkTransportHandle> load(NetworkLoadRequest&, OnHeadersReceived, OnDataReceived, OnCachedBodyAvailable, OnComplete, Requests::RequestClient::TransferLease) = 0;

    // AD-HOC: What browser extensions have to say about the fetch's requests. Extensions are the embedder's, which the
    //         loader reaches and the fetch engine does not. A loader that reaches none answers no to everything.

    // Whether a document of `requesting_origin` (null when the request has no origin) may load the extension resource
    // that `url` names. An extension's own pages may; a web page may only reach what the extension made web accessible.
    virtual bool allows_extension_resource(URL::URL const&, [[maybe_unused]] URL::Origin const* requesting_origin) { return false; }
    // Whether the extension whose pages have `origin` was granted the host of `url`, which lets those pages read from
    // it without CORS.
    virtual bool allows_cross_origin_extension_request(URL::Origin const&, URL::URL const&) { return false; }
    // Whether any extension wants to see requests before they are sent, and the headers of responses.
    virtual bool wants_extension_request_interception() { return false; }
    virtual bool wants_extension_response_interception() { return false; }
    // Asks what the extensions want done with a request, or with its response. The answer may arrive later.
    virtual void intercept_for_extensions(Infrastructure::Request const&, ExtensionInterceptedRequest, Function<void(ExtensionInterceptVerdict)> on_verdict) { on_verdict({}); }
};

}

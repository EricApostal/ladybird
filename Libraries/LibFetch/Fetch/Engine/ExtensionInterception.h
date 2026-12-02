/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibFetch/Export.h>
#include <LibHTTP/Header.h>
#include <LibURL/URL.h>
#include <LibWebCommon/Page/PageId.h>

namespace Web::Fetch::Infrastructure {

class Request;

}

namespace Web::Fetch::Engine {

// AD-HOC: A request that is about to be sent, as a browser extension's `webRequest` listener sees it.
struct ExtensionInterceptedRequest {
    PageId page_id {};
    // Unique among the requests in flight in this process.
    String request_id {};
    URL::URL url {};
    ByteString method {};
    // `main_frame`, `sub_frame`, `script`, `xmlhttprequest` and so on.
    String resource_type {};
    // The URL of the document that made the request.
    URL::URL document_url {};
    bool is_top_level { false };
    // Set when the response's headers have arrived, which is when extensions see them.
    Optional<u32> status_code {};
    Vector<HTTP::Header> response_headers {};
};

// What the extensions decided. A request is neither cancelled nor redirected unless one of them said so.
struct ExtensionInterceptVerdict {
    bool cancel { false };
    Optional<URL::URL> redirect_url {};
    // Headers to set on the request, replacing any of the same name.
    Vector<HTTP::Header> request_headers {};
    // All the headers the response is to have, in place of those it came with.
    Optional<Vector<HTTP::Header>> response_headers {};
};

// The `type` an extension's `webRequest` listener is told a request has.
FETCH_API String extension_resource_type_for(Infrastructure::Request const&);
// The details a `webRequest` listener is given, as JSON.
FETCH_API String serialize_extension_intercept_details(ExtensionInterceptedRequest const&);
// Reads what the extensions decided, as JSON. Anything unreadable lets the request be.
FETCH_API ExtensionInterceptVerdict parse_extension_intercept_verdict(String const& json);

}

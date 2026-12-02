/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <LibFetch/Fetch/Engine/ExtensionInterception.h>
#include <LibFetch/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibURL/Parser.h>

namespace Web::Fetch::Engine {

String extension_resource_type_for(Infrastructure::Request const& request)
{
    using Destination = Infrastructure::Request::Destination;
    using InitiatorType = Infrastructure::Request::InitiatorType;

    if (request.destination().has_value()) {
        switch (*request.destination()) {
        case Destination::Document:
            return "main_frame"_string;
        case Destination::Frame:
        case Destination::IFrame:
            return "sub_frame"_string;
        case Destination::Script:
        case Destination::AudioWorklet:
        case Destination::PaintWorklet:
        case Destination::ServiceWorker:
        case Destination::SharedWorker:
        case Destination::Worker:
            return "script"_string;
        case Destination::Style:
        case Destination::XSLT:
            return "stylesheet"_string;
        case Destination::Image:
            return "image"_string;
        case Destination::Font:
            return "font"_string;
        case Destination::Audio:
        case Destination::Video:
        case Destination::Track:
            return "media"_string;
        case Destination::Object:
        case Destination::Embed:
            return "object"_string;
        case Destination::Report:
            return "csp_report"_string;
        default:
            return "other"_string;
        }
    }

    // A request with no destination was made by script, or is a beacon.
    if (request.initiator_type().has_value()) {
        switch (*request.initiator_type()) {
        case InitiatorType::Fetch:
        case InitiatorType::XMLHttpRequest:
            return "xmlhttprequest"_string;
        case InitiatorType::Beacon:
        case InitiatorType::Ping:
            return "ping"_string;
        default:
            break;
        }
    }
    return "other"_string;
}

String serialize_extension_intercept_details(ExtensionInterceptedRequest const& request)
{
    JsonObject details;
    details.set("requestId"sv, request.request_id);
    details.set("url"sv, request.url.serialize());
    details.set("method"sv, MUST(String::from_byte_string(request.method)));
    details.set("type"sv, request.resource_type);
    details.set("documentUrl"sv, request.document_url.serialize());
    details.set("originUrl"sv, request.document_url.serialize());
    details.set("frameId"sv, request.is_top_level ? 0 : 1);
    details.set("parentFrameId"sv, request.is_top_level ? -1 : 0);

    if (request.status_code.has_value()) {
        details.set("statusCode"sv, *request.status_code);
        details.set("statusLine"sv, MUST(String::formatted("HTTP/1.1 {}", *request.status_code)));
        JsonArray response_headers;
        for (auto const& header : request.response_headers) {
            JsonObject entry;
            entry.set("name"sv, String::from_utf8_with_replacement_character(header.name));
            entry.set("value"sv, String::from_utf8_with_replacement_character(header.value));
            MUST(response_headers.append(move(entry)));
        }
        details.set("responseHeaders"sv, move(response_headers));
    }

    return JsonValue { move(details) }.serialized();
}

static Optional<Vector<HTTP::Header>> read_headers(JsonObject const& object, StringView name)
{
    auto entries = object.get_array(name);
    if (!entries.has_value())
        return {};

    Vector<HTTP::Header> headers;
    entries.value().for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto header_name = value.as_object().get_string("name"sv);
        auto header_value = value.as_object().get_string("value"sv);
        if (header_name.has_value() && header_value.has_value())
            headers.append({ header_name->to_byte_string(), header_value->to_byte_string() });
    });
    return headers;
}

ExtensionInterceptVerdict parse_extension_intercept_verdict(String const& json_text)
{
    ExtensionInterceptVerdict verdict;
    auto json = JsonValue::from_string(json_text);
    if (json.is_error() || !json.value().is_object())
        return verdict;

    auto const& object = json.value().as_object();
    verdict.cancel = object.get_bool("cancel"sv).value_or(false);
    if (auto redirect = object.get_string("redirectUrl"sv); redirect.has_value())
        verdict.redirect_url = URL::Parser::basic_parse(*redirect);
    verdict.response_headers = read_headers(object, "responseHeaders"sv);
    if (auto request_headers = read_headers(object, "requestHeaders"sv); request_headers.has_value())
        verdict.request_headers = request_headers.release_value();
    return verdict;
}

}

/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/DOM/Utils.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/HighResolutionTime/TimeOrigin.h>
#include <LibWeb/Page/EventHandler.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/PointerLock/PointerLock.h>
#include <LibWeb/WebIDL/DOMException.h>

namespace Web::PointerLock {

static void fire_at_document(DOM::Document& document, Utf16FlyString const& name)
{
    auto& global = HTML::relevant_global_object(document);
    HTML::queue_global_task(HTML::Task::Source::UserInteraction, global, GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { document }, name), [](auto& document, auto& name) {
        auto event = DOM::Event::create(name, HighResolutionTime::current_high_resolution_time(HTML::relevant_global_object(*document)));
        event->set_bubbles(true);
        document->dispatch_event(event);
    }));
}

// Has the element's document send its mouse events to it, or stop doing so.
static void direct_mouse_events(DOM::Element& element, bool locked)
{
    if (auto navigable = element.document().navigable())
        navigable->event_handler().set_pointer_lock_target(locked ? GC::Ptr<DOM::Element> { element } : nullptr);
}

static void release(Page& page)
{
    GC::Ptr<DOM::Element> element = page.pointer_lock_element();
    if (!element)
        return;
    page.set_pointer_lock_element(nullptr);
    direct_mouse_events(*element, false);
    page.client().page_did_change_pointer_lock(false);
    if (element->document().is_fully_active())
        fire_at_document(element->document(), HTML::EventNames::pointerlockchange);
}

WebIDL::ExceptionOr<void> request(DOM::Element& element, bool unadjusted_movement)
{
    auto& document = element.document();
    auto refuse = [&](GC::Ref<WebIDL::DOMException> reason) -> WebIDL::ExceptionOr<void> {
        if (document.is_fully_active())
            fire_at_document(document, HTML::EventNames::pointerlockerror);
        return reason;
    };

    if (!element.is_connected() || !document.is_fully_active() || !document.navigable())
        return refuse(WebIDL::WrongDocumentError::create("The element is not in a document that is shown"_utf16));
    if (has_flag(document.active_sandboxing_flag_set(), HTML::SandboxingFlagSet::SandboxedPointerLock))
        return refuse(WebIDL::SecurityError::create("The document's sandbox does not allow locking the pointer"_utf16));
    // What the embedder reports has been through the system's mouse acceleration.
    if (unadjusted_movement)
        return refuse(WebIDL::NotSupportedError::create("Movement without the system's adjustments is not available"_utf16));

    auto& page = document.page();
    GC::Ptr<DOM::Element> holder = page.pointer_lock_element();
    if (holder && &holder->document() != &document)
        return refuse(WebIDL::InUseAttributeError::create("Another document holds the pointer"_utf16));

    // A gesture is needed, except to take back a lock the document gave up itself.
    if (!holder && !HTML::relevant_window(element).has_transient_activation() && !document.may_lock_pointer_without_activation())
        return refuse(WebIDL::NotAllowedError::create("Locking the pointer requires a user gesture"_utf16));

    if (holder.ptr() != &element) {
        if (holder)
            direct_mouse_events(*holder, false);
        page.set_pointer_lock_element(element);
        direct_mouse_events(element, true);
        if (!holder)
            page.client().page_did_change_pointer_lock(true);
    }
    fire_at_document(document, HTML::EventNames::pointerlockchange);
    return {};
}

void exit_by_script(DOM::Document& document)
{
    auto& page = document.page();
    auto element = page.pointer_lock_element();
    if (!element || &element->document() != &document)
        return;
    document.set_may_lock_pointer_without_activation(true);
    release(page);
}

void exit_by_user(Page& page)
{
    if (auto element = page.pointer_lock_element())
        element->document().set_may_lock_pointer_without_activation(false);
    release(page);
}

void element_was_removed(DOM::Element& element)
{
    auto& page = element.document().page();
    if (page.pointer_lock_element().ptr() == &element)
        release(page);
}

void document_was_unloaded(DOM::Document& document)
{
    auto& page = document.page();
    if (auto element = page.pointer_lock_element(); element && &element->document() == &document)
        release(page);
}

GC::Ptr<DOM::Element> retargeted_element(DOM::Node& document_or_shadow_root)
{
    auto& document = document_or_shadow_root.document();
    auto element = document.page().pointer_lock_element();
    if (!element || &element->document() != &document)
        return nullptr;
    auto* candidate = DOM::retarget(static_cast<DOM::EventTarget*>(element.ptr()), &document_or_shadow_root);
    if (!candidate)
        return nullptr;
    auto* retargeted = as_if<DOM::Element>(candidate);
    if (!retargeted || &retargeted->root() != &document_or_shadow_root.root())
        return nullptr;
    return retargeted;
}

}

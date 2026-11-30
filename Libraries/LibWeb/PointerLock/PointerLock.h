/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>
#include <LibWeb/WebIDL/ExceptionOr.h>

// https://w3c.github.io/pointerlock/
//
// While an element holds the lock, every mouse event of its page goes to it, and the embedder, which keeps the system's
// pointer still and hidden, reports how the mouse moves: it sends events at the position the lock was taken at, with
// screen positions that wander, from which movementX and movementY come.

namespace Web::PointerLock {

// The steps of requestPointerLock(). Fires pointerlockchange or pointerlockerror at the element's document.
WebIDL::ExceptionOr<void> request(DOM::Element&, bool unadjusted_movement);

// The steps of exitPointerLock(): releases the lock if one of this document's elements holds it.
void exit_by_script(DOM::Document&);

// The user took the pointer back: by pressing Escape, or by leaving the page.
WEB_API void exit_by_user(Page&);

// The element is leaving its document, which ends a lock it holds.
void element_was_removed(DOM::Element&);

// The document is going away.
void document_was_unloaded(DOM::Document&);

// What pointerLockElement answers for a document or shadow root.
GC::Ptr<DOM::Element> retargeted_element(DOM::Node& document_or_shadow_root);

}

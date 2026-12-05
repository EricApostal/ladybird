/*
 * Copyright (c) 2026, Aliaksandr Kalenik <kalenik.aliaksandr@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/Noncopyable.h>
#include <AK/Variant.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/Forward.h>
#ifdef USE_VULKAN_AHB_IMAGES
#    include <LibGfx/AndroidAhbHandle.h>
#endif
#include <LibGfx/LinuxDmaBufHandle.h>
#include <LibGfx/ShareableBitmap.h>
#include <LibIPC/File.h>
#include <LibIPC/Forward.h>

#ifdef AK_OS_APPLE
#    include <LibCore/MachPort.h>
#endif

namespace Gfx {

class SharedImageBuffer;

#ifndef AK_OS_APPLE
// NOTE: The texture behind the handle is always DXGI_FORMAT_R8G8B8A8_UNORM with premultiplied alpha.
struct WindowsD3DHandle {
    IntSize size;
    Core::Handle shared_handle;
};
#endif

#if defined(USE_VULKAN_DMABUF_IMAGES) || defined(USE_VULKAN_AHB_IMAGES)
struct VulkanImage;
SharedImage duplicate_shared_image(VulkanImage const&);
#endif

#ifdef USE_VULKAN_DMABUF_IMAGES
LinuxDmaBufHandle duplicate_linux_dmabuf_handle(VulkanImage const&);
#endif

#ifdef USE_VULKAN_AHB_IMAGES
AndroidAhbHandle duplicate_android_ahb_handle(VulkanImage const&);
#endif

#ifdef USE_DIRECTX
class D3DSharedTexture;
SharedImage duplicate_shared_image(D3DSharedTexture const&);
WindowsD3DHandle duplicate_windows_d3d_handle(D3DSharedTexture const&);
#endif

class SharedImage {
    AK_MAKE_NONCOPYABLE(SharedImage);

public:
    SharedImage(SharedImage&&) = default;
    SharedImage& operator=(SharedImage&&) = default;
    ~SharedImage() = default;

#ifdef AK_OS_APPLE
    explicit SharedImage(Core::MachPort&&);
#else
    explicit SharedImage(ShareableBitmap);
    explicit SharedImage(LinuxDmaBufHandle&&);
#ifdef USE_VULKAN_AHB_IMAGES
    explicit SharedImage(AndroidAhbHandle&&);
#endif
    explicit SharedImage(WindowsD3DHandle&&);
#endif

private:
#ifdef AK_OS_APPLE
    Core::MachPort m_port;
#else
    Variant<ShareableBitmap, LinuxDmaBufHandle,
#ifdef USE_VULKAN_AHB_IMAGES
        AndroidAhbHandle,
#endif
        WindowsD3DHandle>
        m_data;
#endif

    friend class SharedImageBuffer;

    template<typename U>
    friend ErrorOr<void> IPC::encode(IPC::Encoder&, U const&);

    template<typename U>
    friend ErrorOr<U> IPC::decode(IPC::Decoder&);
};

}

namespace IPC {

#ifndef AK_OS_APPLE
template<>
ErrorOr<void> encode(Encoder&, Gfx::WindowsD3DHandle const&);

template<>
ErrorOr<Gfx::WindowsD3DHandle> decode(Decoder&);
#endif

template<>
ErrorOr<void> encode(Encoder&, Gfx::SharedImage const&);

template<>
ErrorOr<Gfx::SharedImage> decode(Decoder&);

}

/*
 * Copyright (c) 2026, Aliaksandr Kalenik <kalenik.aliaksandr@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Noncopyable.h>
#include <AK/NonnullRefPtr.h>
#include <AK/Optional.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/PixelRange.h>
#include <LibGfx/SharedImage.h>

#ifdef AK_OS_APPLE
#    include <LibCore/IOSurface.h>
#endif

#ifdef USE_VULKAN_AHB_IMAGES
#    include <LibGfx/AndroidAhbHandle.h>
#    include <android/hardware_buffer.h>
#endif

namespace Gfx {

class SharedImageBuffer {
    AK_MAKE_NONCOPYABLE(SharedImageBuffer);

public:
    AK_ALLOC_WITH_KMALLOC;

    static SharedImageBuffer create(IntSize);
    static ErrorOr<SharedImageBuffer> try_create(IntSize, PixelRange = PixelRange::Standard);
    static ErrorOr<SharedImageBuffer> import_from_shared_image(SharedImage);
    // Fails where import_from_shared_image() would, without importing anything.
    static ErrorOr<void> check_can_import(SharedImage const&);

    SharedImageBuffer(SharedImageBuffer&&);
    SharedImageBuffer& operator=(SharedImageBuffer&&);
    ~SharedImageBuffer();

    SharedImage export_shared_image() const;
    PixelRange pixel_range() const { return m_pixel_range; }

    NonnullRefPtr<Bitmap> bitmap() const
    {
        VERIFY(m_bitmap);
        return *m_bitmap;
    }
    RefPtr<Bitmap> bitmap_if_present() const { return m_bitmap; }

#ifdef AK_OS_APPLE
    Core::IOSurfaceHandle const& iosurface_handle() const { return m_iosurface_handle; }
#elif defined(USE_VULKAN_DMABUF_IMAGES)
    LinuxDmaBufHandle const* linux_dmabuf_handle() const { return m_linux_dmabuf_handle.has_value() ? &m_linux_dmabuf_handle.value() : nullptr; }
#elif defined(USE_VULKAN_AHB_IMAGES)
    AndroidAhbHandle const* android_ahb_handle() const { return m_android_ahb_handle.has_value() ? &m_android_ahb_handle.value() : nullptr; }
    // The very buffer the compositor rendered into, for an embedder that displays GPU frames zero-copy. Its pixels
    // are also visible as a bitmap, since the buffer is linear memory.
    AHardwareBuffer* native_buffer() const { return m_android_ahb; }
#elif defined(USE_DIRECTX)
    WindowsD3DHandle const* windows_d3d_handle() const { return m_windows_d3d_handle.has_value() ? &m_windows_d3d_handle.value() : nullptr; }
#endif

private:
#ifdef AK_OS_APPLE
    SharedImageBuffer(Core::IOSurfaceHandle&&, RefPtr<Bitmap>, PixelRange = PixelRange::Standard);
    Core::IOSurfaceHandle m_iosurface_handle;
#else
    explicit SharedImageBuffer(NonnullRefPtr<Bitmap>);
#    ifdef USE_VULKAN_DMABUF_IMAGES
    SharedImageBuffer(RefPtr<Bitmap>, LinuxDmaBufHandle&&);
    Optional<LinuxDmaBufHandle> m_linux_dmabuf_handle;
#    endif
#    ifdef USE_VULKAN_AHB_IMAGES
    SharedImageBuffer(NonnullRefPtr<Bitmap>, AndroidAhbHandle&&, AHardwareBuffer*);
    // The pixels stay mapped for as long as this buffer exists, so there is no unlock to do here; the AHB itself is
    // released once, by the destructor below.
    Optional<AndroidAhbHandle> m_android_ahb_handle;
    AHardwareBuffer* m_android_ahb { nullptr };
#    endif
#    ifdef USE_DIRECTX
    explicit SharedImageBuffer(WindowsD3DHandle&&);
    Optional<WindowsD3DHandle> m_windows_d3d_handle;
#    endif
#endif
    void release_android_ahb();
    RefPtr<Bitmap> m_bitmap;
    PixelRange m_pixel_range { PixelRange::Standard };
};

}

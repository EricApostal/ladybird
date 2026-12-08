# platform.h picks ANGLE_PLATFORM_ANDROID from the compiler's own macros. Defining ANGLE_PLATFORM_LINUX as well would
# choose the Linux display over the Android one.
list(APPEND ANGLE_DEFINITIONS USE_SYSTEM_EGL)
include(linux.cmake)

if (USE_OPENGL)
    # Enable GLSL compiler output.
    list(APPEND ANGLE_DEFINITIONS ANGLE_ENABLE_GLSL)
endif ()

if (USE_ANGLE_EGL OR ENABLE_WEBGL)
    list(APPEND ANGLE_SOURCES
        ${gl_backend_sources}

        ${angle_system_utils_sources_linux}
        ${angle_system_utils_sources_posix}

        ${angle_dma_buf_sources}

        ${libangle_gl_egl_dl_sources}
        ${libangle_gl_egl_sources}
        ${libangle_gl_sources}

        src/libANGLE/renderer/gl/egl/android/DisplayAndroid.cpp
        src/libANGLE/renderer/gl/egl/android/NativeBufferImageSiblingAndroid.cpp

        # ANGLE's own Android system info needs its Vulkan sources. The GL backend never asks for it on Android.
        ${libangle_gpu_info_util_sources}
        ${libangle_gpu_info_util_linux_sources}
    )

    list(APPEND ANGLE_DEFINITIONS
        ANGLE_ENABLE_OPENGL
    )
endif ()

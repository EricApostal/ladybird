/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Cameras through the NDK's Camera2 API. The app has to hold the CAMERA permission, which the system checks against
// the app's user, and so for this process too.

#include <AK/Atomic.h>
#include <AK/ByteBuffer.h>
#include <AK/Mutex.h>
#include <CameraServer/CameraBackend.h>

#include <camera/NdkCameraCaptureSession.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <camera/NdkCaptureRequest.h>
#include <libyuv/rotate.h>
#include <media/NdkImageReader.h>

namespace CameraServer {

namespace {

constexpr auto DEVICE_ID_PREFIX = "android:"sv;
// More than a page of a call asks for, and past it the copying of each picture costs more than a phone has to spare.
constexpr u32 MAXIMUM_WIDTH = 1920;
constexpr u32 MAXIMUM_HEIGHT = 1920;
constexpr int IMAGE_COUNT = 4;

struct CameraDescription {
    ByteString id;
    bool faces_front { false };
    // How far clockwise the sensor's pictures have to be turned to be upright with the device held as it is meant to.
    int orientation { 0 };
};

Optional<CameraDescription> describe_camera(ACameraManager* manager, char const* id)
{
    ACameraMetadata* metadata = nullptr;
    if (ACameraManager_getCameraCharacteristics(manager, id, &metadata) != ACAMERA_OK)
        return {};
    CameraDescription description { .id = ByteString { id } };
    ACameraMetadata_const_entry entry {};
    if (ACameraMetadata_getConstEntry(metadata, ACAMERA_LENS_FACING, &entry) == ACAMERA_OK && entry.count > 0)
        description.faces_front = entry.data.u8[0] == ACAMERA_LENS_FACING_FRONT;
    if (ACameraMetadata_getConstEntry(metadata, ACAMERA_SENSOR_ORIENTATION, &entry) == ACAMERA_OK && entry.count > 0)
        description.orientation = entry.data.i32[0];
    ACameraMetadata_free(metadata);
    return description;
}

Vector<CameraDescription> list_cameras(ACameraManager* manager)
{
    Vector<CameraDescription> cameras;
    ACameraIdList* ids = nullptr;
    if (ACameraManager_getCameraIdList(manager, &ids) != ACAMERA_OK)
        return cameras;
    for (int i = 0; i < ids->numCameras; ++i) {
        if (auto description = describe_camera(manager, ids->cameraIds[i]); description.has_value())
            cameras.append(description.release_value());
    }
    ACameraManager_deleteCameraIdList(ids);
    return cameras;
}

struct Size {
    u32 width { 0 };
    u32 height { 0 };
};

// The smallest size the camera gives that covers what is asked for, and failing that its largest.
Optional<Size> choose_size(ACameraManager* manager, char const* id, Size wanted)
{
    ACameraMetadata* metadata = nullptr;
    if (ACameraManager_getCameraCharacteristics(manager, id, &metadata) != ACAMERA_OK)
        return {};

    Optional<Size> covering;
    Optional<Size> largest;
    auto area = [](Size size) { return static_cast<u64>(size.width) * size.height; };
    ACameraMetadata_const_entry entry {};
    if (ACameraMetadata_getConstEntry(metadata, ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS, &entry) == ACAMERA_OK) {
        // Each is a format, a width, a height, and whether it is an input.
        for (u32 i = 0; i + 3 < entry.count; i += 4) {
            if (entry.data.i32[i] != AIMAGE_FORMAT_YUV_420_888 || entry.data.i32[i + 3] != 0)
                continue;
            Size size { static_cast<u32>(entry.data.i32[i + 1]), static_cast<u32>(entry.data.i32[i + 2]) };
            if (size.width > MAXIMUM_WIDTH || size.height > MAXIMUM_HEIGHT)
                continue;
            if (!largest.has_value() || area(size) > area(*largest))
                largest = size;
            if (size.width >= wanted.width && size.height >= wanted.height && (!covering.has_value() || area(size) < area(*covering)))
                covering = size;
        }
    }
    ACameraMetadata_free(metadata);
    return covering.has_value() ? covering : largest;
}

class AndroidCameraStream final : public CameraStream {
public:
    static ErrorOr<NonnullOwnPtr<AndroidCameraStream>> open(ACameraManager* manager, CameraDescription const& camera, Camera::StreamRequest request, NonnullRefPtr<CameraStreamListener> listener)
    {
        auto turned = camera.orientation == 90 || camera.orientation == 270;
        Size wanted {
            request.width == 0 ? DEFAULT_WIDTH : request.width,
            request.height == 0 ? DEFAULT_HEIGHT : request.height,
        };
        // The sensor's width is the upright picture's height where the picture has to be turned a quarter.
        if (turned)
            wanted = { wanted.height, wanted.width };
        auto size = choose_size(manager, camera.id.characters(), wanted);
        if (!size.has_value())
            return Error::from_string_literal("The camera gives no pictures that can be read");

        auto stream = adopt_own(*new AndroidCameraStream(*size, camera.orientation, move(listener)));
        TRY(stream->start(manager, camera));
        return stream;
    }

    virtual ~AndroidCameraStream() override
    {
        {
            // Whatever is being delivered finishes first, and nothing is delivered after.
            MutexLocker locker(m_mutex);
            m_closed = true;
        }
        if (m_session) {
            ACameraCaptureSession_stopRepeating(m_session);
            ACameraCaptureSession_close(m_session);
        }
        if (m_device)
            ACameraDevice_close(m_device);
        if (m_reader)
            AImageReader_delete(m_reader);
        if (m_request)
            ACaptureRequest_free(m_request);
        if (m_target)
            ACameraOutputTarget_free(m_target);
        if (m_output)
            ACaptureSessionOutput_free(m_output);
        if (m_outputs)
            ACaptureSessionOutputContainer_free(m_outputs);
    }

private:
    AndroidCameraStream(Size size, int orientation, NonnullRefPtr<CameraStreamListener> listener)
        : m_size(size)
        , m_orientation(orientation)
        , m_listener(move(listener))
    {
    }

    Size upright_size() const
    {
        if (m_orientation == 90 || m_orientation == 270)
            return { m_size.height, m_size.width };
        return m_size;
    }

    ErrorOr<void> start(ACameraManager* manager, CameraDescription const& camera)
    {
        auto upright = upright_size();
        m_picture = TRY(ByteBuffer::create_uninitialized(Camera::i420_size(upright.width, upright.height)));

        if (AImageReader_new(static_cast<int>(m_size.width), static_cast<int>(m_size.height), AIMAGE_FORMAT_YUV_420_888, IMAGE_COUNT, &m_reader) != AMEDIA_OK)
            return Error::from_string_literal("Unable to make a reader for the camera's pictures");
        m_image_listener = { .context = this, .onImageAvailable = [](void* context, AImageReader* reader) { static_cast<AndroidCameraStream*>(context)->image_available(reader); } };
        AImageReader_setImageListener(m_reader, &m_image_listener);
        ANativeWindow* window = nullptr;
        if (AImageReader_getWindow(m_reader, &window) != AMEDIA_OK)
            return Error::from_string_literal("Unable to get the window of the camera's reader");

        m_device_callbacks = {
            .context = this,
            .onDisconnected = [](void* context, ACameraDevice*) { static_cast<AndroidCameraStream*>(context)->lost(); },
            .onError = [](void* context, ACameraDevice*, int) { static_cast<AndroidCameraStream*>(context)->lost(); },
        };
        if (auto status = ACameraManager_openCamera(manager, camera.id.characters(), &m_device_callbacks, &m_device); status != ACAMERA_OK) {
            warnln("Unable to open camera {}: error {}", camera.id, static_cast<int>(status));
            return Error::from_string_literal("Unable to open the camera");
        }

        if (ACaptureSessionOutputContainer_create(&m_outputs) != ACAMERA_OK
            || ACaptureSessionOutput_create(window, &m_output) != ACAMERA_OK
            || ACaptureSessionOutputContainer_add(m_outputs, m_output) != ACAMERA_OK
            || ACameraOutputTarget_create(window, &m_target) != ACAMERA_OK
            || ACameraDevice_createCaptureRequest(m_device, TEMPLATE_PREVIEW, &m_request) != ACAMERA_OK
            || ACaptureRequest_addTarget(m_request, m_target) != ACAMERA_OK)
            return Error::from_string_literal("Unable to set up the camera's capture");

        m_session_callbacks = {
            .context = this,
            .onClosed = [](void*, ACameraCaptureSession*) {},
            .onReady = [](void*, ACameraCaptureSession*) {},
            .onActive = [](void*, ACameraCaptureSession*) {},
        };
        if (ACameraDevice_createCaptureSession(m_device, m_outputs, &m_session_callbacks, &m_session) != ACAMERA_OK)
            return Error::from_string_literal("Unable to start a capture session on the camera");

        // Said before any picture: the ones that come meanwhile wait for the lock.
        MutexLocker locker(m_mutex);
        if (ACameraCaptureSession_setRepeatingRequest(m_session, nullptr, 1, &m_request, nullptr) != ACAMERA_OK)
            return Error::from_string_literal("Unable to capture from the camera");
        m_listener->format_decided(upright.width, upright.height, DEFAULT_FRAME_RATE);
        return {};
    }

    void lost()
    {
        MutexLocker locker(m_mutex);
        if (!m_closed)
            m_listener->ended();
    }

    void image_available(AImageReader* reader)
    {
        AImage* image = nullptr;
        if (AImageReader_acquireLatestImage(reader, &image) != AMEDIA_OK || !image)
            return;
        {
            MutexLocker locker(m_mutex);
            if (!m_closed)
                deliver(*image);
        }
        AImage_delete(image);
    }

    // The planes of a camera's picture can be laid out in several ways, and its sensor sits turned in the device.
    // What goes on is upright I420 with no padding.
    void deliver(AImage& image)
    {
        uint8_t* data[3] {};
        int length[3] {};
        int row_stride[3] {};
        int pixel_stride = 0;
        for (int plane = 0; plane < 3; ++plane) {
            if (AImage_getPlaneData(&image, plane, &data[plane], &length[plane]) != AMEDIA_OK
                || AImage_getPlaneRowStride(&image, plane, &row_stride[plane]) != AMEDIA_OK)
                return;
        }
        if (AImage_getPlanePixelStride(&image, 1, &pixel_stride) != AMEDIA_OK)
            return;
        int64_t timestamp = 0;
        (void)AImage_getTimestamp(&image, &timestamp);

        auto upright = upright_size();
        auto chroma_width = (upright.width + 1) / 2;
        auto chroma_height = (upright.height + 1) / 2;
        auto* y = m_picture.data();
        auto* u = y + static_cast<size_t>(upright.width) * upright.height;
        auto* v = u + static_cast<size_t>(chroma_width) * chroma_height;
        auto result = libyuv::Android420ToI420Rotate(
            data[0], row_stride[0], data[1], row_stride[1], data[2], row_stride[2], pixel_stride,
            y, static_cast<int>(upright.width), u, static_cast<int>(chroma_width), v, static_cast<int>(chroma_width),
            static_cast<int>(m_size.width), static_cast<int>(m_size.height), static_cast<libyuv::RotationMode>(m_orientation));
        if (result != 0)
            return;

        m_listener->frame_arrived(RawFrame {
            .format = PixelFormat::I420,
            .width = upright.width,
            .height = upright.height,
            .data = m_picture.bytes(),
            .bytes_per_row = upright.width,
            .timestamp = AK::Duration::from_nanoseconds(timestamp),
        });
    }

    Size m_size;
    int m_orientation { 0 };
    NonnullRefPtr<CameraStreamListener> m_listener;
    ByteBuffer m_picture;

    Mutex m_mutex;
    bool m_closed { false };

    // The NDK keeps pointers to these for as long as what they are given to lives.
    AImageReader_ImageListener m_image_listener {};
    ACameraDevice_StateCallbacks m_device_callbacks {};
    ACameraCaptureSession_stateCallbacks m_session_callbacks {};

    AImageReader* m_reader { nullptr };
    ACameraDevice* m_device { nullptr };
    ACaptureSessionOutputContainer* m_outputs { nullptr };
    ACaptureSessionOutput* m_output { nullptr };
    ACameraOutputTarget* m_target { nullptr };
    ACaptureRequest* m_request { nullptr };
    ACameraCaptureSession* m_session { nullptr };
};

class AndroidCameras final : public CameraBackend {
public:
    AndroidCameras()
        : m_manager(ACameraManager_create())
    {
    }

    virtual ~AndroidCameras() override
    {
        ACameraManager_delete(m_manager);
    }

    // NB: A phone's cameras do not come and go, so they are only listed once.
    virtual void watch_devices(Function<void(Vector<Camera::DeviceInfo>)> on_device_list) override
    {
        auto cameras = list_cameras(m_manager);
        Vector<Camera::DeviceInfo> devices;
        // The front camera is what a call wants, so the first of those is the default.
        auto has_default = false;
        size_t front_count = 0;
        size_t back_count = 0;
        for (auto const& camera : cameras) {
            auto& count = camera.faces_front ? front_count : back_count;
            ++count;
            ByteString label = camera.faces_front ? "Front camera" : "Back camera";
            if (count > 1)
                label = ByteString::formatted("{} {}", label, count);
            auto is_default = !has_default && camera.faces_front;
            has_default |= is_default;
            devices.append(Camera::DeviceInfo {
                .dom_device_id = ByteString::formatted("{}{}", DEVICE_ID_PREFIX, camera.id),
                .label = move(label),
                .group_id = {},
                .is_default = is_default,
            });
        }
        if (!has_default && !devices.is_empty())
            devices.first().is_default = true;
        m_default_id = {};
        for (auto const& device : devices) {
            if (device.is_default)
                m_default_id = device.dom_device_id;
        }
        on_device_list(move(devices));
    }

    virtual ErrorOr<NonnullOwnPtr<CameraStream>> open(ByteString const& device_id, Camera::StreamRequest request, NonnullRefPtr<CameraStreamListener> listener) override
    {
        auto wanted_id = device_id.is_empty() ? m_default_id : device_id;
        for (auto const& camera : list_cameras(m_manager)) {
            if (!wanted_id.is_empty() && wanted_id != ByteString::formatted("{}{}", DEVICE_ID_PREFIX, camera.id))
                continue;
            return TRY(AndroidCameraStream::open(m_manager, camera, request, move(listener)));
        }
        return Error::from_string_literal("No such camera");
    }

private:
    ACameraManager* m_manager { nullptr };
    ByteString m_default_id;
};

}

NonnullOwnPtr<CameraBackend> create_platform_camera_backend()
{
    return make<AndroidCameras>();
}

}

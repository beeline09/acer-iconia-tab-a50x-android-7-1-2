/*
 * Copyright (C) 2012, The CyanogenMod Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/**
* @file CameraWrapper.cpp
*
* This file wraps a vendor camera module.
*
*/

// #define LOG_NDEBUG 0
// #define LOG_PARAMETERS

#define LOG_TAG "CameraWrapper"
#include <cutils/log.h>

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <utils/threads.h>
#include <utils/String8.h>
#include <hardware/hardware.h>
#include <hardware/camera.h>
#include <camera/Camera.h>
#include <camera/CameraParameters.h>

// Back facing camera
#define CAM_ID_S5K5CCGX 0

// Front facing camera
#define CAM_ID_S5K5BBGX 1

#define CAMERA_FLASH "/sys/devices/virtual/sec/sec_s5k5ccgx/cameraflash"

static android::Mutex gCameraWrapperLock;
static camera_module_t *gVendorModule = 0;

static char *currentVideoSize = NULL;
static int frameworkWidth = -1;
static int frameworkHeight = -1;

static int front_preview_fps = -1;


static int camera_device_open(const hw_module_t *module, const char *name,
                hw_device_t **device);
static int camera_get_number_of_cameras(void);
static int camera_get_camera_info(int camera_id, struct camera_info *info);
static int camera_preview_enabled(struct camera_device *device);

static int camera_start_preview(struct camera_device *device);
static void camera_stop_preview(struct camera_device *device);

static struct hw_module_methods_t camera_module_methods = {
    open: camera_device_open
};

camera_module_t HAL_MODULE_INFO_SYM = {
    common: {
         tag: HARDWARE_MODULE_TAG,
         version_major: 1,
         version_minor: 0,
         id: CAMERA_HARDWARE_MODULE_ID,
         name: "p4 Camera Wrapper",
         author: "The CyanogenMod Project",
         methods: &camera_module_methods,
         dso: NULL, /* remove compilation warnings */
         reserved: {0}, /* remove compilation warnings */
    },
    get_number_of_cameras: camera_get_number_of_cameras,
    get_camera_info: camera_get_camera_info,
    set_callbacks: NULL,
    get_vendor_tag_ops: NULL, /* remove compilation warnings */
    open_legacy: NULL, /* remove compilation warnings */
    set_torch_mode: NULL, /* remove compilation warnings */
    init: NULL, /* remove compilation warnings */
    reserved: {0}, /* remove compilation warnings */
};

static int proxyDequeueBuffer(struct preview_stream_ops *w, buffer_handle_t **buffer, int *stride);
static int proxyEnqueueBuffer(struct preview_stream_ops *w, buffer_handle_t *buffer);
static int proxyCancelBuffer(struct preview_stream_ops *w, buffer_handle_t *buffer);
static int proxySetBufferCount(struct preview_stream_ops *w, int count);
static int proxySetBuffersGeometry(struct preview_stream_ops *pw, int w, int h, int format);
static int proxySetCrop(struct preview_stream_ops *w, int left, int top, int right, int bottom);
static int proxySetUsage(struct preview_stream_ops *w, int usage);
static int proxySetSwapInterval(struct preview_stream_ops *w, int interval);
static int proxyGetMinUndequeuedBufferCount(const struct preview_stream_ops *w, int *count);
static int proxyLockBuffer(struct preview_stream_ops *w, buffer_handle_t *buffer);
static int proxySetTimestamp(struct preview_stream_ops *w, int64_t timestamp);

/*
 * Preview window handed to the vendor HAL.
 *
 * The HAL keeps the preview buffers it dequeues first. For every buffer it
 * hands back to the window it dequeues the next one, and the end of stream
 * reaches the HAL only with a buffer that comes out of its graph. Two things
 * break this:
 *
 * - After a still capture the framework sets the preview window again and
 *   starts the preview. The HAL then stops the preview, allocates the preview
 *   buffers a second time with its graph still connected and fails.
 * - The system camera application releases its preview surface before the
 *   camera. The window does not take buffers any more, the HAL stops
 *   dequeuing after the first failure, the end of stream never arrives, and
 *   the HAL waits for it and for the disabling of its ports with a 10 second
 *   timeout each: the camera stays busy all that time.
 *
 * The HAL is therefore given this window instead of the one of the
 * framework. A window of the framework that is set again is not passed on;
 * only when the framework takes its window back is the HAL told so, as
 * before. As long as the window of the framework takes buffers they are
 * passed on unchanged; buffers it does not take are kept and handed out
 * again, so the buffers of the HAL keep circulating.
 */
struct PreviewProxy {
    preview_stream_ops window;

    android::Mutex lock;

    /* The window of the framework; NULL while the framework has none. */
    preview_stream_ops *target;
    /* The window of the framework has refused a buffer since it was set. */
    bool refused;

    enum { MAX_BUFFERS = 32 };
    /* Buffers handed out through this window and not taken back by their
     * window yet. */
    buffer_handle_t *buffers[MAX_BUFFERS];
    /* The stride reported for every buffer of the list with its first dequeue. */
    int strides[MAX_BUFFERS];
    /* For every buffer of the list: whether the HAL holds it; a buffer the
     * HAL does not hold is kept for reuse. */
    bool heldByHal[MAX_BUFFERS];
    int count;

    PreviewProxy()
            : target(NULL), refused(false), count(0) {
        memset(&window, 0, sizeof(window));
        memset(heldByHal, 0, sizeof(heldByHal));
        window.dequeue_buffer = proxyDequeueBuffer;
        window.enqueue_buffer = proxyEnqueueBuffer;
        window.cancel_buffer = proxyCancelBuffer;
        window.set_buffer_count = proxySetBufferCount;
        window.set_buffers_geometry = proxySetBuffersGeometry;
        window.set_crop = proxySetCrop;
        window.set_usage = proxySetUsage;
        window.set_swap_interval = proxySetSwapInterval;
        window.get_min_undequeued_buffer_count = proxyGetMinUndequeuedBufferCount;
        window.lock_buffer = proxyLockBuffer;
        window.set_timestamp = proxySetTimestamp;
    }

    /* The lock must be held by the functions below. */

    int indexOf(buffer_handle_t *buffer) {
        for (int i = 0; i < count; i++)
            if (buffers[i] == buffer)
                return i;
        return -1;
    }

    void remember(buffer_handle_t *buffer, int stride) {
        if (indexOf(buffer) >= 0 || count == MAX_BUFFERS)
            return;
        buffers[count] = buffer;
        strides[count] = stride;
        heldByHal[count] = true;
        count++;
    }

    void forget(int index) {
        buffers[index] = buffers[count - 1];
        strides[index] = strides[count - 1];
        heldByHal[index] = heldByHal[count - 1];
        count--;
    }

    void forgetReusable() {
        for (int i = count - 1; i >= 0; i--)
            if (!heldByHal[i])
                forget(i);
    }

    /* A buffer of the window of the framework, or one kept for reuse. */
    int dequeue(buffer_handle_t **bufferOut, int *stride) {
        android::Mutex::Autolock autolock(lock);
        if (target != NULL) {
            int rc = target->dequeue_buffer(target, bufferOut, stride);
            if (rc == 0) {
                forgetReusable();
                remember(*bufferOut, stride != NULL ? *stride : 0);
                return 0;
            }
        }
        for (int i = 0; i < count; i++) {
            if (heldByHal[i])
                continue;
            heldByHal[i] = true;
            *bufferOut = buffers[i];
            if (stride != NULL)
                *stride = strides[i];
            return 0;
        }
        ALOGE("preview window has no buffer left and takes none back");
        return -ENODEV;
    }

    /* A buffer goes back to its window; a buffer the window does not take
     * is kept for reuse. */
    int giveBack(buffer_handle_t *buffer, bool cancel) {
        android::Mutex::Autolock autolock(lock);
        int index = indexOf(buffer);
        if (target != NULL) {
            int rc = cancel
                    ? target->cancel_buffer(target, buffer)
                    : target->enqueue_buffer(target, buffer);
            if (rc == 0) {
                if (index >= 0)
                    forget(index);
                return 0;
            }
            if (!refused) {
                ALOGD("preview window of the framework refused a buffer (%d), keeping it", rc);
                refused = true;
            }
        }
        if (index >= 0)
            heldByHal[index] = false;
        return 0;
    }

    /* The framework sets its window, or takes it back (NULL). */
    void setTarget(preview_stream_ops *windowOfFramework) {
        android::Mutex::Autolock autolock(lock);
        target = windowOfFramework;
        refused = false;
    }
};

static PreviewProxy *proxyOf(preview_stream_ops *window) {
    return reinterpret_cast<PreviewProxy *>(window);
}

/* The wrapper owns the proxy for the time the HAL may use it. */
static void proxyPut(PreviewProxy *proxy) {
    delete proxy;
}

static int proxyDequeueBuffer(struct preview_stream_ops *w, buffer_handle_t **buffer, int *stride) {
    return proxyOf(w)->dequeue(buffer, stride);
}

static int proxyEnqueueBuffer(struct preview_stream_ops *w, buffer_handle_t *buffer) {
    return proxyOf(w)->giveBack(buffer, false);
}

static int proxyCancelBuffer(struct preview_stream_ops *w, buffer_handle_t *buffer) {
    return proxyOf(w)->giveBack(buffer, true);
}

static int proxySetBufferCount(struct preview_stream_ops *w, int count) {
    PreviewProxy *proxy = proxyOf(w);
    android::Mutex::Autolock lock(proxy->lock);
    return proxy->target != NULL ? proxy->target->set_buffer_count(proxy->target, count) : 0;
}

static int proxySetBuffersGeometry(struct preview_stream_ops *pw, int w, int h, int format) {
    PreviewProxy *proxy = proxyOf(pw);
    android::Mutex::Autolock lock(proxy->lock);
    return proxy->target != NULL
            ? proxy->target->set_buffers_geometry(proxy->target, w, h, format) : 0;
}

static int proxySetCrop(struct preview_stream_ops *w, int left, int top, int right, int bottom) {
    PreviewProxy *proxy = proxyOf(w);
    android::Mutex::Autolock lock(proxy->lock);
    return proxy->target != NULL
            ? proxy->target->set_crop(proxy->target, left, top, right, bottom) : 0;
}

static int proxySetUsage(struct preview_stream_ops *w, int usage) {
    PreviewProxy *proxy = proxyOf(w);
    android::Mutex::Autolock lock(proxy->lock);
    return proxy->target != NULL ? proxy->target->set_usage(proxy->target, usage) : 0;
}

static int proxySetSwapInterval(struct preview_stream_ops *w, int interval) {
    PreviewProxy *proxy = proxyOf(w);
    android::Mutex::Autolock lock(proxy->lock);
    return proxy->target != NULL
            ? proxy->target->set_swap_interval(proxy->target, interval) : 0;
}

static int proxyGetMinUndequeuedBufferCount(const struct preview_stream_ops *w, int *count) {
    PreviewProxy *proxy = proxyOf(const_cast<struct preview_stream_ops *>(w));
    android::Mutex::Autolock lock(proxy->lock);
    if (proxy->target == NULL) {
        *count = 0;
        return 0;
    }
    return proxy->target->get_min_undequeued_buffer_count(proxy->target, count);
}

static int proxyLockBuffer(struct preview_stream_ops *w, buffer_handle_t *buffer) {
    PreviewProxy *proxy = proxyOf(w);
    android::Mutex::Autolock lock(proxy->lock);
    return proxy->target != NULL ? proxy->target->lock_buffer(proxy->target, buffer) : 0;
}

static int proxySetTimestamp(struct preview_stream_ops *w, int64_t timestamp) {
    PreviewProxy *proxy = proxyOf(w);
    android::Mutex::Autolock lock(proxy->lock);
    return proxy->target != NULL ? proxy->target->set_timestamp(proxy->target, timestamp) : 0;
}

typedef struct wrapper_camera_device {
    camera_device_t base;
    int id;
    camera_device_t *vendor;
    /* Preview window handed to the HAL; see PreviewProxy. */
    PreviewProxy *proxy;
    bool proxyHanded;
} wrapper_camera_device_t;

#define VENDOR_CALL(device, func, ...) ({ \
    wrapper_camera_device_t *__wrapper_dev = (wrapper_camera_device_t*) device; \
    __wrapper_dev->vendor->ops->func(__wrapper_dev->vendor, ##__VA_ARGS__); \
})

#define CAMERA_ID(device) (((wrapper_camera_device_t *)(device))->id)

static int check_vendor_module()
{
    int rv = 0;
    ALOGV("%s", __FUNCTION__);

    if (gVendorModule)
        return 0;

    rv = hw_get_module_by_class(CAMERA_HARDWARE_MODULE_ID, "vendor", (const hw_module_t **)&gVendorModule);
    if (rv)
        ALOGE("failed to open vendor camera module");
    return rv;
}

/*
 * The framework's camera2 adapter for HAL1 devices takes the parameters from getParameters()
 * and passes them back in setParameters() without setting a still image format. A vendor HAL
 * that reports picture-format-values but no default picture-format rejects such a round trip
 * ("Only jpeg still pictures are supported"), so supply the default it expects.
 */
static void ensure_picture_format(android::CameraParameters &params)
{
    const char *format = params.get(android::CameraParameters::KEY_PICTURE_FORMAT);
    const char *supported = params.get(android::CameraParameters::KEY_SUPPORTED_PICTURE_FORMATS);

    if (format != NULL || supported == NULL || strstr(supported, "jpeg") == NULL)
        return;
    params.set(android::CameraParameters::KEY_PICTURE_FORMAT, "jpeg");
}

/*
 * The HAL lists the torch mode for the rear camera, but the tablet has no flash
 * unit. As long as the mode is listed, the camera service opens the camera to
 * update the torch status whenever a client registers with it.
 */
static void drop_torch_mode(android::CameraParameters &params)
{
    const char *modes = params.get(android::CameraParameters::KEY_SUPPORTED_FLASH_MODES);
    const char *mode = params.get(android::CameraParameters::KEY_FLASH_MODE);
    if (modes == NULL || strstr(modes, "torch") == NULL)
        return;

    bool torchSelected = mode != NULL &&
            strcmp(mode, android::CameraParameters::FLASH_MODE_TORCH) == 0;
    char *list = strdup(modes);
    char *position = NULL;
    android::String8 kept;

    for (const char *entry = strtok_r(list, ",", &position); entry != NULL;
            entry = strtok_r(NULL, ",", &position)) {
        if (strcmp(entry, android::CameraParameters::FLASH_MODE_TORCH) == 0)
            continue;
        if (kept.length() > 0)
            kept.append(",");
        kept.append(entry);
    }
    free(list);

    params.set(android::CameraParameters::KEY_SUPPORTED_FLASH_MODES, kept.string());
    if (torchSelected)
        params.set(android::CameraParameters::KEY_FLASH_MODE,
                android::CameraParameters::FLASH_MODE_OFF);
}

static char *camera_fixup_getparams(int id, const char *settings)
{
    android::CameraParameters params;
    params.unflatten(android::String8(settings));

    // fix params here
    const char* supportedPreviewSizes = params.get(android::CameraParameters::KEY_SUPPORTED_PREVIEW_SIZES);
    const char* previewSize = params.get(android::CameraParameters::KEY_PREVIEW_SIZE);
    const char* supportedVideoSizes = params.get(android::CameraParameters::KEY_SUPPORTED_VIDEO_SIZES);
    const char* videoSize = params.get(android::CameraParameters::KEY_VIDEO_SIZE);

    ALOGD("%s: supportedPreviewSizes [%s]", __FUNCTION__, supportedPreviewSizes);
    ALOGD("%s: previewSizes [%s]", __FUNCTION__, previewSize);
    ALOGD("%s: supportedVideoSizes [%s]", __FUNCTION__, supportedVideoSizes);
    ALOGD("%s: videoSize [%s]", __FUNCTION__, videoSize);

    if (id == CAM_ID_S5K5CCGX) {
        if (frameworkWidth != -1 && frameworkHeight != -1) {
            params.setVideoSize(frameworkWidth, frameworkHeight);

            videoSize = params.get(android::CameraParameters::KEY_VIDEO_SIZE);
            ALOGD("%s: Returning framework requested videoSize [%s]", __FUNCTION__, videoSize);
        }
    }

    if (id == CAM_ID_S5K5BBGX) {
        // Fix supported frame rates
        const char* supportedFrameRates =
                params.get(android::CameraParameters::KEY_SUPPORTED_PREVIEW_FRAME_RATES);
        ALOGD("%s: supportedFrameRates [%s]", __FUNCTION__, supportedFrameRates);

        // Fix supported video sizees
        params.set(android::CameraParameters::KEY_SUPPORTED_VIDEO_SIZES, "640x480,800x600");
        supportedVideoSizes =
                params.get(android::CameraParameters::KEY_SUPPORTED_VIDEO_SIZES);
        ALOGD("%s: Fixed up: supportedVideoSizes [%s]", __FUNCTION__, supportedVideoSizes);
    }

    if (id == CAM_ID_S5K5BBGX && front_preview_fps != -1) {
        params.setPreviewFrameRate(front_preview_fps);
        ALOGD("%s: Returning framework requested PreviewFrameRate [%d]",
            __FUNCTION__, front_preview_fps);
    }

    ensure_picture_format(params);
    drop_torch_mode(params);

    android::String8 strParams = params.flatten();
    char *ret = strdup(strParams.string());

    ALOGD("%s: get parameters fixed up", __FUNCTION__);
    return ret;
}

static char *camera_fixup_setparams(int id, const char *settings, struct camera_device *device)
{
    android::CameraParameters params;
    params.unflatten(android::String8(settings));

    // fix params here
    const char* supportedPreviewSizes = params.get(android::CameraParameters::KEY_SUPPORTED_PREVIEW_SIZES);
    const char* previewSize = params.get(android::CameraParameters::KEY_PREVIEW_SIZE);
    const char* supportedVideoSizes = params.get(android::CameraParameters::KEY_SUPPORTED_VIDEO_SIZES);
    const char* videoSize = params.get(android::CameraParameters::KEY_VIDEO_SIZE);

    ALOGD("%s: supportedPreviewSizes [%s]", __FUNCTION__, supportedPreviewSizes);
    ALOGD("%s: previewSizes [%s]", __FUNCTION__, previewSize);
    ALOGD("%s: supportedVideoSizes [%s]", __FUNCTION__, supportedVideoSizes);
    ALOGD("%s: videoSize [%s]", __FUNCTION__, videoSize);

    if (id == CAM_ID_S5K5CCGX) {
        params.getVideoSize(&frameworkWidth, &frameworkHeight);
        ALOGD("%s: Save framework configured videoSize [%dx%d]",
            __FUNCTION__, frameworkWidth, frameworkHeight);
    }

    if (id == CAM_ID_S5K5BBGX) {
        front_preview_fps = params.getPreviewFrameRate();
        ALOGD("%s: Save framework configured PreviewFrameRate [%d]",
            __FUNCTION__, front_preview_fps);
    }

    // Toggle flashlight based on flash-mode
    if (params.get("flash-mode")) {
        const char* flashMode = params.get(android::CameraParameters::KEY_FLASH_MODE);
        if (strcmp(flashMode, "torch") == 0 || strcmp(flashMode, "on") == 0) {
              system("echo 1 > " CAMERA_FLASH);
        } else if (strcmp(flashMode, "off") == 0) {
              system("echo 0 > " CAMERA_FLASH);
        }
    }

    ensure_picture_format(params);
    drop_torch_mode(params);

    android::String8 strParams = params.flatten();
    char *ret = strdup(strParams.string());

    ALOGD("%s: set parameters fixed up", __FUNCTION__);
    return ret;
}

/*******************************************************************
 * implementation of camera_device_ops functions
 *******************************************************************/

static int camera_set_preview_window(struct camera_device *device,
        struct preview_stream_ops *window)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    {
        wrapper_camera_device_t *wrapper = (wrapper_camera_device_t*) device;
        int rc = 0;

        /*
         * The HAL gets the proxy with a window of the framework and keeps it
         * while the framework has a window: a window that is set again (after
         * a still capture) only changes what the proxy passes buffers to.
         * Without a window of the framework the HAL is told so as usual, so
         * that it renders to memory for preview callbacks only.
         */
        if (window == NULL) {
            if (wrapper->proxyHanded) {
                rc = VENDOR_CALL(device, set_preview_window, NULL);
                if (rc != 0)
                    return rc;
                wrapper->proxyHanded = false;
            }
            wrapper->proxy->setTarget(NULL);
        } else {
            wrapper->proxy->setTarget(window);
            if (!wrapper->proxyHanded) {
                rc = VENDOR_CALL(device, set_preview_window, &wrapper->proxy->window);
                if (rc != 0)
                    return rc;
                wrapper->proxyHanded = true;
            }
        }
        return 0;
    }
}

static void camera_set_callbacks(struct camera_device *device,
        camera_notify_callback notify_cb,
        camera_data_callback data_cb,
        camera_data_timestamp_callback data_cb_timestamp,
        camera_request_memory get_memory,
        void *user)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return;

    VENDOR_CALL(device, set_callbacks, notify_cb, data_cb, data_cb_timestamp,
            get_memory, user);
}

static void camera_enable_msg_type(struct camera_device *device,
        int32_t msg_type)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return;

    VENDOR_CALL(device, enable_msg_type, msg_type);
}

static void camera_disable_msg_type(struct camera_device *device,
        int32_t msg_type)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return;

    VENDOR_CALL(device, disable_msg_type, msg_type);
}

static int camera_msg_type_enabled(struct camera_device *device,
        int32_t msg_type)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return 0;

    return VENDOR_CALL(device, msg_type_enabled, msg_type);
}

static int camera_start_preview(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    return VENDOR_CALL(device, start_preview);
}

static void camera_stop_preview(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return;

    VENDOR_CALL(device, stop_preview);
}

static int camera_preview_enabled(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    return VENDOR_CALL(device, preview_enabled);
}

static int camera_store_meta_data_in_buffers(struct camera_device *device,
        int enable)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    return VENDOR_CALL(device, store_meta_data_in_buffers, enable);
}

static int camera_start_recording(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return EINVAL;

    return VENDOR_CALL(device, start_recording);
}

static void camera_stop_recording(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return;
    VENDOR_CALL(device, stop_recording);
}

static int camera_recording_enabled(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    return VENDOR_CALL(device, recording_enabled);
}

static void camera_release_recording_frame(struct camera_device *device,
                const void *opaque)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return;

    VENDOR_CALL(device, release_recording_frame, opaque);
}

static int camera_auto_focus(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;


    return VENDOR_CALL(device, auto_focus);
}

static int camera_cancel_auto_focus(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    return VENDOR_CALL(device, cancel_auto_focus);
}

static int camera_take_picture(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    return VENDOR_CALL(device, take_picture);
}

static int camera_cancel_picture(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X",__FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    return VENDOR_CALL(device, cancel_picture);
}

static int camera_set_parameters(struct camera_device *device,
        const char *params)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    char *tmp = NULL;
    tmp = camera_fixup_setparams(CAMERA_ID(device), params, device);

#ifdef LOG_PARAMETERS
    __android_log_write(ANDROID_LOG_VERBOSE, LOG_TAG, tmp);
#endif

    int ret = VENDOR_CALL(device, set_parameters, tmp);

    return ret;
}

static char *camera_get_parameters(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return NULL;

    char *params = VENDOR_CALL(device, get_parameters);

#ifdef LOG_PARAMETERS
    __android_log_write(ANDROID_LOG_VERBOSE, LOG_TAG, params);
#endif

    char *tmp = camera_fixup_getparams(CAMERA_ID(device), params);
    VENDOR_CALL(device, put_parameters, params);
    params = tmp;

#ifdef LOG_PARAMETERS
    __android_log_write(ANDROID_LOG_VERBOSE, LOG_TAG, params);
#endif

    return params;
}

static void camera_put_parameters(struct camera_device *device, char *params)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (params)
        free(params);
}

static int camera_send_command(struct camera_device *device,
            int32_t cmd, int32_t arg1, int32_t arg2)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return -EINVAL;

    /* The focus move callback command appeared in Android 4.2; a vendor HAL built
     * against Android 4.0 rejects it, which fails the whole capture request. */
    if (cmd == CAMERA_CMD_ENABLE_FOCUS_MOVE_MSG)
        return 0;

    return VENDOR_CALL(device, send_command, cmd, arg1, arg2);
}

static void camera_release(struct camera_device *device)
{
    ALOGV("%s->%08X->%08X", __FUNCTION__, (uintptr_t)device,
            (uintptr_t)(((wrapper_camera_device_t*)device)->vendor));

    if (!device)
        return;

    VENDOR_CALL(device, release);
}

static int camera_dump(struct camera_device *device, int fd)
{
    if (!device)
        return -EINVAL;

    return VENDOR_CALL(device, dump, fd);
}

extern "C" void heaptracker_free_leaked_memory(void);

static int camera_device_close(hw_device_t *device)
{
    int ret = 0;
    wrapper_camera_device_t *wrapper_dev = NULL;

    ALOGV("%s", __FUNCTION__);

    android::Mutex::Autolock lock(gCameraWrapperLock);

    if (!device) {
        ret = -EINVAL;
        goto done;
    }

    wrapper_dev = (wrapper_camera_device_t*) device;

    wrapper_dev->vendor->common.close((hw_device_t*)wrapper_dev->vendor);
    if (wrapper_dev->base.ops)
        free(wrapper_dev->base.ops);
    proxyPut(wrapper_dev->proxy);
    free(wrapper_dev);
done:
#ifdef HEAPTRACKER
    heaptracker_free_leaked_memory();
#endif
    return ret;
}

/*******************************************************************
 * implementation of camera_module functions
 *******************************************************************/

/* open device handle to one of the cameras
 *
 * assume camera service will keep singleton of each camera
 * so this function will always only be called once per camera instance
 */

static int camera_device_open(const hw_module_t *module, const char *name,
                hw_device_t **device)
{
    int rv = 0;
    int num_cameras = 0;
    int cameraid;
    bool usable;
    char *params = NULL;
    wrapper_camera_device_t *camera_device = NULL;
    camera_device_ops_t *camera_ops = NULL;

    android::Mutex::Autolock lock(gCameraWrapperLock);

    ALOGV("%s", __FUNCTION__);

    if (name != NULL) {
        if (check_vendor_module())
            return -EINVAL;

        cameraid = atoi(name);
        num_cameras = gVendorModule->get_number_of_cameras();

        if (cameraid > num_cameras) {
            ALOGE("camera service provided cameraid out of bounds, "
                    "cameraid = %d, num supported = %d",
                    cameraid, num_cameras);
            rv = -EINVAL;
            goto fail;
        }

        camera_device = (wrapper_camera_device_t*)malloc(sizeof(*camera_device));
        if (!camera_device) {
            ALOGE("camera_device allocation fail");
            rv = -ENOMEM;
            goto fail;
        }
        memset(camera_device, 0, sizeof(*camera_device));
        camera_device->id = cameraid;

        rv = gVendorModule->common.methods->open(
                    (const hw_module_t*)gVendorModule, name,
                    (hw_device_t**)&(camera_device->vendor));
        if (rv) {
            ALOGE("vendor camera open fail");
            goto fail;
        }
        ALOGV("%s: got vendor camera device 0x%08X",
                __FUNCTION__, (uintptr_t)(camera_device->vendor));

        /*
         * The Acer HAL reports a successful open even when its camera objects
         * could not be created (for example, when the AVP based NvMM service did
         * not start) and crashes when such a device is released. An incomplete
         * device is recognised by its empty parameter set. Its handle is left
         * alone on purpose: closing it would take the whole process down.
         */
        params = camera_device->vendor->ops->get_parameters(camera_device->vendor);
        usable = params != NULL && params[0] != '\0';
        if (params != NULL)
            camera_device->vendor->ops->put_parameters(camera_device->vendor, params);
        if (!usable) {
            ALOGE("vendor camera %d has no parameters after open", cameraid);
            rv = -ENODEV;
            goto fail;
        }

        camera_device->proxy = new PreviewProxy;
        if (!camera_device->proxy) {
            ALOGE("preview proxy allocation fail");
            rv = -ENOMEM;
            goto fail;
        }

        camera_ops = (camera_device_ops_t*)malloc(sizeof(*camera_ops));
        if (!camera_ops) {
            ALOGE("camera_ops allocation fail");
            rv = -ENOMEM;
            goto fail;
        }

        memset(camera_ops, 0, sizeof(*camera_ops));

        camera_device->base.common.tag = HARDWARE_DEVICE_TAG;
        camera_device->base.common.version = 0;
        camera_device->base.common.module = (hw_module_t *)(module);
        camera_device->base.common.close = camera_device_close;
        camera_device->base.ops = camera_ops;

        camera_ops->set_preview_window = camera_set_preview_window;
        camera_ops->set_callbacks = camera_set_callbacks;
        camera_ops->enable_msg_type = camera_enable_msg_type;
        camera_ops->disable_msg_type = camera_disable_msg_type;
        camera_ops->msg_type_enabled = camera_msg_type_enabled;
        camera_ops->start_preview = camera_start_preview;
        camera_ops->stop_preview = camera_stop_preview;
        camera_ops->preview_enabled = camera_preview_enabled;
        camera_ops->store_meta_data_in_buffers = camera_store_meta_data_in_buffers;
        camera_ops->start_recording = camera_start_recording;
        camera_ops->stop_recording = camera_stop_recording;
        camera_ops->recording_enabled = camera_recording_enabled;
        camera_ops->release_recording_frame = camera_release_recording_frame;
        camera_ops->auto_focus = camera_auto_focus;
        camera_ops->cancel_auto_focus = camera_cancel_auto_focus;
        camera_ops->take_picture = camera_take_picture;
        camera_ops->cancel_picture = camera_cancel_picture;
        camera_ops->set_parameters = camera_set_parameters;
        camera_ops->get_parameters = camera_get_parameters;
        camera_ops->put_parameters = camera_put_parameters;
        camera_ops->send_command = camera_send_command;
        camera_ops->release = camera_release;
        camera_ops->dump = camera_dump;

        *device = &camera_device->base.common;
    }

    return rv;

fail:
    if (camera_device) {
        if (camera_device->proxy)
            proxyPut(camera_device->proxy);
        free(camera_device);
        camera_device = NULL;
    }
    if (camera_ops) {
        free(camera_ops);
        camera_ops = NULL;
    }
    *device = NULL;
    return rv;
}

static int camera_get_number_of_cameras(void)
{
    ALOGV("%s", __FUNCTION__);
    if (check_vendor_module())
        return 0;
    return gVendorModule->get_number_of_cameras();
}

static int camera_get_camera_info(int camera_id, struct camera_info *info)
{
    ALOGV("%s", __FUNCTION__);
    if (check_vendor_module())
        return 0;
    return gVendorModule->get_camera_info(camera_id, info);
}

LOCAL_PATH := $(call my-dir)

# Support libraries for the camera HAL of the Acer ICS firmware (camera.vendor.tegra).

include $(CLEAR_VARS)

LOCAL_MODULE := libmedia_shim
LOCAL_MODULE_TAGS := optional

LOCAL_SRC_FILES := \
    media_shim.cpp

LOCAL_SHARED_LIBRARIES := \
    liblog \
    libmedia

include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)

LOCAL_MODULE := libcamerahal_shim
LOCAL_MODULE_TAGS := optional

LOCAL_SRC_FILES := \
    CameraHalShim.cpp

LOCAL_SHARED_LIBRARIES := \
    libdl \
    liblog \
    libutils

# The redirection works through the HAL's GOT; the symbols of this library
# must not be visible to the dynamic linker.
LOCAL_CFLAGS += -fvisibility=hidden

include $(BUILD_SHARED_LIBRARY)

LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := BetterRenderingES3.2

LOCAL_SRC_FILES := \
    main.cpp \
    renderer_config.cpp \
    egl_hook.cpp \
    post_processing.cpp \
    mod/logger.cpp \
    mod/config.cpp

LOCAL_CPPFLAGS := -std=c++17 -O2 -DNDEBUG -fvisibility=hidden

LOCAL_C_INCLUDES += \
    $(LOCAL_PATH) \
    $(LOCAL_PATH)/.deps/AndroidModLoader/template_of_mod \
    $(LOCAL_PATH)/.deps/SAUtils

LOCAL_LDLIBS := -llog -ldl -landroid -lEGL -lGLESv2 -lGLESv3

include $(BUILD_SHARED_LIBRARY)

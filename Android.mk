LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := SaFsr32

LOCAL_SRC_FILES := \
    main.cpp \
    renderer_config.cpp \
    egl_hook.cpp \
    render_trace.cpp \
    fsr_engine.cpp \
    mod/logger.cpp \
    mod/config.cpp

LOCAL_CPPFLAGS := -std=c++17 -O2 -DNDEBUG -fvisibility=hidden -DAML_FSR_BUILD_ID=\\\"RW_VIEWPORT_TRIGGER_REDIRECT_412\\\"

LOCAL_C_INCLUDES += \
    $(LOCAL_PATH) \
    $(LOCAL_PATH)/.deps/AndroidModLoader/template_of_mod \
    $(LOCAL_PATH)/.deps/SAUtils

LOCAL_LDLIBS := -llog -ldl -landroid -lEGL -lGLESv2

include $(BUILD_SHARED_LIBRARY)

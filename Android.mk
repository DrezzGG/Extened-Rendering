
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := FastLoading32

LOCAL_SRC_FILES := main.cpp mod/logger.cpp

LOCAL_CPPFLAGS += -std=c++17 -O2 -DNDEBUG -fvisibility=hidden

LOCAL_C_INCLUDES += \
    $(LOCAL_PATH)/.deps/aml-psdk \
    $(LOCAL_PATH)/.deps/AndroidModLoader/template_of_mod \
    $(LOCAL_PATH)/.deps/SAUtils

LOCAL_LDLIBS += -llog

include $(BUILD_SHARED_LIBRARY)

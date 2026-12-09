#pragma once

enum class RenderAPI {
    AUTO = 0,
    OPENGL_ES_2_0,
    OPENGL_ES_3_0,
    OPENGL_ES_3_1,
    OPENGL_ES_3_2,
    VULKAN_1_0,
    VULKAN_1_1,
    VULKAN_1_2,
    VULKAN_1_3
};

RenderAPI GetRenderAPI();
bool SetRenderAPI(RenderAPI api);
const char* GetRenderAPIName(RenderAPI api);

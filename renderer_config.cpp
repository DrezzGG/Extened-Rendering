#include "renderer_config.h"

static RenderAPI g_renderAPI = RenderAPI::AUTO;

RenderAPI GetRenderAPI()
{
    return g_renderAPI;
}

bool SetRenderAPI(RenderAPI api)
{
    if (api < RenderAPI::AUTO ||
        api > RenderAPI::VULKAN_1_3)
        return false;

    g_renderAPI = api;
    return true;
}

const char* GetRenderAPIName(RenderAPI api)
{
    switch (api) {
        case RenderAPI::AUTO: return "Auto";
        case RenderAPI::OPENGL_ES_2_0: return "OpenGL ES 2.0";
        case RenderAPI::OPENGL_ES_3_0: return "OpenGL ES 3.0";
        case RenderAPI::OPENGL_ES_3_1: return "OpenGL ES 3.1";
        case RenderAPI::OPENGL_ES_3_2: return "OpenGL ES 3.2";
        case RenderAPI::VULKAN_1_0: return "Vulkan 1.0";
        case RenderAPI::VULKAN_1_1: return "Vulkan 1.1";
        case RenderAPI::VULKAN_1_2: return "Vulkan 1.2";
        case RenderAPI::VULKAN_1_3: return "Vulkan 1.3";
        default: return "Unknown";
    }
}

#include "renderer_config.h"

static RenderAPI g_renderAPI = RenderAPI::OPENGL_ES_2_0;

RenderAPI GetRenderAPI()
{
    return g_renderAPI;
}

bool SetRenderAPI(RenderAPI api)
{
    int value = static_cast<int>(api);

    if (value < 0 || value > 3)
        return false;

    g_renderAPI = api;
    return true;
}

const char* GetRenderAPIName(RenderAPI api)
{
    switch (api) {
        case RenderAPI::OPENGL_ES_2_0:
            return "OpenGL ES 2.0";

        case RenderAPI::OPENGL_ES_3_0:
            return "OpenGL ES 3.0";

        case RenderAPI::OPENGL_ES_3_1:
            return "OpenGL ES 3.1";

        case RenderAPI::OPENGL_ES_3_2:
            return "OpenGL ES 3.2";

        default:
            return "Unknown";
    }
}

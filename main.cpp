
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>

#include "renderer_config.h"

MYMODCFGNAME(
    net.drezz.renderext32,
    Extended_Rendering,
    0.1.0,
    DrezzGG,
    RenderExt32
)

static const int RENDER_API_DEFAULT = 0;
static const char* CONFIG_SECTION = "Renderer";

// Implemented in egl_hook.cpp
void InstallEGLCreateContextHook();

static void LoadRenderSettings()
{
    cfg->Init();

    int savedAPI = cfg->GetInt(
        "GraphicsAPI",

#include <mod/amlmod.h>
#include <mod/logger.h>

void InstallEGLCreateContextHook();

MYMOD(
    net.drezz.opengles32,
    Opengl_3.2,
    0.1.0,
    DrezzGG
)

ON_MOD_LOAD()
{
    logger->SetTag("Opengl_3.2");

    logger->Info(
        "[Opengl_3.2] Native OpenGL ES 3.2 module loaded"
    );

    logger->Info(
        "[Opengl_3.2] Installing EGL context hook"
    );

    InstallEGLCreateContextHook();
}

ON
    )->SetInt(api);

    cfg->ClearLast();
    cfg->Save();

    SetRenderAPI(
        static_cast<RenderAPI>(api)
    );

    logger->Info(
        "Renderer saved: %s",
        GetRenderAPIName(GetRenderAPI())
    );

    logger->Info(
        "Restart GTA SA to apply renderer."
    );
}

ON_MOD_LOAD()
{
    logger->SetTag("RenderExt32");

    logger->Info(
        "Extended Rendering : OpenGL-Vulkan loaded"
    );

    LoadRenderSettings();

    // Diagnostic hook only.
    // Does not change the OpenGL context yet.
    InstallEGLCreateContextHook();
}

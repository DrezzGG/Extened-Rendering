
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
        RENDER_API_DEFAULT,
        CONFIG_SECTION
    );

    if (savedAPI < 0 || savedAPI > 3)
    {
        savedAPI = RENDER_API_DEFAULT;

        logger->Error(
            "Invalid GraphicsAPI. Using OpenGL ES 2.0."
        );
    }

    SetRenderAPI(
        static_cast<RenderAPI>(savedAPI)
    );

    logger->Info(
        "Selected renderer: %s",
        GetRenderAPIName(GetRenderAPI())
    );
}

void SaveRenderAPISetting(int api)
{
    if (api < 0 || api > 3)
    {
        logger->Error("Invalid renderer value: %d", api);
        return;
    }

    cfg->Bind(
        "GraphicsAPI",
        RENDER_API_DEFAULT,
        CONFIG_SECTION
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

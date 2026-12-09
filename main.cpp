
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>

#include "renderer_config.h"

#include <stdio.h>

MYMODCFGNAME(
    net.drezz.renderext32,
    Extended Rendering,
    0.1.0,
    DrezzGG,
    RenderExt32
)

static const int RENDER_API_DEFAULT = 0;
static const char* CONFIG_SECTION = "Renderer";

static void LoadRenderSettings()
{
    cfg->Init();

    int savedAPI = cfg->GetInt(
        "GraphicsAPI",
        RENDER_API_DEFAULT,
        CONFIG_SECTION
    );

    if (savedAPI < 0 || savedAPI > 8)
    {
        savedAPI = RENDER_API_DEFAULT;
        logger->Error("Invalid GraphicsAPI setting. Using Auto.");
    }

    SetRenderAPI(static_cast<RenderAPI>(savedAPI));

    logger->Info(
        "Loaded Graphics API: %s",
        GetRenderAPIName(GetRenderAPI())
    );
}

void SaveRenderAPISetting(int api)
{
    if (api < 0 || api > 8)
        return;

    cfg->Bind(
        "GraphicsAPI",
        RENDER_API_DEFAULT,
        CONFIG_SECTION
    )->SetInt(api);

    cfg->ClearLast();
    cfg->Save();

    SetRenderAPI(static_cast<RenderAPI>(api));

    logger->Info(
        "Graphics API saved: %s",
        GetRenderAPIName(GetRenderAPI())
    );
}

ON_MOD_LOAD()
{
    logger->SetTag("RenderExt32");

    logger->Info("Extended Rendering loaded");

    LoadRenderSettings();

    logger->Info(
        "Restart required after changing Graphics API."
    );
}


#include <mod/amlmod.h>
#include <mod/logger.h>

#include <mod/amlmod.h>
#include <mod/logger.h>

#include "renderer_config.h"

MYMOD(
    net.drezz.renderext32,
    RenderExt32,
    0.1.0,
    DrezzGG
)

static void InitializeRenderExt()
{
    logger->SetTag("RenderExt32");

    logger->Info("Extended Rendering loaded");
    logger->Info(
        "Selected API: %s",
        GetRenderAPIName(GetRenderAPI())
    );

    logger->Info(
        "Renderer backend switching is not implemented yet"
    );
}

ON_MOD_LOAD()
{
    InitializeRenderExt();
}



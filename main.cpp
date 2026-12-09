
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <aml-psdk/game_sa/Events.h>

#include <stdio.h>
#include <time.h>

MYMOD(net.drezz.fastloading32, FastLoading32, 0.1.0, DrezzGG)

BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

static ISAUtils* pSAUtils = nullptr;
static int g_fastOption = 0;
static double g_loadingStart = 0.0;

static const char* FAST_OPTIONS[] = {
    "Auto",
    "Agresif",
    "Extreme",
    "Normal",
    "Off"
};

static const char* LOG_PATH =
    "/storage/emulated/0/Android_unprotected/fastloading.log";

static double GetTimeSeconds()
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0.0;

    return (double)ts.tv_sec +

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


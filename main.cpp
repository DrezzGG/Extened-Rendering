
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
           (double)ts.tv_nsec / 1000000000.0;
}

static void WriteLog(const char* message, double duration)
{
    FILE* file = fopen(LOG_PATH, "a");

    if (!file)
    {
        logger->Error("Cannot open fastloading.log");
        return;
    }

    if (duration >= 0.0)
        fprintf(file, "%s: %.3f seconds\n", message, duration);
    else
        fprintf(file, "%s\n", message);

    fclose(file);
}

static void OnFastOptionChanged(
    int oldValue,
    int newValue,
    void* data)
{
    if (newValue < 0 || newValue > 4)
        return;

    g_fastOption = newValue;

    logger->Info("FastOption: %s", FAST_OPTIONS[newValue]);
}

static void OnNewGameBefore()
{
    g_loadingStart = GetTimeSeconds();
    WriteLog("New Game started", -1.0);
}

static void OnNewGameAfter()
{
    double elapsed = GetTimeSeconds() - g_loadingStart;
    WriteLog("New Game finished", elapsed);
}

static void OnLoadGameBefore(bool& wrongVersion)
{
    g_loadingStart = GetTimeSeconds();
    WriteLog("Load Game started", -1.0);
}

static void OnLoadGameAfter(bool& wrongVersion)
{
    double elapsed = GetTimeSeconds() - g_loadingStart;
    WriteLog("Load Game finished", elapsed);
}

ON_MOD_LOAD()
{
    logger->SetTag("FastLoading32");
    logger->Info("FastLoading32 loaded");

    pSAUtils = (ISAUtils*)GetInterface("SAUtils");

    if (!pSAUtils)
    {
        logger->Error("SAUtils interface unavailable");
        return;
    }

    eTypeOfSettings tab =
        pSAUtils->AddSettingsTab("FastLoading32");

    pSAUtils->AddClickableItem(
        tab,
        "FastOption",
        0,
        0,
        4,
        FAST_OPTIONS,
        OnFastOptionChanged
    );

    Events::initGameStage1Event.before += OnNewGameBefore;
    Events::initGameStage3Event.after += OnNewGameAfter;

    Events::loadGameEvent.before += OnLoadGameBefore;
    Events::loadGameEvent.after += OnLoadGameAfter;

    WriteLog("FastLoading32 initialized", -1.0);

    logger->Info("FastLoading32 settings registered");
}

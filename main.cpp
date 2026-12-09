
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <aml-psdk/game_sa/Events.h>
#include <stdint.h>
#include <time.h>

MYMOD(net.drezz.fastloading32, FastLoading32, 0.1.0, DrezzGG)

static bool g_active = false;
static uint64_t g_loadStart = 0;
static uint64_t g_stageStart = 0;
static uint64_t g_streamStart = 0;

static uint64_t g_streamTotal = 0;
static uint64_t g_streamMax = 0;

static unsigned int g_streamCount = 0;
static unsigned int g_requestCount = 0;
static unsigned int g_convertCount = 0;

static uint64_t NowNs()
{
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);

    return (uint64_t)ts.tv_sec * 1000000000ULL
         + (uint64_t)ts.tv_nsec;
}

static uint64_t ToMs(uint64_t ns)
{
    return ns / 1000000ULL;
}

static void ResetProfiler(const char* mode)
{
    g_active = true;
    g_loadStart = NowNs();

    g_streamTotal = 0;
    g_streamMax = 0;

    g_streamCount = 0;
    g_requestCount = 0;
    g_convertCount = 0;

    logger->Info("===== %s START =====", mode);
}

static void LogSummary(const char* mode)
{
    uint64_t total = ToMs(NowNs() - g_loadStart);

    logger->Info("===== %s RESULT =====", mode);
    logger->Info("Total: %llu ms", (unsigned long long)total);
    logger->Info("Streaming calls: %u", g_streamCount);
    logger->Info("Streaming total: %llu ms",
        (unsigned long long)ToMs(g_streamTotal));
    logger->Info("Streaming max: %llu ms",
        (unsigned long long)ToMs(g_streamMax));
    logger->Info("Model requests: %u", g_requestCount);
    logger->Info("Model conversions: %u", g_convertCount);

    g_active = false;
}

static void Stage1Before()
{
    ResetProfiler("NEW GAME");
    g_stageStart = NowNs();
}

static void Stage1After()
{
    logger->Info("Init1: %llu ms",
        (unsigned long long)ToMs(NowNs() - g_stageStart));
}

static void Stage2Before()
{
    g_stageStart = NowNs();
}

static void Stage2After()
{
    logger->Info("Init2: %llu ms",
        (unsigned long long)ToMs(NowNs() - g_stageStart));
}

static void Stage3Before()
{
    g_stageStart = NowNs();
}

static void Stage3After()
{
    logger->Info("Init3: %llu ms",
        (unsigned long long)ToMs(NowNs() - g_stageStart));

    LogSummary("NEW GAME");
}

static void LoadBefore(bool& wrongVersion)
{
    ResetProfiler("LOAD GAME");
}

static void LoadAfter(bool& wrongVersion)
{
    logger->Info("Wrong version: %d", wrongVersion ? 1 : 0);
    LogSummary("LOAD GAME");
}

static void StreamingBefore()
{
    if (g_active)
        g_streamStart = NowNs();
}

static void StreamingAfter()
{
    if (!g_active || !g_streamStart)
        return;

    uint64_t elapsed = NowNs() - g_streamStart;

    g_streamTotal += elapsed;

    if (elapsed > g_streamMax)
        g_streamMax = elapsed;

    ++g_streamCount;
    g_streamStart = 0;
}

static void ModelRequested(int modelId, int flags)
{
    if (g_active)
        ++g_requestCount;
}

static void ModelConverted(int modelId, int channel)
{
    if (g_active)
        ++g_convertCount;
}

ON_MOD_LOAD()
{
    logger->SetTag("FastLoading32");
    logger->Info("FastLoading32 profiler loaded");

    Events::initGameStage1Event.before += Stage1Before;
    Events::initGameStage1Event.after += Stage1After;

    Events::initGameStage2Event.before += Stage2Before;
    Events::initGameStage2Event.after += Stage2After;

    Events::initGameStage3Event.before += Stage3Before;
    Events::initGameStage3Event.after += Stage3After;

    Events::loadGameEvent.before += LoadBefore;
    Events::loadGameEvent.after += LoadAfter;

    Events::streamingUpdateEvent.before += StreamingBefore;
    Events::streamingUpdateEvent.after += StreamingAfter;

    Events::requestModelEvent += ModelRequested;
    Events::convertModelEvent += ModelConverted;

    logger->Info("Native loading profiler hooks registered");
}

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

    logger->Info("FastOption menu registered");
}

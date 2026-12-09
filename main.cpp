
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <aml-psdk/game_sa/Events.h>

#include <stdint.h>
#include <time.h>

MYMOD(net.drezz.fastloading32, FastLoading32, 0.1.0, DrezzGG)

enum ProfileMode
{
    PROFILE_NONE = 0,
    PROFILE_NEW_GAME,
    PROFILE_LOAD_GAME
};

static ProfileMode g_mode = PROFILE_NONE;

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

static void ResetProfiler(ProfileMode mode, const char* name)
{
    g_mode = mode;

    g_loadStart = NowNs();

    g_streamStart = 0;
    g_streamTotal = 0;
    g_streamMax = 0;

    g_streamCount = 0;
    g_requestCount = 0;
    g_convertCount = 0;

    logger->Info("===== %s START =====", name);
}

static void LogSummary(const char* name)
{
    if (g_mode == PROFILE_NONE)
        return;

    uint64_t total = ToMs(NowNs() - g_loadStart);

    logger->Info("===== %s RESULT =====", name);

    logger->Info(
        "Total: %llu ms",
        (unsigned long long)total
    );

    logger->Info("Streaming calls: %u", g_streamCount);

    logger->Info(
        "Streaming total: %llu ms",
        (unsigned long long)ToMs(g_streamTotal)
    );

    logger->Info(
        "Streaming max: %llu ms",
        (unsigned long long)ToMs(g_streamMax)
    );

    logger->Info("Model requests: %u", g_requestCount);
    logger->Info("Model conversions: %u", g_convertCount);

    g_mode = PROFILE_NONE;
    g_streamStart = 0;
}

// NEW GAME

static void Stage1Before()
{
    if (g_mode == PROFILE_LOAD_GAME)
        return;

    ResetProfiler(PROFILE_NEW_GAME, "NEW GAME");

    g_stageStart = NowNs();
}

static void Stage1After()
{
    if (g_mode != PROFILE_NEW_GAME)
        return;

    logger->Info(
        "Init1: %llu ms",
        (unsigned long long)ToMs(NowNs() - g_stageStart)
    );
}

static void Stage2Before()
{
    if (g_mode != PROFILE_NEW_GAME)
        return;

    g_stageStart = NowNs();
}

static void Stage2After()
{
    if (g_mode != PROFILE_NEW_GAME)
        return;

    logger->Info(
        "Init2: %llu ms",
        (unsigned long long)ToMs(NowNs() - g_stageStart)
    );
}

static void Stage3Before()
{
    if (g_mode != PROFILE_NEW_GAME)
        return;

    g_stageStart = NowNs();
}

static void Stage3After()
{
    if (g_mode != PROFILE_NEW_GAME)
        return;

    logger->Info(
        "Init3: %llu ms",
        (unsigned long long)ToMs(NowNs() - g_stageStart)
    );

    LogSummary("NEW GAME");
}

// LOAD GAME

static void LoadBefore(bool& wrongVersion)
{
    ResetProfiler(PROFILE_LOAD_GAME, "LOAD GAME");
}

static void LoadAfter(bool& wrongVersion)
{
    if (g_mode != PROFILE_LOAD_GAME)
        return;

    logger->Info(
        "Wrong version: %d",
        wrongVersion ? 1 : 0
    );

    LogSummary("LOAD GAME");
}

// STREAMING

static void StreamingBefore()
{
    if (g_mode == PROFILE_NONE)
        return;

    g_streamStart = NowNs();
}

static void StreamingAfter()
{
    if (g_mode == PROFILE_NONE || g_streamStart == 0)
        return;

    uint64_t elapsed = NowNs() - g_streamStart;

    g_streamTotal += elapsed;

    if (elapsed > g_streamMax)
        g_streamMax = elapsed;

    ++g_streamCount;

    g_streamStart = 0;
}

// MODEL EVENTS

static void ModelRequested(int modelId, int flags)
{
    if (g_mode != PROFILE_NONE)
        ++g_requestCount;
}

static void ModelConverted(int modelId, int channel)
{
    if (g_mode != PROFILE_NONE)
        ++g_convertCount;
}

// PLUGIN LOAD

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

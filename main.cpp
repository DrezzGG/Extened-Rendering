
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <aml-psdk/game_sa/Events.h>

MYMOD(net.drezz.fastloading32, FastLoading32, 0.1.0, DrezzGG)

BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

static ISAUtils* pSAUtils = nullptr;
static int g_fastOption = 0;

static const char* FAST_OPTIONS[] = {
    "Auto",
    "Agresif",
    "Extreme",
    "Normal",
    "Off"
};

static void OnFastOptionChanged(
    int oldValue,
    int newValue,
    void* data
)
{
    if (newValue < 0 || newValue > 4)
        return;

    g_fastOption = newValue;

    logger->Info(
        "FastOption changed: %d",
        g_fastOption
    );
}

// NEW GAME HOOKS

static void OnNewGameBefore()
{
    logger->Info("New Game loading started");
}

#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/engine/Streaming.h>

MYMOD(net.drezz.fastloading32, FastLoading32, 0.1.0, DrezzGG)

BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

static ISAUtils* pSAUtils = nullptr;
static int g_fastOption = 0;

static const char* FAST_OPTIONS[] = {
    "Auto",
    "Agresif",
    "Extreme",
    "Normal",
    "Off"
};

static void OnFastOptionChanged(int oldValue, int newValue, void* data)
{
    if (newValue < 0 || newValue > 4)
        return;

    g_fastOption = newValue;
    logger->Info("FastOption changed: %d", g_fastOption);
}

static void LogStreamingMemory()
{
    logger->Info("===== STREAMING MEMORY =====");

    logger->Info(
        "Memory available: %u bytes",
        (unsigned int)CStreaming::ms_memoryAvailable
    );

    logger->Info(
        "Memory used: %d bytes",
        (int)CStreaming::ms_memoryUsed
    );

    logger->Info(
        "Models requested: %d",
        (int)CStreaming::ms_numModelsRequested
    );

    logger->Info(
        "Streaming buffer: %d bytes",
        (int)CStreaming::ms_streamingBufferSize
    );

    logger->Info("============================");
}

static void OnNewGameBefore()
{
    logger->Info("New Game loading started");
}

static void OnNewGameAfter()
{
    logger->Info("New Game loading finished");
    LogStreamingMemory();
}

static void OnLoadGameBefore(bool& wrongVersion)
{
    logger->Info("Load Game loading started");
}

static void OnLoadGameAfter(bool& wrongVersion)
{
    logger->Info(
        "Load Game loading finished. WrongVersion: %d",
        wrongVersion ? 1 : 0
    );

    LogStreamingMemory();
}

static void OnStreamingUpdate()
{
    // Reserved for future streaming optimization.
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

    Events::streamingUpdateEvent += OnStreamingUpdate;

    logger->Info("FastOption menu registered");
    logger->Info("Streaming diagnostics registered");
}

pSAUtils)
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

    Events::streamingUpdateEvent += OnStreamingUpdate;

    logger->Info("FastOption menu registered");
    logger->Info("Native loading hooks registered");
}

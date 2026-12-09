
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>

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

    logger->Info("FastOption changed: %d", newValue);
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

    logger->Info("FastOption menu registered");
}

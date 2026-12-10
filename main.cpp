#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include "renderer_config.h"

void InstallEGLCreateContextHook();

BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

MYMOD(
    net.drezz.opengles32,
    GLES3.2,
    0.1.0,
    DrezzGG
)

static ISAUtils* g_saUtils = NULL;
static const char* FSR_PRESET_OPTIONS[] = {
    "Ultra Quality (77%)",
    "Quality (67%)",
    "Balanced (59%)",
    "Performance (50%)"
};

static void OnFSRPresetChanged(int oldValue, int newValue, void* data)
{
    if (newValue < 0 || newValue >= FSR_PRESET_COUNT) return;

    if (SetFSRPreset(newValue))
        logger->Info("[GLES3.2] FSR preset saved: %s (%.0f%% target; render integration pending)",
            GetFSRPresetName(newValue), GetFSRScale() * 100.0f);
    else
        logger->Error("[GLES3.2] Failed to save FSR preset");
}

static void RegisterSettings()
{
    g_saUtils = (ISAUtils*)GetInterface("SAUtils");
    if (!g_saUtils)
    {
        logger->Error("[GLES3.2] SAUtils interface unavailable; Settings tab not registered");
        return;
    }

    eTypeOfSettings tab = g_saUtils->AddSettingsTab("GLES3.2");
    g_saUtils->AddClickableItem(
        tab, "FSR",
        GetFSRPreset(), 0, FSR_PRESET_COUNT - 1,
        FSR_PRESET_OPTIONS, OnFSRPresetChanged
    );

    logger->Info("[GLES3.2] SAUtils FSR preset setting registered");
}

ON_MOD_LOAD()
{
    logger->SetTag("GLES3.2");
    logger->Info("[GLES3.2] Plugin loaded; ES 3.2 fixed target. AMD FSR EASU+RCAS compute engine is compiled in; game render-target hook is still pending.");

    InitializeRendererConfig();
    WriteRendererDiagnostic("MOD_LOAD", NULL, NULL, NULL, false, false);
    RegisterSettings();
    InstallEGLCreateContextHook();
}

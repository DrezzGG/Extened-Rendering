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
    "Ultra Quality (85%)",
    "Quality (75%)",
    "Balanced (67%)",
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
    logger->Info("[GLES3.2] Plugin loaded; OpenGL ES 3.2 is the fixed project target, runtime verification pending");

    InitializeRendererConfig();
    WriteRendererDiagnostic("MOD_LOAD", NULL, NULL, NULL, false, false);
    RegisterSettings();
    InstallEGLCreateContextHook();
}

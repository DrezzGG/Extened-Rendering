#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include "renderer_config.h"

void InstallEGLCreateContextHook();

BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

MYMOD(
    net.drezz.amlfsr,
    AML FSR,
    0.1.0,
    Drezz
)

static ISAUtils* g_saUtils = NULL;
static const char* FSR_ENABLED_OPTIONS[] = { "Off", "On" };
static const char* FSR_PRESET_OPTIONS[] = {
    "Ultra Quality (85%)",
    "Quality (75%)",
    "Balanced (67%)",
    "Performance (50%)"
};

static void OnFSREnabledChanged(int oldValue, int newValue, void* data)
{
    if (SetFSREnabled(newValue != 0))
        logger->Info("[AML FSR] FSR %s", newValue ? "enabled" : "disabled");
    else
        logger->Error("[AML FSR] Failed to save FSR enabled state");
}

static void OnFSRPresetChanged(int oldValue, int newValue, void* data)
{
    if (newValue < 0 || newValue >= FSR_PRESET_COUNT) return;

    if (SetFSRPreset(newValue))
        logger->Info("[AML FSR] FSR preset saved: %s (%.0f%% target; render integration pending)",
            GetFSRPresetName(newValue), GetFSRScale() * 100.0f);
    else
        logger->Error("[AML FSR] Failed to save FSR preset");
}

static void RegisterSettings()
{
    g_saUtils = (ISAUtils*)GetInterface("SAUtils");
    if (!g_saUtils)
    {
        logger->Error("[AML FSR] SAUtils interface unavailable; Rendering Setting tab not registered");
        return;
    }

    // Append controls to GTA's existing Display settings screen.
    // This does not create a custom tab or an additional settings button.
    g_saUtils->AddClickableItem(
        SetType_Display, "FSR",
        IsFSREnabled() ? 1 : 0, 0, 1,
        FSR_ENABLED_OPTIONS, OnFSREnabledChanged
    );
    g_saUtils->AddClickableItem(
        SetType_Display, "FSR Preset",
        GetFSRPreset(), 0, FSR_PRESET_COUNT - 1,
        FSR_PRESET_OPTIONS, OnFSRPresetChanged
    );

    logger->Info("[AML FSR] FSR controls registered in native Display settings");
}

ON_MOD_LOAD()
{
    logger->SetTag("AML FSR");
    logger->Info("[AML FSR] Plugin loaded; OpenGL ES 3.2 only. AMD FSR EASU+RCAS compute engine is compiled in; game render-target hook is still pending.");

    InitializeRendererConfig();
    WriteRendererDiagnostic("MOD_LOAD", NULL, NULL, NULL, false, false);
    RegisterSettings();
    InstallEGLCreateContextHook();
}

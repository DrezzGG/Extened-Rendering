#include <cstdio>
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
    FSR Setting,
    0.1.0,
    Drezz
)

static ISAUtils* g_saUtils = NULL;
static const char* AUTHOR_OPTIONS[] = { "Drezz" };
static const char* FSR_MODE_OPTIONS[] = {
    "Off", "Ultra Quality", "Quality", "Balanced", "Performance"
};
static char g_scaleText[24];
static char g_sharpnessText[24];

static void OnFSRModeChanged(int oldValue, int newValue, void* data)
{
    if (!SetFSRMode(newValue))
        logger->Error("[AML FSR] Invalid FSR mode: %d", newValue);
}

static void OnFSRScaleChanged(int oldValue, int newValue, void* data)
{
    if (!SetFSRScalePercent(newValue))
        logger->Error("[AML FSR] Invalid render scale: %d", newValue);
}

static void OnFSRSharpnessChanged(int oldValue, int newValue, void* data)
{
    if (!SetFSRSharpnessPercent(newValue))
        logger->Error("[AML FSR] Invalid RCAS sharpness: %d", newValue);
}

static const char* DrawScaleValue(int value, void* data)
{
    snprintf(g_scaleText, sizeof(g_scaleText), "%d%%", value);
    return g_scaleText;
}

static const char* DrawSharpnessValue(int value, void* data)
{
    snprintf(g_sharpnessText, sizeof(g_sharpnessText), "%d%%", value);
    return g_sharpnessText;
}

static void ApplyFSRSettings(uintptr_t screen)
{
    if (SaveRendererConfig())
        logger->Info("[AML FSR] FSR Setting applied and saved");
    else
        logger->Error("[AML FSR] Failed to save FSR Setting");
}

static void RegisterSettings()
{
    g_saUtils = (ISAUtils*)GetInterface("SAUtils");
    if (!g_saUtils)
    {
        logger->Error("[AML FSR] SAUtils interface unavailable; FSR Setting tab not registered");
        return;
    }

    eTypeOfSettings tab = g_saUtils->AddSettingsTab("FSR Setting");
    g_saUtils->AddClickableItem(tab, "Author", 0, 0, 0, AUTHOR_OPTIONS, NULL);
    g_saUtils->AddClickableItem(tab, "FSR Mode", GetFSRMode(), 0, FSR_PRESET_COUNT,
        FSR_MODE_OPTIONS, OnFSRModeChanged);
    g_saUtils->AddSliderItem(tab, "Render Scale", GetFSRScalePercent(), 50, 99,
        OnFSRScaleChanged, DrawScaleValue);
    g_saUtils->AddSliderItem(tab, "Sharpness (RCAS)", GetFSRSharpnessPercent(), 0, 100,
        OnFSRSharpnessChanged, DrawSharpnessValue);
    g_saUtils->AddButton(tab, "Apply / Save", ApplyFSRSettings);

    logger->Info("[AML FSR] FSR Setting tab registered (Author: Drezz)");
}

ON_MOD_LOAD()
{
    logger->SetTag("AML FSR");
    logger->Info("[AML FSR] Plugin loaded; FSR Setting menu is separate from GTA Display settings.");
    InitializeRendererConfig();
    WriteRendererDiagnostic("MOD_LOAD", NULL, NULL, NULL, false, false);
    RegisterSettings();
    InstallEGLCreateContextHook();
}

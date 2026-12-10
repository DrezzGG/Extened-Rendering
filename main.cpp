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
    0.2.0,
    Drezz
)

static ISAUtils* g_saUtils = NULL;
static const char* AUTHOR_OPTIONS[] = { "Drezz" };
static const char* FSR_MODE_OPTIONS[] = {
    "Off (Native)",
    "Ultra Quality - 85%",
    "Quality - 75%",
    "Balanced - 67%",
    "Performance - 50%"
};
static char g_sharpnessText[24];

static void SaveChangedSetting(const char* settingName)
{
    if (SaveRendererConfig())
        logger->Info("[AML FSR] %s saved automatically", settingName);
    else
        logger->Error("[AML FSR] Failed to save %s; change remains active until restart", settingName);
}

static void OnFSRModeChanged(int oldValue, int newValue, void* data)
{
    if (!SetFSRMode(newValue))
    {
        logger->Error("[AML FSR] Invalid FSR mode: %d", newValue);
        return;
    }
    SaveChangedSetting("FSR mode");
}

static void OnFSRSharpnessChanged(int oldValue, int newValue, void* data)
{
    if (!SetFSRSharpnessPercent(newValue))
    {
        logger->Error("[AML FSR] Invalid RCAS sharpness: %d", newValue);
        return;
    }
    SaveChangedSetting("RCAS sharpness");
}

static const char* DrawSharpnessValue(int value, void* data)
{
    snprintf(g_sharpnessText, sizeof(g_sharpnessText), "%d%%", value);
    return g_sharpnessText;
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
    g_saUtils->AddClickableItem(tab, "FSR Preset", GetFSRMode(), 0, FSR_PRESET_COUNT,
        FSR_MODE_OPTIONS, OnFSRModeChanged);
    g_saUtils->AddSliderItem(tab, "RCAS Sharpness", GetFSRSharpnessPercent(), 0, 100,
        OnFSRSharpnessChanged, DrawSharpnessValue);

    logger->Info("[AML FSR] Simplified FSR Setting tab registered; settings auto-save");
}

ON_MOD_LOAD()
{
    logger->SetTag("AML FSR");
    logger->Info("[AML FSR] Plugin loaded; FSR Setting tab is separate from GTA Display settings.");
    InitializeRendererConfig();
    WriteRendererDiagnostic("MOD_LOAD", NULL, NULL, NULL, false, false);
    RegisterSettings();
    InstallEGLCreateContextHook();
}

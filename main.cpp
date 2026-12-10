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
    0.2.1,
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
static const int SHARPNESS_VALUES[] = { 0, 10, 20, 30, 40, 50, 75, 100 };
static const char* SHARPNESS_OPTIONS[] = {
    "0% (Soft)", "10% (Light)", "20% (Default)",
    "30% (Medium)", "40% (Strong)", "50% (Very Strong)",
    "75% (Extreme)", "100% (Maximum)"
};
static const int SHARPNESS_OPTION_COUNT =
    sizeof(SHARPNESS_VALUES) / sizeof(SHARPNESS_VALUES[0]);

static int GetSharpnessOptionIndex()
{
    const int current = GetFSRSharpnessPercent();
    int bestIndex = 0;
    int bestDistance = 1000;
    for (int i = 0; i < SHARPNESS_OPTION_COUNT; ++i)
    {
        int distance = current - SHARPNESS_VALUES[i];
        if (distance < 0) distance = -distance;
        if (distance < bestDistance)
        {
            bestDistance = distance;
            bestIndex = i;
        }
    }
    return bestIndex;
}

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
    SaveChangedSetting("FSR preset");
}

static void OnSharpnessChanged(int oldValue, int newValue, void* data)
{
    if (newValue < 0 || newValue >= SHARPNESS_OPTION_COUNT ||
        !SetFSRSharpnessPercent(SHARPNESS_VALUES[newValue]))
    {
        logger->Error("[AML FSR] Invalid RCAS sharpness option: %d", newValue);
        return;
    }
    SaveChangedSetting("RCAS sharpness");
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
    g_saUtils->AddClickableItem(tab, "RCAS Sharpness", GetSharpnessOptionIndex(),
        0, SHARPNESS_OPTION_COUNT - 1, SHARPNESS_OPTIONS, OnSharpnessChanged);

    logger->Info("[AML FSR] Simplified FSR Setting tab registered; changes auto-save");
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

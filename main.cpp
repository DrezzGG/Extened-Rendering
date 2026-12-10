#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

void InstallEGLCreateContextHook();
void ConfigureRenderingLog(const char* root, const char* setting);
#include "post_processing.h"

static ISAUtils* g_saUtils = nullptr;
static bool g_settingsRegistered = false;

static int g_fxaa = 0;
static int g_msaa = 0;
static int g_postProcessing = 1;
static char g_logSetting[16] = "1";
static char g_configPath[1024] = {0};

static const char* kFxaaOptions[] = {"OFF", "LOW", "MEDIUM", "HIGH"};
static const char* kMsaaOptions[] = {"OFF", "2X", "4X", "8X"};
static const char* kPostProcessingOptions[] = {"OFF", "LOW", "MEDIUM", "HIGH"};

static void SaveGraphicsConfig()
{
    if (!g_configPath[0]) return;
    FILE* file = fopen(g_configPath, "w");
    if (!file) {
        logger->Error("[BetterRenderingES3.2] Cannot write drezzbetterES3_2.ini");
        return;
    }
    fprintf(file, "[Graphics]\nFXAA=%d\nMSAA=%d\nPostProcessing=%d\n\n[Utility]\nLog=%s\n",
            g_fxaa, g_msaa, g_postProcessing, g_logSetting);
    fclose(file);
}

static void LoadGraphicsConfig()
{
    const char* root = aml->GetDataPath();
    if (!root || !root[0]) {
        logger->Error("[BetterRenderingES3.2] AML data path unavailable; using defaults");
        return;
    }

    snprintf(g_configPath, sizeof(g_configPath), "%s/drezzbetterES3_2.ini", root);
    FILE* file = fopen(g_configPath, "r");
    if (!file) {
        ConfigureRenderingLog(root, g_logSetting);
        SaveGraphicsConfig();
        SetPostFxSettings(g_fxaa, g_postProcessing);
        SetMsaaLevel(g_msaa);
        return;
    }

    char line[128];
    while (fgets(line, sizeof(line), file)) {
        int value = 0;
        if (sscanf(line, "FXAA=%d", &value) == 1)
            g_fxaa = value < 0 ? 0 : (value > 3 ? 3 : value);
        else if (sscanf(line, "MSAA=%d", &value) == 1)
            g_msaa = value < 0 ? 0 : (value > 3 ? 3 : value);
        else if (sscanf(line, "PostProcessing=%d", &value) == 1)
            g_postProcessing = value < 0 ? 0 : (value > 3 ? 3 : value);
        else if (strncmp(line, "Log=", 4) == 0) {
            size_t length = strcspn(line + 4, "\r\n");
            if (length >= sizeof(g_logSetting)) length = sizeof(g_logSetting) - 1;
            memcpy(g_logSetting, line + 4, length);
            g_logSetting[length] = '\0';
        }
    }
    fclose(file);
    ConfigureRenderingLog(root, g_logSetting);
    SetPostFxSettings(g_fxaa, g_postProcessing);
    SetMsaaLevel(g_msaa);
    logger->Info("[BetterRenderingES3.2] Loaded config: %s", g_configPath);
}

static void OnFxaaChanged(int, int newValue, void*)
{
    g_fxaa = newValue < 0 ? 0 : (newValue > 3 ? 3 : newValue);
    SetPostFxSettings(g_fxaa, g_postProcessing);
    SaveGraphicsConfig();
    logger->Info("[BetterRenderingES3.2] FXAA setting changed: %d", g_fxaa);
}

static void OnMsaaChanged(int, int newValue, void*)
{
    g_msaa = newValue < 0 ? 0 : (newValue > 3 ? 3 : newValue);
    SetMsaaLevel(g_msaa);
    SaveGraphicsConfig();
    logger->Info("[BetterRenderingES3.2] MSAA setting changed: %d", g_msaa);
}

static void OnPostProcessingChanged(int, int newValue, void*)
{
    g_postProcessing = newValue < 0 ? 0 : (newValue > 3 ? 3 : newValue);
    SetPostFxSettings(g_fxaa, g_postProcessing);
    SaveGraphicsConfig();
    logger->Info("[BetterRenderingES3.2] Post Processing setting changed: %d",
                 g_postProcessing);
}

static void RegisterExtendedVisualSettings()
{
    if (!g_saUtils || g_settingsRegistered) return;

    eTypeOfSettings extendedVisualTab = g_saUtils->AddSettingsTab("Extended Visual");
    g_saUtils->AddClickableItem(extendedVisualTab, "FXAA", g_fxaa, 0, 3,
                                kFxaaOptions, OnFxaaChanged, nullptr);
    g_saUtils->AddClickableItem(extendedVisualTab, "MSAA", g_msaa, 0, 3,
                                kMsaaOptions, OnMsaaChanged, nullptr);
    g_saUtils->AddClickableItem(extendedVisualTab, "Post Processing",
                                g_postProcessing, 0, 3,
                                kPostProcessingOptions,
                                OnPostProcessingChanged, nullptr);

    g_settingsRegistered = true;
    logger->Info("[BetterRenderingES3.2] Extended Visual settings registered");
}

MYMOD(
    net.drezz.betterrenderinges32,
    BetterRenderingES3.2,
    0.2.0,
    DrezzGG
)

BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

ON_NEW_INTERFACE()
{
    if (name && std::strcmp(name, "SAUtils") == 0) {
        g_saUtils = (ISAUtils*)ptr;
        RegisterExtendedVisualSettings();
    }
}

ON_MOD_LOAD()
{
    logger->SetTag("BetterRenderingES3.2");
    logger->Info("[BetterRenderingES3.2] Native renderer module loaded");
    LoadGraphicsConfig();

    if (!g_saUtils)
        g_saUtils = (ISAUtils*)GetInterface("SAUtils");

    RegisterExtendedVisualSettings();
    if (!g_settingsRegistered)
        logger->Error("[BetterRenderingES3.2] SAUtils 1.6 interface unavailable");

    InstallEGLCreateContextHook();
}

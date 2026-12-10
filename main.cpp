#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <cstring>

void InstallEGLCreateContextHook();
#include "post_processing.h"

static ISAUtils* g_saUtils = nullptr;
static bool g_settingsRegistered = false;

static int g_fxaa = 0;
static int g_msaa = 0;
static int g_postProcessing = 0;

static const char* kFxaaOptions[] = {
    "OFF", "LOW", "MEDIUM", "HIGH"
};

static const char* kMsaaOptions[] = {
    "OFF", "2X", "4X", "8X"
};

static const char* kPostProcessingOptions[] = {
    "OFF", "LOW", "MEDIUM", "HIGH"
};

static void OnFxaaChanged(int, int newValue, void*)
{
    g_fxaa = newValue;
    SetPostFxSettings(g_fxaa, g_postProcessing);
    logger->Info("[Opengl_3.2] FXAA setting changed: %d", newValue);
}

static void OnMsaaChanged(int, int newValue, void*)
{
    g_msaa = newValue;
    logger->Info("[Opengl_3.2] MSAA setting changed: %d", newValue);
}

static void OnPostProcessingChanged(int, int newValue, void*)
{
    g_postProcessing = newValue;
    SetPostFxSettings(g_fxaa, g_postProcessing);
    logger->Info("[Opengl_3.2] Post Processing setting changed: %d", newValue);
}

static void RegisterExtendedVisualSettings()
{
    if (!g_saUtils || g_settingsRegistered)
        return;

    eTypeOfSettings extendedVisualTab =
        g_saUtils->AddSettingsTab("Extended Visual");

    g_saUtils->AddClickableItem(
        extendedVisualTab, "FXAA", 0, 0, 3,
        kFxaaOptions, OnFxaaChanged, nullptr
    );

    g_saUtils->AddClickableItem(
        extendedVisualTab, "MSAA", 0, 0, 3,
        kMsaaOptions, OnMsaaChanged, nullptr
    );

    g_saUtils->AddClickableItem(
        extendedVisualTab, "Post Processing", 0, 0, 3,
        kPostProcessingOptions, OnPostProcessingChanged, nullptr
    );

    g_settingsRegistered = true;

    logger->Info(
        "[Opengl_3.2] Extended Visual tab registered: FXAA, MSAA, Post Processing"
    );
}

MYMOD(
    net.drezz.opengles32,
    Opengl_3.2,
    0.1.0,
    DrezzGG
)

BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

ON_NEW_INTERFACE()
{
    if (name && std::strcmp(name, "SAUtils") == 0)
    {
        g_saUtils = (ISAUtils*)ptr;
        logger->Info("[Opengl_3.2] SAUtils interface detected");
        RegisterExtendedVisualSettings();
    }
}

ON_MOD_LOAD()
{
    logger->SetTag("Opengl_3.2");

    logger->Info("[Opengl_3.2] Native OpenGL ES 3.2 module loaded");

    // SAUtils is a required dependency, so its interface should already
    // exist when this mod loads. ON_NEW_INTERFACE is only the late fallback.
    if (!g_saUtils)
    {
        g_saUtils = (ISAUtils*)GetInterface("SAUtils");
    }

    RegisterExtendedVisualSettings();

    if (!g_settingsRegistered)
    {
        logger->Error(
            "[Opengl_3.2] Extended Visual settings unavailable; check SAUtils 1.6"
        );
    }

    logger->Info("[Opengl_3.2] Installing EGL context hook");
    InstallEGLCreateContextHook();
}

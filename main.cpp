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
static const char* FSR_OPTIONS[] = { "Off", "On" };

static void OnFSRChanged(int oldValue, int newValue, void* data)
{
    if (newValue < 0 || newValue > 1)
        return;

    if (SetFSREnabled(newValue != 0))
        logger->Info("[GLES3.2] FSR preference saved: %s",
            newValue ? "On (pending render integration)" : "Off");
    else
        logger->Error("[GLES3.2] Failed to save FSR preference");
}

static void OnFSRScaleChanged(int oldValue, int newValue, void* data)
{
    if (newValue < 50 || newValue > 100)
        return;

    if (SetFSRScale((float)newValue / 100.0f))
        logger->Info("[GLES3.2] FSR scale saved: %d%%", newValue);
    else
        logger->Error("[GLES3.2] Failed to save FSR scale");
}

static void OnRestartRequired(uintptr_t)
{
    // SAUtils has no supported API to relaunch GTA. Never terminate the game here.
    logger->Info("[GLES3.2] Restart required: close GTA San Andreas completely, then open it again.");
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
        IsFSRConfigured() ? 1 : 0, 0, 1,
        FSR_OPTIONS, OnFSRChanged
    );

    g_saUtils->AddSliderItem(
        tab, "FSR Scale",
        (int)(GetFSRScale() * 100.0f), 50, 100,
        OnFSRScaleChanged, NULL
    );

    g_saUtils->AddButton(tab, "Restart Required (close and reopen GTA)",
        OnRestartRequired);

    logger->Info("[GLES3.2] SAUtils Settings tab registered");
}

ON_MOD_LOAD()
{
    logger->SetTag("GLES3.2");
    logger->Info("[GLES3.2] Native OpenGL ES 3.2 module loaded; ES 3.2 is the fixed target");

    InitializeRendererConfig();
    WriteRendererDiagnostic("MOD_LOAD", NULL, NULL, NULL, false, false);
    RegisterSettings();
    InstallEGLCreateContextHook();
}

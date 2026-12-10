#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "renderer_config.h"

void InstallEGLCreateContextHook();

static ISAUtils* g_utils = nullptr;
static bool g_registered = false;
static char g_log[16] = "1";
static char g_path[1024] = {0};

static const char* kApi[] = {
    "OpenGL ES 2.0 (Default)",
    "OpenGL ES 3.0",
    "OpenGL ES 3.1",
    "OpenGL ES 3.2",
    "Vulkan 1.0 (Backend unavailable)"
};

static void SaveConfig()
{
    if (!g_path[0]) return;

    char tempPath[sizeof(g_path) + 8];
    snprintf(tempPath, sizeof(tempPath), "%s.tmp", g_path);

    FILE* f = fopen(tempPath, "w");
    if (!f) {
        logger->Error("[Better Rendering] Cannot write config: %s", tempPath);
        return;
    }

    fprintf(f,
        "# Better Rendering configuration\n"
        "# Changes to Rendering API require a full game restart.\n"
        "[Rendering]\n"
        "API=%d\n"
        "\n"
        "[Utility]\n"
        "Log=%s\n",
        (int)GetRenderAPI(),
        (strcmp(g_log, "0") == 0) ? "0" : "1");

    bool ok = (fclose(f) == 0);
    if (!ok || rename(tempPath, g_path) != 0) {
        remove(tempPath);
        logger->Error("[Better Rendering] Config save failed");
        return;
    }

    logger->Info("[Better Rendering] Config saved");
}

static void LoadConfig()
{
    const char* root = aml->GetDataPath();
    if (!root || !root[0]) {
        logger->Error("[Better Rendering] AML data path unavailable");
        return;
    }

    int written = snprintf(g_path, sizeof(g_path), "%s/rendering.ini", root);
    if (written <= 0 || (size_t)written >= sizeof(g_path)) {
        g_path[0] = 0;
        logger->Error("[Better Rendering] Config path too long");
        return;
    }

    FILE* f = fopen(g_path, "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            int value;
            if (sscanf(line, "API=%d", &value) == 1) {
                if (value < 0 || value > 4) value = 0;
                SetRenderAPI((RenderAPI)value);
            } else if (strncmp(line, "Log=", 4) == 0) {
                size_t n = strcspn(line + 4, "\r\n");
                if (n >= sizeof(g_log)) n = sizeof(g_log) - 1;
                memcpy(g_log, line + 4, n);
                g_log[n] = 0;
                if (strcmp(g_log, "0") != 0) strcpy(g_log, "1");
            }
        }
        fclose(f);
    } else {
        SaveConfig();
    }

    logger->Info("[Better Rendering] Loaded API: %s", GetRenderAPIName(GetRenderAPI()));
}

static void OnApiChanged(int, int value, void*)
{
    if (value < 0 || value > 4) return;
    SetRenderAPI((RenderAPI)value);
    SaveConfig();
    logger->Info("[Better Rendering] %s saved. Restart the game to apply it.",
                 GetRenderAPIName(GetRenderAPI()));
}

static void OnRestartButton(uintptr_t)
{
    // SAUtils exposes a settings button, but no supported API to relaunch GTA.
    // Do not terminate the process: that would close the game without relaunching it.
    logger->Info("[Better Rendering] Restart required: close GTA San Andreas completely, then open it again.");
}

static void RegisterSettings()
{
    if (!g_utils || g_registered) return;

    eTypeOfSettings tab = g_utils->AddSettingsTab("Rendering API");
    g_utils->AddClickableItem(tab, "Graphics API",
        (int)GetRenderAPI(), 0, 4, kApi, OnApiChanged);
    g_utils->AddButton(tab, "Restart Required (close and reopen GTA)",
        OnRestartButton);

    g_registered = true;
}

MYMOD(net.drezz.betterrenderingapi, BetterRenderingApi, 1.0.0, DrezzGG)
BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

ON_NEW_INTERFACE()
{
    if (name && strcmp(name, "SAUtils") == 0) {
        g_utils = (ISAUtils*)ptr;
        RegisterSettings();
    }
}

ON_MOD_LOAD()
{
    logger->SetTag("Better Rendering");
    LoadConfig();

    if (!g_utils)
        g_utils = (ISAUtils*)GetInterface("SAUtils");

    RegisterSettings();
    if (!g_registered)
        logger->Error("[Better Rendering] SAUtils interface unavailable");

    InstallEGLCreateContextHook();
}

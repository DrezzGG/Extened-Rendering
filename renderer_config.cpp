#include "renderer_config.h"
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

static RenderAPI g_renderAPI = RenderAPI::OPENGL_ES_2_0;
static bool g_fsrEnabled = false;
static float g_fsrScale = 0.75f;
static bool g_configInitialized = false;

static bool MakeDirectory(const char* path)
{
    if (mkdir(path, 0771) == 0 || errno == EEXIST)
        return true;
    return false;
}

bool GetRendererFilePath(const char* relativePath, char* output, unsigned int outputSize)
{
    if (!relativePath || !output || outputSize == 0 || !aml)
        return false;

    const char* standardRoot = aml->GetAndroidDataRootPath();
    const char* internalRoot = aml->GetDataPath();
    char unprotectedRoot[1024] = {};
    const char* roots[3] = { NULL, standardRoot, internalRoot };

    if (standardRoot && standardRoot[0])
    {
        const char* marker = strstr(standardRoot, "/Android/data/");
        if (marker)
        {
            size_t prefixLength = (size_t)(marker - standardRoot);
            snprintf(unprotectedRoot, sizeof(unprotectedRoot), "%.*s/Android_unprotected/data/%s",
                (int)prefixLength, standardRoot, marker + strlen("/Android/data/"));
            roots[0] = unprotectedRoot;
        }
    }

    // Keep using the location that already contains the user's config/log.
    // Otherwise a newly-created Android_unprotected folder could hide old settings.
    for (int i = 0; i < 3; ++i)
    {
        if (!roots[i] || !roots[i][0])
            continue;
        char existingPath[1200] = {};
        int n = snprintf(existingPath, sizeof(existingPath), "%s/%s", roots[i], relativePath);
        if (n > 0 && (size_t)n < sizeof(existingPath) && access(existingPath, F_OK) == 0)
        {
            int copied = snprintf(output, outputSize, "%s", existingPath);
            if (copied > 0 && (unsigned int)copied < outputSize)
                return true;
        }
    }

    // No existing file: choose the first writable candidate.
    for (int i = 0; i < 3; ++i)
    {
        if (!roots[i] || !roots[i][0])
            continue;

        char configDir[1024] = {};
        int n = snprintf(configDir, sizeof(configDir), "%s/configs", roots[i]);
        if (n <= 0 || (size_t)n >= sizeof(configDir))
            continue;

        if (!MakeDirectory(configDir))
        {
            logger->Error("[GLES3.2] mkdir failed: %s (errno=%d)", configDir, errno);
            continue;
        }

        char probePath[1100] = {};
        snprintf(probePath, sizeof(probePath), "%s/.br_write_test", configDir);
        FILE* probe = fopen(probePath, "w");
        if (!probe)
        {
            logger->Error("[GLES3.2] storage not writable: %s (errno=%d)", configDir, errno);
            continue;
        }
        fclose(probe);
        unlink(probePath);

        int written = snprintf(output, outputSize, "%s/%s", roots[i], relativePath);
        if (written > 0 && (unsigned int)written < outputSize)
            return true;
    }
    return false;
}

static void WriteDefaultConfig(FILE* file)
{
    fprintf(file,
        "; Better Rendering configuration\n"
        "; Values are loaded at plugin startup.\n"
        "[Graphics]\n"
        "RenderingAPI=0\n"
        "FSR=0\n"
        "FSRScale=0.75\n");
}

void InitializeRendererConfig()
{
    if (g_configInitialized)
        return;
    g_configInitialized = true;

    char path[1200] = {};
    if (!GetRendererFilePath("configs/renderer.ini", path, sizeof(path)))
    {
        logger->Error("[BetterRendering] Cannot resolve writable config path");
        return;
    }

    FILE* file = fopen(path, "r");
    if (!file)
    {
        file = fopen(path, "w");
        if (!file)
        {
            logger->Error("[BetterRendering] Cannot create config: %s (errno=%d)", path, errno);
            return;
        }
        WriteDefaultConfig(file);
        fclose(file);
        logger->Info("[BetterRendering] Created config: %s", path);
        return;
    }

    char line[256];
    while (fgets(line, sizeof(line), file))
    {
        char key[64] = {};
        char value[128] = {};
        if (sscanf(line, " %63[^=]=%127s", key, value) != 2)
            continue;

        if (strcmp(key, "RenderingAPI") == 0)
        {
            int api = atoi(value);
            if (api >= 0 && api <= 3)
                g_renderAPI = static_cast<RenderAPI>(api);
        }
        else if (strcmp(key, "FSR") == 0)
            g_fsrEnabled = atoi(value) != 0;
        else if (strcmp(key, "FSRScale") == 0)
        {
            float scale = (float)atof(value);
            if (scale >= 0.50f && scale <= 1.0f)
                g_fsrScale = scale;
        }
    }
    fclose(file);
    logger->Info("[BetterRendering] Config loaded: %s", path);
}

bool SaveRendererConfig()
{
    char path[1200] = {};
    if (!GetRendererFilePath("configs/renderer.ini", path, sizeof(path)))
        return false;

    // Preserve unrelated and future settings instead of wiping the INI on save.
    char tempPath[1240] = {};
    int tempLength = snprintf(tempPath, sizeof(tempPath), "%s.tmp", path);
    if (tempLength <= 0 || (size_t)tempLength >= sizeof(tempPath))
        return false;

    FILE* oldFile = fopen(path, "r");
    FILE* file = fopen(tempPath, "w");
    if (!file)
    {
        if (oldFile) fclose(oldFile);
        logger->Error("[GLES3.2] Config temp write failed: %s (errno=%d)", tempPath, errno);
        return false;
    }

    bool hasRenderingAPI = false;
    bool hasFSR = false;
    bool hasFSRScale = false;
    char line[512];

    if (oldFile)
    {
        while (fgets(line, sizeof(line), oldFile))
        {
            char key[64] = {};
            if (sscanf(line, " %63[^=]=", key) == 1)
            {
                if (strcmp(key, "RenderingAPI") == 0)
                {
                    fprintf(file, "RenderingAPI=%d\n", (int)g_renderAPI);
                    hasRenderingAPI = true;
                    continue;
                }
                if (strcmp(key, "FSR") == 0)
                {
                    fprintf(file, "FSR=%d\n", g_fsrEnabled ? 1 : 0);
                    hasFSR = true;
                    continue;
                }
                if (strcmp(key, "FSRScale") == 0)
                {
                    fprintf(file, "FSRScale=%.2f\n", g_fsrScale);
                    hasFSRScale = true;
                    continue;
                }
            }
            fputs(line, file);
        }
        fclose(oldFile);
    }

    if (!hasRenderingAPI || !hasFSR || !hasFSRScale)
    {
        fseek(file, 0, SEEK_END);
        fprintf(file, "\n[Graphics]\n");
        if (!hasRenderingAPI) fprintf(file, "RenderingAPI=%d\n", (int)g_renderAPI);
        if (!hasFSR) fprintf(file, "FSR=%d\n", g_fsrEnabled ? 1 : 0);
        if (!hasFSRScale) fprintf(file, "FSRScale=%.2f\n", g_fsrScale);
    }

    bool writeOk = fflush(file) == 0;
    if (fclose(file) != 0) writeOk = false;
    if (!writeOk || rename(tempPath, path) != 0)
    {
        int savedErrno = errno;
        unlink(tempPath);
        logger->Error("[GLES3.2] Config save failed: %s (errno=%d)", path, savedErrno);
        return false;
    }

    logger->Info("[GLES3.2] Config saved without removing other keys: %s", path);
    return true;
}

RenderAPI GetRenderAPI() { return g_renderAPI; }

bool SetRenderAPI(RenderAPI api)
{
    int value = static_cast<int>(api);
    if (value < 0 || value > 3)
        return false;
    g_renderAPI = api;
    return SaveRendererConfig();
}

const char* GetRenderAPIName(RenderAPI api)
{
    switch (api) {
        case RenderAPI::OPENGL_ES_2_0: return "OpenGL ES 2.0";
        case RenderAPI::OPENGL_ES_3_0: return "OpenGL ES 3.0";
        case RenderAPI::OPENGL_ES_3_1: return "OpenGL ES 3.1";
        case RenderAPI::OPENGL_ES_3_2: return "OpenGL ES 3.2";
        default: return "Unknown";
    }
}

bool IsFSRConfigured() { return g_fsrEnabled; }

bool SetFSREnabled(bool enabled)
{
    bool previous = g_fsrEnabled;
    g_fsrEnabled = enabled;
    if (SaveRendererConfig()) return true;
    g_fsrEnabled = previous;
    return false;
}

float GetFSRScale() { return g_fsrScale; }

bool SetFSRScale(float scale)
{
    if (scale < 0.50f || scale > 1.0f) return false;
    float previous = g_fsrScale;
    g_fsrScale = scale;
    if (SaveRendererConfig()) return true;
    g_fsrScale = previous;
    return false;
}

void WriteRendererDiagnostic(const char* stage, const char* version,
    const char* renderer, const char* vendor, bool contextCreated, bool fallback)
{
    char path[1200] = {};
    if (!GetRendererFilePath("Rendering.log", path, sizeof(path)))
    {
        logger->Error("[BetterRendering] Cannot resolve diagnostic log path");
        return;
    }

    FILE* file = fopen(path, "w");
    if (!file)
    {
        logger->Error("[BetterRendering] Cannot create Rendering.log: %s (errno=%d)", path, errno);
        return;
    }

    void* gameLib = aml ? aml->GetLibHandle("libGTASA.so") : NULL;
    void* eglLib = aml ? aml->GetLibHandle("libEGL.so") : NULL;
    fprintf(file, "Better Rendering diagnostic\n");
    fprintf(file, "Stage: %s\n", stage ? stage : "UNKNOWN");
    fprintf(file, "Plugin: loaded\n");
    fprintf(file, "libGTASA.so: %s\n", gameLib ? "FOUND" : "NOT FOUND");
    fprintf(file, "libEGL.so: %s\n", eglLib ? "FOUND" : "NOT FOUND");
    fprintf(file, "EGL context: %s\n", contextCreated ? "CREATED" : "NOT CONFIRMED");
    fprintf(file, "Fallback: %s\n", fallback ? "YES" : "NO");
    fprintf(file, "GL version: %s\n", version ? version : "NOT AVAILABLE YET");
    fprintf(file, "GL renderer: %s\n", renderer ? renderer : "NOT AVAILABLE YET");
    fprintf(file, "GL vendor: %s\n", vendor ? vendor : "NOT AVAILABLE YET");
    fprintf(file, "FSR configured: %s\n", g_fsrEnabled ? "YES (configuration only)" : "NO");
    fprintf(file, "FSR scale: %.2f\n", g_fsrScale);
    fprintf(file, "Note: FSR is not active until a render-pass integration is implemented.\n");
    fclose(file);
    logger->Info("[BetterRendering] Diagnostic log written: %s", path);
}

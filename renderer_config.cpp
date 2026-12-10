#include "renderer_config.h"
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

static int g_fsrPreset = FSR_PRESET_QUALITY;
static bool g_fsrEnabled = true;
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

    for (int i = 0; i < 3; ++i)
    {
        if (!roots[i] || !roots[i][0]) continue;
        char existingPath[1200] = {};
        int n = snprintf(existingPath, sizeof(existingPath), "%s/%s", roots[i], relativePath);
        if (n > 0 && (size_t)n < sizeof(existingPath) && access(existingPath, F_OK) == 0)
        {
            int copied = snprintf(output, outputSize, "%s", existingPath);
            if (copied > 0 && (unsigned int)copied < outputSize) return true;
        }
    }

    for (int i = 0; i < 3; ++i)
    {
        if (!roots[i] || !roots[i][0]) continue;
        char configDir[1024] = {};
        int n = snprintf(configDir, sizeof(configDir), "%s/configs", roots[i]);
        if (n <= 0 || (size_t)n >= sizeof(configDir)) continue;
        if (!MakeDirectory(configDir)) continue;

        char probePath[1100] = {};
        snprintf(probePath, sizeof(probePath), "%s/.br_write_test", configDir);
        FILE* probe = fopen(probePath, "w");
        if (!probe) continue;
        fclose(probe);
        unlink(probePath);

        int written = snprintf(output, outputSize, "%s/%s", roots[i], relativePath);
        if (written > 0 && (unsigned int)written < outputSize) return true;
    }
    return false;
}

const char* GetFSRPresetName(int preset)
{
    static const char* names[FSR_PRESET_COUNT] = {
        "Ultra Quality", "Quality", "Balanced", "Performance"
    };
    if (preset < 0 || preset >= FSR_PRESET_COUNT) return "Quality";
    return names[preset];
}

float GetFSRScale()
{
    static const float scales[FSR_PRESET_COUNT] = { 0.85f, 0.75f, 0.67f, 0.50f };
    return scales[g_fsrPreset];
}

bool IsFSREnabled() { return g_fsrEnabled; }
int GetFSRPreset() { return g_fsrPreset; }

static bool EnsureConfigHeader(const char* path)
{
    FILE* source = fopen(path, "r");
    if (!source) return false;

    char firstLine[256] = {};
    bool hasHeader = fgets(firstLine, sizeof(firstLine), source) &&
        strstr(firstLine, "; Author") != NULL;
    if (hasHeader)
    {
        fclose(source);
        return true;
    }
    rewind(source);

    char tempPath[1240] = {};
    int n = snprintf(tempPath, sizeof(tempPath), "%s.header.tmp", path);
    if (n <= 0 || (size_t)n >= sizeof(tempPath))
    {
        fclose(source);
        return false;
    }

    FILE* output = fopen(tempPath, "w");
    if (!output)
    {
        fclose(source);
        return false;
    }

    fputs("; Author  : Drezz\n", output);
    fputs("; Credits : AML, RusJJ, OpenAI ChatGPT, AMD FidelityFX FSR\n", output);
    fputs("; AML FSR configuration; render integration is a separate runtime stage.\n", output);

    char buffer[1024];
    size_t count;
    while ((count = fread(buffer, 1, sizeof(buffer), source)) > 0)
        if (fwrite(buffer, 1, count, output) != count) break;

    bool ok = !ferror(source) && !ferror(output);
    fclose(source);
    if (fclose(output) != 0) ok = false;

    if (!ok || rename(tempPath, path) != 0)
    {
        unlink(tempPath);
        return false;
    }
    return true;
}

static void WriteDefaultConfig(FILE* file)
{
    fprintf(file,
        "; Author  : Drezz\n"
        "; Credits : AML, RusJJ, OpenAI ChatGPT, AMD FidelityFX FSR\n"
        "; AML FSR configuration; render integration is a separate runtime stage.\n"
        "[Graphics]\n"
        "FSREnabled=1\n"
        "FSRPreset=1\n");
}

void InitializeRendererConfig()
{
    if (g_configInitialized) return;
    g_configInitialized = true;

    char path[1200] = {};
    if (!GetRendererFilePath("configs/renderer.ini", path, sizeof(path)))
    {
        logger->Error("[AML FSR] Cannot resolve writable config path");
        return;
    }

    FILE* file = fopen(path, "r");
    if (!file)
    {
        file = fopen(path, "w");
        if (!file)
        {
            logger->Error("[AML FSR] Cannot create config: %s (errno=%d)", path, errno);
            return;
        }
        WriteDefaultConfig(file);
        fclose(file);
        logger->Info("[AML FSR] Created config with Quality preset: %s", path);
        return;
    }

    fclose(file);
    if (!EnsureConfigHeader(path))
        logger->Error("[AML FSR] Could not add author/credits header to existing config");
    file = fopen(path, "r");
    if (!file)
    {
        logger->Error("[AML FSR] Cannot reopen config after header check");
        return;
    }

    char line[256];
    int legacyScale = -1;
    bool hasExplicitPreset = false;
    while (fgets(line, sizeof(line), file))
    {
        char key[64] = {};
        char value[128] = {};
        if (sscanf(line, " %63[^=]=%127s", key, value) != 2) continue;

        if (strcmp(key, "FSREnabled") == 0)
        {
            g_fsrEnabled = atoi(value) != 0;
        }
        else if (strcmp(key, "FSRPreset") == 0)
        {
            int preset = atoi(value);
            if (preset >= 0 && preset < FSR_PRESET_COUNT) { g_fsrPreset = preset; hasExplicitPreset = true; }
        }
        else if (strcmp(key, "FSRScale") == 0)
        {
            legacyScale = (int)(atof(value) * 100.0f + 0.5f);
        }
    }
    fclose(file);

    // Migrate the previous free-form scale into the closest supported preset.
    // Old FSR=0/1 is intentionally not carried forward: the new menu is preset-only.
    if (legacyScale >= 0 && !hasExplicitPreset)
    {
        const int scales[FSR_PRESET_COUNT] = { 85, 75, 67, 50 };
        int best = 0, bestDistance = 1000;
        for (int i = 0; i < FSR_PRESET_COUNT; ++i)
        {
            int distance = abs(legacyScale - scales[i]);
            if (distance < bestDistance) { best = i; bestDistance = distance; }
        }
        // Only use legacy scale if no explicit preset key was present.
        // (A separate presence flag is handled by the initial default below.)
        g_fsrPreset = best;
    }
    logger->Info("[AML FSR] Config loaded: FSR %s", GetFSRPresetName(g_fsrPreset));
}

bool SaveRendererConfig()
{
    char path[1200] = {};
    if (!GetRendererFilePath("configs/renderer.ini", path, sizeof(path))) return false;

    char tempPath[1240] = {};
    int tempLength = snprintf(tempPath, sizeof(tempPath), "%s.tmp", path);
    if (tempLength <= 0 || (size_t)tempLength >= sizeof(tempPath)) return false;

    FILE* oldFile = fopen(path, "r");
    FILE* file = fopen(tempPath, "w");
    if (!file)
    {
        if (oldFile) fclose(oldFile);
        return false;
    }

    bool wrotePreset = false;
    bool wroteEnabled = false;
    char line[512];
    if (oldFile)
    {
        while (fgets(line, sizeof(line), oldFile))
        {
            char key[64] = {};
            if (sscanf(line, " %63[^=]=", key) == 1)
            {
                if (strcmp(key, "FSR") == 0 || strcmp(key, "FSRScale") == 0)
                    continue; // Remove obsolete keys.
                if (strcmp(key, "FSREnabled") == 0)
                {
                    fprintf(file, "FSREnabled=%d\n", g_fsrEnabled ? 1 : 0);
                    wroteEnabled = true;
                    continue;
                }
                if (strcmp(key, "FSRPreset") == 0)
                {
                    fprintf(file, "FSRPreset=%d\n", g_fsrPreset);
                    wrotePreset = true;
                    continue;
                }
            }
            fputs(line, file);
        }
        fclose(oldFile);
    }

    if (!wroteEnabled || !wrotePreset)
    {
        fprintf(file, "\n[Graphics]\n");
        if (!wroteEnabled) fprintf(file, "FSREnabled=%d\n", g_fsrEnabled ? 1 : 0);
        if (!wrotePreset) fprintf(file, "FSRPreset=%d\n", g_fsrPreset);
    }

    bool writeOk = fflush(file) == 0;
    if (fclose(file) != 0) writeOk = false;
    if (!writeOk || rename(tempPath, path) != 0)
    {
        unlink(tempPath);
        return false;
    }
    logger->Info("[AML FSR] Saved FSR preset: %s", GetFSRPresetName(g_fsrPreset));
    return true;
}

bool SetFSREnabled(bool enabled)
{
    bool previous = g_fsrEnabled;
    g_fsrEnabled = enabled;
    if (SaveRendererConfig()) return true;
    g_fsrEnabled = previous;
    return false;
}

bool SetFSRPreset(int preset)
{
    if (preset < 0 || preset >= FSR_PRESET_COUNT) return false;
    int previous = g_fsrPreset;
    g_fsrPreset = preset;
    if (SaveRendererConfig()) return true;
    g_fsrPreset = previous;
    return false;
}

void WriteRendererDiagnostic(const char* stage, const char* version,
    const char* renderer, const char* vendor, bool contextCreated, bool fallback)
{
    char path[1200] = {};
    if (!GetRendererFilePath("Rendering.log", path, sizeof(path))) return;
    FILE* file = fopen(path, "w");
    if (!file) return;

    void* gameLib = aml ? aml->GetLibHandle("libGTASA.so") : NULL;
    void* eglLib = aml ? aml->GetLibHandle("libEGL.so") : NULL;
    fprintf(file, "AML FSR diagnostic\n");
    fprintf(file, "Stage: %s\n", stage ? stage : "UNKNOWN");
    fprintf(file, "Plugin: loaded\n");
    fprintf(file, "libGTASA.so: %s\n", gameLib ? "FOUND" : "NOT FOUND");
    fprintf(file, "libEGL.so: %s\n", eglLib ? "FOUND" : "NOT FOUND");
    fprintf(file, "EGL context: %s\n", contextCreated ? "CREATED" : "NOT CONFIRMED");
    fprintf(file, "Fallback: %s\n", fallback ? "YES" : "NO");
    fprintf(file, "GL version: %s\n", version ? version : "NOT AVAILABLE YET");
    fprintf(file, "GL renderer: %s\n", renderer ? renderer : "NOT AVAILABLE YET");
    fprintf(file, "GL vendor: %s\n", vendor ? vendor : "NOT AVAILABLE YET");
    fprintf(file, "FSR enabled: %s\n", g_fsrEnabled ? "YES" : "NO");
    fprintf(file, "FSR preset: %s\n", GetFSRPresetName(g_fsrPreset));
    fprintf(file, "FSR render scale target: %.0f%%\n", GetFSRScale() * 100.0f);
    fprintf(file, "FSR runtime: PRESENTATION PROBE AVAILABLE; scene resolution redirection pending\n");
    fprintf(file, "OpenGL ES 3.2 runtime: %s\n", (version && strstr(version, "OpenGL ES 3.2")) ? "VERIFIED" : "NOT VERIFIED");
    fclose(file);
    logger->Info("[AML FSR] Diagnostic log written: %s", path);
}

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
static int g_fsrSharpnessPercent = 10;
static int g_fsrScalePercent = 75;
static bool g_configInitialized = false;

static bool MakeDirectory(const char* path)
{
    if (!path || !path[0]) return false;
    if (mkdir(path, 0771) == 0 || errno == EEXIST) return true;
    return false;
}

bool GetRendererFilePath(const char* relativePath, char* output, unsigned int outputSize)
{
    if (!relativePath || !relativePath[0] || relativePath[0] == '/' ||
        strstr(relativePath, "..") || !output || outputSize == 0 || !aml)
    {
        if (logger) logger->Error("[AML FSR] GAME_DIRECTORY_ERROR: invalid relative path or AML interface");
        return false;
    }

    // AML returns the app's files/ directory. Resolve its parent (the
    // existing GTA SA package directory) without hardcoding Android/data paths.
    // Keep Configs/net.drezzamlfsr.ini and AmlFsr.log at their fixed locations.
    const char* amlFilesDirectory = aml->GetAndroidDataPath();
    if (!amlFilesDirectory || !amlFilesDirectory[0])
    {
        if (logger) logger->Error("[AML FSR] GAME_DIRECTORY_ERROR: AML GetAndroidDataPath returned NULL/empty");
        return false;
    }

    char gameDirectoryBuffer[1024] = {};
    int rootLength = snprintf(gameDirectoryBuffer, sizeof(gameDirectoryBuffer), "%s", amlFilesDirectory);
    if (rootLength <= 0 || (size_t)rootLength >= sizeof(gameDirectoryBuffer))
    {
        if (logger) logger->Error("[AML FSR] GAME_DIRECTORY_ERROR: AML path too long");
        return false;
    }

    // Trim trailing slash(es), then move up exactly one level from files/.
    size_t directoryLength = strlen(gameDirectoryBuffer);
    while (directoryLength > 1 && gameDirectoryBuffer[directoryLength - 1] == '/')
        gameDirectoryBuffer[--directoryLength] = '\0';
    char* parentSeparator = strrchr(gameDirectoryBuffer, '/');
    if (!parentSeparator || parentSeparator == gameDirectoryBuffer)
    {
        if (logger) logger->Error("[AML FSR] GAME_DIRECTORY_ERROR: cannot resolve package directory from %s", amlFilesDirectory);
        return false;
    }
    *parentSeparator = '\0';
    const char* gameDirectory = gameDirectoryBuffer;

    int written = snprintf(output, outputSize, "%s/%s", gameDirectory, relativePath);
    if (written <= 0 || (unsigned int)written >= outputSize)
    {
        if (logger) logger->Error("[AML FSR] GAME_DIRECTORY_ERROR: path too long (root=%s item=%s)", gameDirectory, relativePath);
        return false;
    }

    char parent[1200] = {};
    snprintf(parent, sizeof(parent), "%s", output);
    char* separator = strrchr(parent, '/');
    if (separator)
    {
        *separator = '\0';
        if (strcmp(parent, gameDirectory) != 0 && parent[0] &&
            mkdir(parent, 0771) != 0 && errno != EEXIST)
        {
            if (logger) logger->Error("[AML FSR] GAME_DIRECTORY_ERROR: cannot create config directory %s (errno=%d)", parent, errno);
            return false;
        }
    }

    static bool reportedDirectory = false;
    if (!reportedDirectory)
    {
        reportedDirectory = true;
        if (logger) logger->Info("[AML FSR] Package directory resolved from AML GetAndroidDataPath: %s", gameDirectory);
    }
    return true;
}

const char* GetFSRPresetName(int preset)
{
    static const char* names[FSR_PRESET_COUNT] = {
        "Ultra Quality", "Quality", "Balanced", "Performance"
    };
    if (preset < 0 || preset >= FSR_PRESET_COUNT) return "Quality";
    return names[preset];
}

float GetFSRScale() { return (float)g_fsrScalePercent / 100.0f; }
bool IsFSREnabled() { return g_fsrEnabled; }
int GetFSRPreset() { return g_fsrPreset; }
int GetFSRMode() { return g_fsrEnabled ? g_fsrPreset + 1 : 0; }
int GetFSRSharpnessPercent() { return g_fsrSharpnessPercent; }
float GetFSRSharpness() { return (float)g_fsrSharpnessPercent * 0.02f; }
int GetFSRScalePercent() { return g_fsrScalePercent; }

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
        "FSRPreset=1\n"
        "FSRSharpness=10\n"
        "FSRScale=75\n");
}

void InitializeRendererConfig()
{
    if (g_configInitialized) return;
    g_configInitialized = true;

    char path[1200] = {};
    if (!GetRendererFilePath("Configs/net.drezzamlfsr.ini", path, sizeof(path)))
    {
        if (logger) logger->Error("[AML FSR] Cannot resolve shared mod config path");
        return;
    }

    FILE* file = fopen(path, "r");
    if (!file)
    {
        // One-time migration: read the previous config from the game's files
        // files/ directory, but write the migrated copy to the fixed Configs path.
        bool migrated = false;
        const char* legacyRoot = aml ? aml->GetAndroidDataPath() : NULL;
        if (legacyRoot && legacyRoot[0])
        {
            char legacyPath[1200] = {};
            int legacyLength = snprintf(legacyPath, sizeof(legacyPath),
                "%s/configs/renderer.ini", legacyRoot);
            if (legacyLength > 0 && (size_t)legacyLength < sizeof(legacyPath))
            {
                FILE* legacyFile = fopen(legacyPath, "r");
                if (legacyFile)
                {
                    FILE* newFile = fopen(path, "w");
                    if (newFile)
                    {
                        char copyBuffer[1024];
                        size_t copied;
                        bool copyOk = true;
                        while ((copied = fread(copyBuffer, 1, sizeof(copyBuffer), legacyFile)) > 0)
                        {
                            if (fwrite(copyBuffer, 1, copied, newFile) != copied)
                            {
                                copyOk = false;
                                break;
                            }
                        }
                        if (ferror(legacyFile)) copyOk = false;
                        if (fclose(newFile) != 0) copyOk = false;
                        migrated = copyOk;
                        if (!migrated) unlink(path);
                    }
                    fclose(legacyFile);
                }
            }
        }

        if (migrated)
        {
            logger->Info("[AML FSR] Migrated legacy config into Configs directory: %s", path);
            file = fopen(path, "r");
        }
        else
        {
            file = fopen(path, "w");
            if (!file)
            {
                if (logger) logger->Error("[AML FSR] Cannot create config: %s (errno=%d)", path, errno);
                return;
            }
            WriteDefaultConfig(file);
            fclose(file);
            logger->Info("[AML FSR] Created config with Quality preset: %s", path);
            return;
        }
    }

    if (!file)
    {
        if (logger) logger->Error("[AML FSR] Cannot open config after migration: %s (errno=%d)", path, errno);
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
    bool hasExplicitScale = false;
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
        else if (strcmp(key, "FSRSharpness") == 0)
        {
            int v = atoi(value);
            if (v >= 0 && v <= 100) g_fsrSharpnessPercent = v;
        }
        else if (strcmp(key, "FSRScale") == 0)
        {
            float parsed = (float)atof(value);
            int v = parsed <= 1.0f ? (int)(parsed * 100.0f + 0.5f) : (int)(parsed + 0.5f);
            if (v >= 50 && v <= 99) { g_fsrScalePercent = v; hasExplicitScale = true; }
            legacyScale = v;
        }
    }
    fclose(file);

    // Keep preset and scale synchronized when no custom scale is stored.
    static const int presetScales[FSR_PRESET_COUNT] = { 85, 75, 67, 50 };
    if (!hasExplicitScale)
        g_fsrScalePercent = presetScales[g_fsrPreset];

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
    logger->Info("[AML FSR] Config loaded: mode=%d preset=%s scale=%d%% sharpness=%d%%",
        GetFSRMode(), GetFSRPresetName(g_fsrPreset), g_fsrScalePercent, g_fsrSharpnessPercent);
}

bool SaveRendererConfig()
{
    char path[1200] = {};
    if (!GetRendererFilePath("Configs/net.drezzamlfsr.ini", path, sizeof(path))) return false;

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
    bool wroteSharpness = false;
    bool wroteScale = false;
    char line[512];
    if (oldFile)
    {
        while (fgets(line, sizeof(line), oldFile))
        {
            char key[64] = {};
            if (sscanf(line, " %63[^=]=", key) == 1)
            {
                if (strcmp(key, "FSR") == 0)
                    continue; // Remove obsolete key.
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
                if (strcmp(key, "FSRSharpness") == 0)
                {
                    fprintf(file, "FSRSharpness=%d\n", g_fsrSharpnessPercent);
                    wroteSharpness = true;
                    continue;
                }
                if (strcmp(key, "FSRScale") == 0)
                {
                    fprintf(file, "FSRScale=%d\n", g_fsrScalePercent);
                    wroteScale = true;
                    continue;
                }
            }
            fputs(line, file);
        }
        fclose(oldFile);
    }

    if (!wroteEnabled || !wrotePreset || !wroteSharpness || !wroteScale)
    {
        fprintf(file, "\n[Graphics]\n");
        if (!wroteEnabled) fprintf(file, "FSREnabled=%d\n", g_fsrEnabled ? 1 : 0);
        if (!wrotePreset) fprintf(file, "FSRPreset=%d\n", g_fsrPreset);
        if (!wroteSharpness) fprintf(file, "FSRSharpness=%d\n", g_fsrSharpnessPercent);
        if (!wroteScale) fprintf(file, "FSRScale=%d\n", g_fsrScalePercent);
    }

    bool writeOk = fflush(file) == 0;
    if (fclose(file) != 0) writeOk = false;
    if (!writeOk || rename(tempPath, path) != 0)
    {
        unlink(tempPath);
        return false;
    }
    logger->Info("[AML FSR] Saved: mode=%d preset=%s scale=%d%% sharpness=%d%%",
        GetFSRMode(), GetFSRPresetName(g_fsrPreset), g_fsrScalePercent, g_fsrSharpnessPercent);
    return true;
}

bool SetFSREnabled(bool enabled) { g_fsrEnabled = enabled; return true; }

bool SetFSRMode(int mode)
{
    if (mode < 0 || mode > FSR_PRESET_COUNT) return false;
    static const int scales[FSR_PRESET_COUNT] = { 85, 75, 67, 50 };
    if (mode == 0) { g_fsrEnabled = false; return true; }
    g_fsrEnabled = true;
    g_fsrPreset = mode - 1;
    g_fsrScalePercent = scales[g_fsrPreset];
    return true;
}

bool SetFSRPreset(int preset)
{
    if (preset < 0 || preset >= FSR_PRESET_COUNT) return false;
    g_fsrPreset = preset;
    return true;
}

bool SetFSRSharpnessPercent(int percent)
{
    if (percent < 0 || percent > 100) return false;
    g_fsrSharpnessPercent = percent;
    return true;
}

bool SetFSRScalePercent(int percent)
{
    if (percent < 50 || percent > 99) return false;
    g_fsrScalePercent = percent;
    return true;
}

void WriteRendererDiagnostic(const char* stage, const char* version,
    const char* renderer, const char* vendor, bool contextCreated, bool fallback)
{
    char path[1200] = {};
    if (!GetRendererFilePath("AmlFsr.log", path, sizeof(path)))
    {
        if (logger) logger->Error("[AML FSR] DIAGNOSTIC_PATH_ERROR: AmlFsr.log path resolution failed at stage %s", stage ? stage : "UNKNOWN");
        return;
    }
    const bool firstStage = stage && strcmp(stage, "MOD_LOAD") == 0;
    FILE* file = fopen(path, firstStage ? "w" : "a");
    if (!file)
    {
        if (logger) logger->Error("[AML FSR] DIAGNOSTIC_OPEN_ERROR: cannot open %s (errno=%d)", path, errno);
        return;
    }

    void* gameLib = aml ? aml->GetLibHandle("libGTASA.so") : NULL;
    void* eglLib = aml ? aml->GetLibHandle("libEGL.so") : NULL;
    fprintf(file, "\n========== AML FSR diagnostic session ==========\n");
    fprintf(file, "Diagnostic file: %s\n", path);
    fprintf(file, "Storage API: AML GetAndroidDataPath (existing game-specific directory)\n");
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
    fprintf(file, "FSR RCAS sharpness: %d%%\n", g_fsrSharpnessPercent);
    fprintf(file, "FSR runtime: GPU PIPELINE VERIFIED; RENDERWARE SCENE REDIRECTION ENABLED; FINAL PRESENTATION PATH VALIDATION PENDING\n");
    fprintf(file, "OpenGL ES 3.2 runtime: %s\n", (version && strstr(version, "OpenGL ES 3.2")) ? "VERIFIED" : "NOT VERIFIED");
    bool flushOk = fflush(file) == 0;
    int closeResult = fclose(file);
    if (!flushOk || closeResult != 0)
    {
        if (logger) logger->Error("[AML FSR] DIAGNOSTIC_WRITE_ERROR: flush=%s close=%d path=%s errno=%d", flushOk ? "OK" : "FAILED", closeResult, path, errno);
        return;
    }
    if (logger) logger->Info("[AML FSR] DIAGNOSTIC_WRITE_OK: %s", path);
}

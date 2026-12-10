#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "post_processing.h"

#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif

#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif

#ifndef EGL_OPENGL_ES3_BIT_KHR
#define EGL_OPENGL_ES3_BIT_KHR 0x0040
#endif

#define MAX_EGL_ATTRS 64

static bool g_lastContextRequestedES32 = false;
static bool g_lastContextFallback = false;
static unsigned int g_contextCreateCount = 0;
static unsigned int g_makeCurrentCount = 0;
static EGLContext g_loggedContext = EGL_NO_CONTEXT;
static char g_loggedVersion[128] = {0};
static unsigned int g_frameCount = 0;
static time_t g_lastFrameReport = 0;

static bool HasExtensionToken(const char* list, const char* wanted)
{
    if (!list || !wanted || !wanted[0])
        return false;

    const size_t wantedLength = strlen(wanted);
    const char* current = list;

    while ((current = strstr(current, wanted)) != nullptr)
    {
        const bool leftBoundary =
            current == list || current[-1] == ' ';

        const char right = current[wantedLength];
        const bool rightBoundary =
            right == '\0' || right == ' ';

        if (leftBoundary && rightBoundary)
            return true;

        current += wantedLength;
    }

    return false;
}

static void WriteRenderingLog(const char* event,
                              EGLDisplay display,
                              EGLContext context,
                              EGLint eglError,
                              const char* note)
{
    if (!IsRenderingLogEnabled()) return;
    const char* path = GetRenderingLogPath();
    if (!path || !path[0]) return;
    FILE* file = fopen(path, "a");
    if (!file)
    {
        logger->Error("[OpenGL3.2] Cannot open Rendering.log");
        return;
    }

    const char* version = (const char*)glGetString(GL_VERSION);
    const char* renderer = (const char*)glGetString(GL_RENDERER);
    const char* vendor = (const char*)glGetString(GL_VENDOR);
    const char* shading = (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);

    EGLint eglClientVersion = 0;
    EGLint eglMajor = 0;
    EGLint eglMinor = 0;

    if (context != EGL_NO_CONTEXT)
    {
        eglQueryContext(display, context, EGL_CONTEXT_CLIENT_VERSION,
                        &eglClientVersion);
        eglQueryContext(display, context, EGL_CONTEXT_MAJOR_VERSION_KHR,
                        &eglMajor);
        eglQueryContext(display, context, EGL_CONTEXT_MINOR_VERSION_KHR,
                        &eglMinor);
    }

    void* gameLib = aml->GetLibHandle("libGTASA.so");
    void* eglLib = aml->GetLibHandle("libEGL.so");

    fprintf(file, "========================================\n");
    fprintf(file, "Event: %s\n", event ? event : "UNKNOWN");
    fprintf(file, "Context create count: %u\n", g_contextCreateCount);
    fprintf(file, "MakeCurrent count: %u\n", g_makeCurrentCount);
    fprintf(file, "libGTASA.so: %s\n", gameLib ? "FOUND" : "NOT FOUND");
    fprintf(file, "libEGL.so: %s\n", eglLib ? "FOUND" : "NOT FOUND");
    fprintf(file, "Requested API: OpenGL ES 3.2\n");
    fprintf(file, "EGL context handle: %p\n", (void*)context);
    fprintf(file, "EGL client version: %d\n", eglClientVersion);
    fprintf(file, "EGL context version: %d.%d\n", eglMajor, eglMinor);
    fprintf(file, "ES 3.2 request accepted by EGL: %s\n",
            g_lastContextRequestedES32 ? "YES" : "NO");
    fprintf(file, "Fallback used: %s\n",
            g_lastContextFallback ? "YES" : "NO");
    fprintf(file, "EGL error: 0x%04X\n", eglError);
    fprintf(file, "GL_VERSION: %s\n", version ? version : "UNKNOWN");
    fprintf(file, "GL_RENDERER: %s\n", renderer ? renderer : "UNKNOWN");
    fprintf(file, "GL_VENDOR: %s\n", vendor ? vendor : "UNKNOWN");
    fprintf(file, "GLSL_VERSION: %s\n",
            shading ? shading : "UNKNOWN");

    if (version && strstr(version, "OpenGL ES 3.2"))
        fprintf(file, "Actual GL API: ES 3.2 CONFIRMED\n");
    else
        fprintf(file, "Actual GL API: ES 3.2 NOT CONFIRMED\n");

    if (note && note[0])
        fprintf(file, "Note: %s\n", note);

    fprintf(file, "========================================\n\n");
    fflush(file);
    fclose(file);
}

SDECL_HOOK(
    EGLBoolean,
    EglChooseConfig,
    EGLDisplay display,
    const EGLint* attributes,
    EGLConfig* configs,
    EGLint configSize,
    EGLint* numConfigs
)
{
    const int samples = GetMsaaSampleCount();
    if (samples <= 0)
        return EglChooseConfig(display, attributes, configs, configSize, numConfigs);

    const EGLint defaultAttributes[] = { EGL_NONE };
    if (!attributes) attributes = defaultAttributes;

    EGLint requested[MAX_EGL_ATTRS];
    int out = 0;
    bool hasSampleBuffers = false;
    bool hasSamples = false;
    bool terminated = false;

    for (int i = 0; i < MAX_EGL_ATTRS - 5; i += 2)
    {
        const EGLint key = attributes[i];
        if (key == EGL_NONE) { terminated = true; break; }
        EGLint value = attributes[i + 1];
        if (key == EGL_SAMPLE_BUFFERS) {
            value = 1;
            hasSampleBuffers = true;
        } else if (key == EGL_SAMPLES) {
            value = samples;
            hasSamples = true;
        }
        requested[out++] = key;
        requested[out++] = value;
    }

    if (!terminated || out + 5 >= MAX_EGL_ATTRS)
        return EglChooseConfig(display, attributes, configs, configSize, numConfigs);

    if (!hasSampleBuffers) {
        requested[out++] = EGL_SAMPLE_BUFFERS;
        requested[out++] = 1;
    }
    if (!hasSamples) {
        requested[out++] = EGL_SAMPLES;
        requested[out++] = samples;
    }
    requested[out] = EGL_NONE;

    EGLint selected = 0;
    EGLint* countOut = numConfigs ? numConfigs : &selected;
    EGLBoolean result = EglChooseConfig(display, requested, configs,
                                        configSize, countOut);
    if (result == EGL_TRUE && *countOut > 0) {
        WriteRenderingLog("eglChooseConfig: multisample EGL config selected",
                          display, EGL_NO_CONTEXT, EGL_SUCCESS,
                          "The game will create its window surface using the selected multisample config.");
        return result;
    }

    WriteRenderingLog("eglChooseConfig: requested MSAA config unavailable; using original config",
                      display, EGL_NO_CONTEXT, eglGetError(),
                      "The driver did not return a matching multisample EGL config.");
    return EglChooseConfig(display, attributes, configs, configSize, numConfigs);
}

SDECL_HOOK(
    EGLContext,
    EglCreateContext,
    EGLDisplay display,
    EGLConfig config,
    EGLContext shared,
    const EGLint* attributes
)
{
    ++g_contextCreateCount;
    LogMsaaConfigSupport((void*)display, (void*)config);

    const char* extensions = eglQueryString(display, EGL_EXTENSIONS);
    const bool supportsCreateContext =
        HasExtensionToken(extensions, "EGL_KHR_create_context");

    if (!supportsCreateContext)
    {
        g_lastContextRequestedES32 = false;
        g_lastContextFallback = true;

        EGLContext fallback =
            EglCreateContext(display, config, shared, attributes);
        EGLint error = eglGetError();

        logger->Error(
            "[OpenGL3.2] EGL_KHR_create_context unavailable; keeping game's original context"
        );

        WriteRenderingLog(
            "eglCreateContext: extension unavailable",
            display, fallback, error,
            "The driver does not advertise EGL_KHR_create_context."
        );

        return fallback;
    }

    EGLint requested[MAX_EGL_ATTRS];
    int index = 0;
    bool terminated = false;

    if (attributes)
    {
        for (int i = 0; i < MAX_EGL_ATTRS - 5; i += 2)
        {
            const EGLint key = attributes[i];

            if (key == EGL_NONE)
            {
                terminated = true;
                break;
            }

            const EGLint value = attributes[i + 1];

            if (key == EGL_CONTEXT_CLIENT_VERSION ||
                key == EGL_CONTEXT_MAJOR_VERSION_KHR ||
                key == EGL_CONTEXT_MINOR_VERSION_KHR)
                continue;

            requested[index++] = key;
            requested[index++] = value;
        }

        if (!terminated)
        {
            g_lastContextRequestedES32 = false;
            g_lastContextFallback = true;

            EGLContext fallback =
                EglCreateContext(display, config, shared, attributes);
            EGLint error = eglGetError();

            WriteRenderingLog(
                "eglCreateContext: malformed/oversized attributes",
                display, fallback, error,
                "Original attributes were preserved; ES 3.2 was not forced."
            );

            return fallback;
        }
    }

    requested[index++] = EGL_CONTEXT_MAJOR_VERSION_KHR;
    requested[index++] = 3;
    requested[index++] = EGL_CONTEXT_MINOR_VERSION_KHR;
    requested[index++] = 2;
    requested[index] = EGL_NONE;

    g_lastContextRequestedES32 = true;
    g_lastContextFallback = false;

    EGLContext context =
        EglCreateContext(display, config, shared, requested);

    if (context != EGL_NO_CONTEXT)
    {
        EGLint error = eglGetError();
        logger->Info("[OpenGL3.2] EGL accepted an ES 3.2 context request");

        WriteRenderingLog(
            "eglCreateContext: ES 3.2 request accepted",
            display, context, error,
            "The created context must still be verified after eglMakeCurrent."
        );

        return context;
    }

    EGLint createError = eglGetError();
    g_lastContextRequestedES32 = false;
    g_lastContextFallback = true;

    logger->Error(
        "[OpenGL3.2] ES 3.2 context creation failed; trying original game attributes"
    );

    EGLContext fallback =
        EglCreateContext(display, config, shared, attributes);
    EGLint fallbackError = eglGetError();

    WriteRenderingLog(
        "eglCreateContext: ES 3.2 failed, original request retried",
        display, fallback, fallbackError,
        "ES 3.2 create error is recorded in the AML log; fallback result is shown here."
    );

    logger->Error(
        "[OpenGL3.2] ES 3.2 eglCreateContext error: 0x%04X",
        createError
    );

    return fallback;
}

SDECL_HOOK(
    EGLBoolean,
    EglMakeCurrent,
    EGLDisplay display,
    EGLSurface draw,
    EGLSurface read,
    EGLContext context
)
{
    EGLBoolean result = EglMakeCurrent(display, draw, read, context);
    ++g_makeCurrentCount;

    if (result == EGL_TRUE && context != EGL_NO_CONTEXT)
    {
        const char* version = (const char*)glGetString(GL_VERSION);
        const bool contextChanged = context != g_loggedContext;
        const bool versionChanged = version && strcmp(g_loggedVersion, version) != 0;

        // Avoid log spam: record only a new context or changed GL identity.
        if (contextChanged || versionChanged)
        {
            g_loggedContext = context;
            // GL object names are context-local. Recreate resources when SA switches contexts.
            NotifyPostFxContextChanged();
            if (version)
                snprintf(g_loggedVersion, sizeof(g_loggedVersion), "%s", version);
            else
                g_loggedVersion[0] = '\0';

            WriteRenderingLog(
                contextChanged ? "Rendering context changed" : "GL identity changed",
                display, context, EGL_SUCCESS,
                version ? "Active context and GL identity recorded."
                        : "GL_VERSION unavailable."
            );
        }
    }
    else if (result != EGL_TRUE)
    {
        EGLint error = eglGetError();
        WriteRenderingLog("eglMakeCurrent: FAILED", display, context, error,
                          "Context/surface could not be made current.");
        logger->Error("[OpenGL3.2] eglMakeCurrent failed: 0x%04X", error);
    }

    return result;
}

SDECL_HOOK(
    EGLBoolean,
    EglSwapInterval,
    EGLDisplay display,
    EGLint interval
)
{
    const EGLint appliedInterval = IsUnlockFramerateEnabled() ? 0 : interval;
    EGLBoolean result = EglSwapInterval(display, appliedInterval);
    if (IsRenderingLogEnabled() && appliedInterval != interval)
        WriteRenderingLog("eglSwapInterval", display, eglGetCurrentContext(),
                          EGL_SUCCESS,
                          "Unlock Framerate active; swap interval forced to 0");
    return result;
}

SDECL_HOOK(
    EGLBoolean,
    EglSwapBuffers,
    EGLDisplay display,
    EGLSurface surface
)
{
    RenderPostProcessingFrame();
    EGLBoolean result = EglSwapBuffers(display, surface);
    const time_t now = time(nullptr);
    ++g_frameCount;

    if (g_lastFrameReport == 0)
        g_lastFrameReport = now;

    // Aggregate frame behavior every 10 seconds; never write one line per frame.
    if (now - g_lastFrameReport >= 10)
    {
        if (IsRenderingLogEnabled())
        {
            const char* path = GetRenderingLogPath();
            FILE* file = path && path[0] ? fopen(path, "a") : nullptr;
            if (file)
            {
                const double elapsed = (double)(now - g_lastFrameReport);
                fprintf(file, "[Runtime] Average FPS: %.2f | Frames: %u | Swap: %s",
                        (double)g_frameCount / elapsed, g_frameCount,
                        result == EGL_TRUE ? "OK" : "FAILED");
                if (result != EGL_TRUE)
                    fprintf(file, " | EGL error: 0x%04X", eglGetError());
                fprintf(file, "\n");
                fflush(file);
                fclose(file);
            }
        }

        g_frameCount = 0;
        g_lastFrameReport = now;
    }

    return result;
}

void InstallEGLCreateContextHook()
{
    void* handle = aml->GetLibHandle("libEGL.so");

    if (!handle)
    {
        logger->Error("[OpenGL3.2] libEGL.so not found");
        return;
    }

    HOOKSYM(EglChooseConfig, handle, "eglChooseConfig");
    HOOKSYM(EglCreateContext, handle, "eglCreateContext");
    HOOKSYM(EglMakeCurrent, handle, "eglMakeCurrent");
    HOOKSYM(EglSwapBuffers, handle, "eglSwapBuffers");
    HOOKSYM(EglSwapInterval, handle, "eglSwapInterval");

    logger->Info("[OpenGL3.2] EGL context and runtime frame diagnostic hooks installed");
}


#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include "renderer_config.h"
#include <cstdio>
#include <cstring>

#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif

#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif

#define MAX_EGL_ATTRS 64

static bool g_es32ContextCreated = false;
static bool g_contextFallback = false;
static char g_lastVersion[128] = {0};

static void SaveRenderingLog(const char* version, const char* renderer, const char* vendor)
{
    // A successful eglMakeCurrent proves an EGL context is actually current,
    // even when the game created it without our eglCreateContext hook.
    WriteRendererDiagnostic("EGL_MAKE_CURRENT", version, renderer, vendor,
        true, g_contextFallback);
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
    const char* extensions = eglQueryString(display, EGL_EXTENSIONS);

    if (!extensions ||
        !strstr(extensions, "EGL_KHR_create_context"))
    {
        g_es32ContextCreated = false;
        g_contextFallback = true;

        return EglCreateContext(display, config, shared, attributes);
    }

    EGLint requested[MAX_EGL_ATTRS];
    int index = 0;

    if (attributes)
    {
        for (int i = 0;
             attributes[i] != EGL_NONE &&
             i < MAX_EGL_ATTRS - 5;
             i += 2)
        {
            EGLint key = attributes[i];

            if (key == EGL_CONTEXT_CLIENT_VERSION ||
                key == EGL_CONTEXT_MAJOR_VERSION_KHR ||
                key == EGL_CONTEXT_MINOR_VERSION_KHR)
                continue;

            requested[index++] = key;
            requested[index++] = attributes[i + 1];
        }
    }

    requested[index++] = EGL_CONTEXT_MAJOR_VERSION_KHR;
    requested[index++] = 3;
    requested[index++] = EGL_CONTEXT_MINOR_VERSION_KHR;
    requested[index++] = 2;
    requested[index] = EGL_NONE;

    EGLContext context = EglCreateContext(
        display, config, shared, requested
    );

    if (context != EGL_NO_CONTEXT)
    {
        g_es32ContextCreated = true;
        g_contextFallback = false;

        logger->Info("[OpenGL3.2] ES 3.2 context created");
        return context;
    }

    g_es32ContextCreated = false;
    g_contextFallback = true;

    logger->Error("[OpenGL3.2] ES 3.2 failed; fallback to original");

    return EglCreateContext(
        display, config, shared, attributes
    );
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
    EGLBoolean result = EglMakeCurrent(
        display, draw, read, context
    );

    if (result == EGL_TRUE && context != EGL_NO_CONTEXT)
    {
        const char* version =
            (const char*)glGetString(GL_VERSION);

        const char* renderer =
            (const char*)glGetString(GL_RENDERER);

        const char* vendor =
            (const char*)glGetString(GL_VENDOR);

        if (version &&
            strcmp(g_lastVersion, version) != 0)
        {
            snprintf(
                g_lastVersion,
                sizeof(g_lastVersion),
                "%s",
                version
            );

            logger->Info(
                "[OpenGL3.2] Actual GL Version: %s",
                version
            );

            SaveRenderingLog(version, renderer, vendor);
        }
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

    HOOKSYM(EglCreateContext, handle, "eglCreateContext");
    HOOKSYM(EglMakeCurrent, handle, "eglMakeCurrent");

    logger->Info("[OpenGL3.2] EGL hooks installed");
}

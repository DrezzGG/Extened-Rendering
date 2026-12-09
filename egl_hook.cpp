
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <cstdio>
#include <cstring>

#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif

#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif

#define EGL32_MAX_ATTRS 64

static char g_lastVersion[128] = {0};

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

    bool supported = extensions &&
        strstr(extensions, "EGL_KHR_create_context");

    if (!supported)
        return EglCreateContext(display, config, shared, attributes);

    EGLint requested[EGL32_MAX_ATTRS];
    int index = 0;

    if (attributes)
    {
        for (int i = 0;
             attributes[i] != EGL_NONE &&
             i < EGL32_MAX_ATTRS - 4;
             i += 2)
        {
            EGLint key = attributes[i];

            if (key == EGL_CONTEXT_CLIENT_VERSION ||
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

#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif

#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif

#define EGL32_MAX_ATTRS 64

static char g_lastVersion[128] = {0};

static void SaveVersionFile(const char* status, const char* version)
{
    mkdir("/storage/emulated/0/Android_unprotected", 0777);

    FILE* file = fopen(
        "/storage/emulated/0/Android_unprotected/opengl_version.txt",
        "w"
    );

    if (!file)
    {
        logger->Error("[Opengl_3.2] Cannot write version file");
        return;
    }

    fprintf(file, "Opengl_3.2 - Rendering report\n");
    fprintf(file, "Status: %s\n", status);
    fprintf(file, "Actual Rendering API: %s\n", version);

    fclose(file);
    logger->Info("[Opengl_3.2] Version report saved");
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

    bool supported = extensions &&
        strstr(extensions, "EGL_KHR_create_context");

    if (!supported)
    {
        SaveVersionFile(
            "EGL_KHR_create_context unavailable",
            "Waiting for actual GL version"
        );

        return EglCreateContext(display, config, shared, attributes);
    }

    EGLint requested[EGL32_MAX_ATTRS];
    int index = 0;

    if (attributes)
    {
        for (int i = 0;
             attributes[i] != EGL_NONE &&
             i < EGL32_MAX_ATTRS - 4;
             i += 2)
        {
            EGLint key = attributes[i];

            if (key == EGL_CONTEXT_CLIENT_VERSION ||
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
        SaveVersionFile(
            "ES 3.2 context request accepted",
            "Waiting for actual GL version"
        );

        logger->Info("[Opengl_3.2] ES 3.2 context created");
        return context;
    }

    SaveVersionFile(
        "ES 3.2 request failed; original context fallback",
        "Waiting for actual GL version"
    );

    logger->Error("[Opengl_3.2] ES 3.2 failed, using original context");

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
        const GLubyte* version = glGetString(GL_VERSION);

        if (version && strcmp(
            g_lastVersion, (const char*)version
        ) != 0)
        {
            snprintf(
                g_lastVersion,
                sizeof(g_lastVersion),
                "%s",
                (const char*)version
            );

            logger->Info(
                "[Opengl_3.2] Actual Rendering API: %s",
                g_lastVersion
            );

            SaveVersionFile("Context active", g_lastVersion);
        }
    }

    return result;
}

void InstallEGLCreateContextHook()
{
    void* handle = aml->GetLibHandle("libEGL.so");

    if (!handle)
    {
        logger->Error("[Opengl_3.2] libEGL.so not found");
        return;
    }

    HOOKSYM(EglCreateContext, handle, "eglCreateContext");
    HOOKSYM(EglMakeCurrent, handle, "eglMakeCurrent");

    logger->Info("[Opengl_3.2] EGL hooks installed");
}


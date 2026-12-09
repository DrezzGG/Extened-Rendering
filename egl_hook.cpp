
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

static void SaveVersionFile(const char* status, const char* version)
{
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

#define MAX_EGL_ATTRS 64

static bool g_es32ContextCreated = false;
static bool g_contextFallback = false;
static char g_lastVersion[128] = {0};

static void SaveRenderingLog(const char* version,
                             const char* renderer,
                             const char* vendor)
{
    char path[1024] = {0};

    const char* root = aml->GetAndroidDataRootPath();

    if (root && root[0])
    {
        snprintf(path, sizeof(path), "%s/Rendering.log", root);
    }
    else
    {
        root = aml->GetDataPath();

        if (root && root[0])
            snprintf(path, sizeof(path), "%s/Rendering.log", root);
    }

    if (!path[0])
    {
        logger->Error("[OpenGL3.2] Cannot determine log path");
        return;
    }

    FILE* file = fopen(path, "w");

    if (!file)
    {
        logger->Error("[OpenGL3.2] Cannot create Rendering.log");
        return;
    }

    void* gameLib = aml->GetLibHandle("libGTASA.so");
    void* eglLib = aml->GetLibHandle("libEGL.so");

    fprintf(file, "================================\n");
    fprintf(file, "OpenGL ES 3.2 Rendering Diagnostic\n");
    fprintf(file, "================================\n\n");

    fprintf(file, "libGTASA.so: %s\n",
            gameLib ? "FOUND" : "NOT FOUND");

    fprintf(file, "libEGL.so: %s\n",
            eglLib ? "FOUND" : "NOT FOUND");

    fprintf(file, "Requested API: OpenGL ES 3.2\n");
    fprintf(file, "EGL Context: %s\n",
            g_es32ContextCreated ? "CREATED" : "NOT CREATED");

    fprintf(file, "Fallback: %s\n",
            g_contextFallback ? "YES" : "NO");

    fprintf(file, "Actual GL Version: %s\n",
            version ? version : "UNKNOWN");

    fprintf(file, "GL Renderer: %s\n",
            renderer ? renderer : "UNKNOWN");

    fprintf(file, "GL Vendor: %s\n",
            vendor ? vendor : "UNKNOWN");

    if (version && strstr(version, "3.2"))
    {
        fprintf(file, "\nES 3.2 context: CONFIRMED\n");
    }
    else
    {
        fprintf(file, "\nES 3.2 context: NOT CONFIRMED\n");
    }

    fprintf(file, "\nNote: Context version does not prove that\n");
    fprintf(file, "all GTA SA rendering calls use ES 3.2.\n");

    fprintf(file, "\nDiagnostic: COMPLETED\n");
    fprintf(file, "================================\n");

    fclose(file);

    logger->Info("[OpenGL3.2] Rendering.log saved: %s", path);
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

),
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

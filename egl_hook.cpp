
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

static int g_overlay = 0;
static char g_versionText[128] = "RenderingApi : GL Unknown";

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
    );

    if (context != EGL_NO_CONTEXT)
    {
        logger->Info("[Opengl_3.2] ES 3.2 context created");
        return context;
    }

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

        if (version)
        {
            int major = 0;
            int minor = 0;

            if (sscanf(
                (const char*)version,
                "OpenGL ES %d.%d",
                &major,
                &minor
            ) == 2)
            {
                snprintf(
                    g_versionText,
                    sizeof(g_versionText),
                    "RenderingApi : GL %d.%d",
                    major,
                    minor
                );
            }
            else
            {
                snprintf(
                    g_versionText,
                    sizeof(g_versionText),
                    "RenderingApi : %s",
                    version
                );
            }

            logger->Info("[Opengl_3.2] Actual GL: %s", version);

            if (!g_overlay)
            {
                g_overlay = aml->AddOverlayText(
                    g_versionText, 0.03f, 0.04f
                );

                if (g_overlay)
                    aml->ShowOverlay(g_overlay);
            }
            else
            {
                aml->SetOverlayText(g_overlay, g_versionText);
            }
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

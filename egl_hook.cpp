
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <cstring>

#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif

#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif

#define EGL32_MAX_ATTRS 64

SDECL_HOOK(
    EGLContext,
    EglCreateContext,
    EGLDisplay display,
    EGLConfig config,
    EGLContext shared,
    const EGLint* attributes
)
{
    logger->Info(
        "[Opengl_3.2] Intercepted eglCreateContext"
    );

    const char* extensions =
        eglQueryString(display, EGL_EXTENSIONS);

    bool supported =
        extensions &&
        strstr(extensions, "EGL_KHR_create_context");

    if (!supported)
    {
        logger->Error(
            "[Opengl_3.2] EGL_KHR_create_context unavailable"
        );

        return EglCreateContext(
            display, config, shared, attributes
        );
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
            {
                continue;
            }

            requested[index++] = key;
            requested[index++] = attributes[i + 1];
        }
    }

    requested[index++] = EGL_CONTEXT_MAJOR_VERSION_KHR;
    requested[index++] = 3;

    requested[index++] = EGL_CONTEXT_MINOR_VERSION_KHR;
    requested[index++] = 2;

    requested[index] = EGL_NONE;

    logger->Info(
        "[Opengl_3.2] Requesting OpenGL ES 3.2"
    );

    EGLContext context = EglCreateContext(
        display,
        config,
        shared,
        requested
    );

    if (context != EGL_NO_CONTEXT)
    {
        logger->Info(
            "[Opengl_3.2] EGL_CONTEXT_3_2_CREATED"
        );

        return context;
    }

    EGLint error = eglGetError();

    logger->Error(
        "[Opengl_3.2] ES 3.2 request failed: 0x%04X",
        error
    );

    logger->Info(
        "[Opengl_3.2] Falling back to original game context"
    );

    return EglCreateContext(
        display,
        config,
        shared,
        attributes
    );
}

void InstallEGLCreateContextHook()
{
    logger->Info(
        "[Opengl_3.2] Installing eglCreateContext hook"
    );

    void* handle = aml->GetLibHandle("libEGL.so");

    if (!handle)
    {
        logger->Error(
            "[Opengl_3.2] libEGL.so not found"
        );
        return;
    }

    HOOKSYM(
        EglCreateContext,
        handle,
        "eglCreateContext"
    );

    logger->Info(
        "[Opengl_3.2] EGL hook installed"
    );
}

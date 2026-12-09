
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>

SDECL_HOOK(EGLContext, EglCreateContext,
    EGLDisplay display,
    EGLConfig config,
    EGLContext shared,
    const EGLint* attributes)
{
    int clientVersion = 1;
    bool versionFound = false;

    logger->Info("[RenderExt32] EGL_CREATE_CONTEXT_ENTER");

    if (attributes)
    {
        for (const EGLint* attr = attributes;
             attr[0] != EGL_NONE;
             attr += 2)
        {
            if (attr[0] == EGL_CONTEXT_CLIENT_VERSION)
            {
                clientVersion = attr[1];
                versionFound = true;
                break;
            }
        }
    }

    logger->Info(
        "[RenderExt32] EGL requested client version: %d (%s)",
        clientVersion,
        versionFound ? "explicit" : "default/not specified"
    );

    EGLContext result = EglCreateContext(
        display,
        config,
        shared,
        attributes
    );

    if (result != EGL_NO_CONTEXT)
    {
        logger->Info(
            "[RenderExt32] EGL_CONTEXT_RESULT=SUCCESS"
        );
    }
    else
    {
        EGLint errorCode = eglGetError();

        logger->Error(
            "[RenderExt32] EGL_CONTEXT_RESULT=FAILED, error=0x%04X",
            errorCode
        );
    }

    return result;
}

void InstallEGLCreateContextHook()
{
    logger->Info("[RenderExt32] Requesting eglCreateContext hook");

    void* handle = aml->GetLibHandle("libEGL.so");

    if (!handle)
    {
        logger->Error("[RenderExt32] libEGL.so handle not found");
        return;
    }

    HOOKSYM(
        EglCreateContext,
        handle,
        "eglCreateContext"
    );

    logger->Info("[RenderExt32] eglCreateContext hook request completed");
}
   );

    logger->Info("EGL diagnostic hook installation requested");
}

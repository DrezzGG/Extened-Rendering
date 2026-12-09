#include <mod/amlmod.h>
#include <mod/logger.h>

#include <EGL/egl.h>
#include <dlfcn.h>

typedef EGLContext (EGLAPIENTRYP EglCreateContextFn)(
    EGLDisplay,
    EGLConfig,
    EGLContext,
    const EGLint*
);

static EglCreateContextFn originalEglCreateContext = nullptr;
static void* eglHandle = nullptr;

static EGLContext EGLAPIENTRY HookEglCreateContext(
    EGLDisplay display,
    EGLConfig config,
    EGLContext shared,
    const EGLint* attributes
)
{
    int clientVersion = 1;

    if (attributes)

#include <mod/amlmod.h>
#include <mod/logger.h>

#include <EGL/egl.h>
#include <stdint.h>

static void* eglHandle = nullptr;

SDECL_HOOK(
    EGLContext,
    EglCreateContext,
    EGLDisplay display,
    EGLConfig config,
    EGLContext shared,
    const EGLint* attributes
)
{
    int clientVersion = 1;

    if (attributes)
    {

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

    if (attributes)
    {
        for (const EGLint* attr = attributes;
             attr[0] != EGL_NONE;
             attr += 2)
        {
            if (attr[0] == EGL_CONTEXT_CLIENT_VERSION)
            {
                clientVersion = attr[1];
                break;
            }
        }
    }

    logger->Info(
        "EGL requested OpenGL ES version: %d",
        clientVersion
    );

    EGLContext result = EglCreateContext(
        display,

#include <mod/amlmod.h>
#include <mod/logger.h>

#include <EGL/egl.h>

SDECL_HOOK(EGLContext, EglCreateContext,
    EGLDisplay display,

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

    if (attributes)
    {
        for (const EGLint* attr = attributes;
             attr[0] != EGL_NONE;
             attr += 2)
        {
            if (attr[0] == EGL_CONTEXT_CLIENT_VERSION)
            {
                clientVersion = attr[1];
                break;
            }
        }
    }

    logger->Info(
        "EGL requested OpenGL ES version: %d",
        clientVersion
    );

    EGLContext result = EglCreateContext(
        display,
        config,
        shared,
        attributes
    );

    logger->Info(
        "EGL context result: %s",
        result != EGL_NO_CONTEXT ? "SUCCESS" : "FAILED"
    );

    return result;
}

void InstallEGLCreateContextHook()
{
    void* handle = aml->GetLibHandle("libEGL.so");

    if (!handle)
    {
        logger->Error("libEGL.so handle not found");
        return;
    }

    HOOKSYM(
        EglCreateContext,
        handle,
        "eglCreateContext"
    );

    logger->Info("EGL diagnostic hook installation requested");
}

text result: %s",
        result != EGL_NO_CONTEXT ? "SUCCESS" : "FAILED"
    );

    return result;
}

void InstallEGLCreateContextHook()
{
    void* eglHandle = aml->GetLibHandle("libEGL.so");

    if (!eglHandle)
    {
        logger->Error("libEGL.so handle not found");
        return;
    }

    HOOKSYM(
        EglCreateContext,
        eglHandle,
        "eglCreateContext"
    );

    logger->Info("EGL diagnostic hook installation requested");
}

);
}

 installation failed");
        return;
    }

    logger->Info("Native EGL hook installed");
}

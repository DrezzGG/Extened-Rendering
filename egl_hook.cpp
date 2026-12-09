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

xtHook()
{
    eglHandle = aml->GetLibHandle("libEGL.so");

    if (!eglHandle)
    {
        logger->Error("libEGL.so handle not found");
        return;
    }

    uintptr_t symbol = aml->GetSym(
        eglHandle,
        "eglCreateContext"
    );

    if (!symbol)
    {
        logger->Error("eglCreateContext symbol not found");
        return;
    }

    if (!HOOK(EglCreateContext, symbol))
    {
        logger->Error("EGL hook installation failed");
        return;
    }

    logger->Info("Native EGL diagnostic hook installed");
}

 installation failed");
        return;
    }

    logger->Info("Native EGL hook installed");
}

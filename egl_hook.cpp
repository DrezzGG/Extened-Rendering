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
        "EGL context requested: OpenGL ES %d",
        clientVersion
    );

    EGLContext result = originalEglCreateContext(
        display,
        config,
        shared,
        attributes
    );

    logger->Info(
        "EGL context creation: %s",
        result != EGL_NO_CONTEXT ? "SUCCESS" : "FAILED"
    );

    return result;
}

void InstallEGLCreateContextHook()
{
    eglHandle = dlopen("libEGL.so", RTLD_NOW);

    if (!eglHandle)
    {
        logger->Error("Cannot load libEGL.so");
        return;
    }

    void* symbol = dlsym(
        eglHandle,
        "eglCreateContext"
    );

    if (!symbol)
    {
        logger->Error("eglCreateContext symbol not found");
        return;
    }

    bool installed = aml->Hook(
        symbol,
        reinterpret_cast<void*>(HookEglCreateContext),
        reinterpret_cast<void**>(&originalEglCreateContext)
    );

    if (!installed)
    {
        logger->Error("EGL hook installation failed");
        return;
    }

    logger->Info("Native EGL hook installed");
}

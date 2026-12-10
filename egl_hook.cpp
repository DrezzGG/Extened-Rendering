#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <cstring>
#include "renderer_config.h"
#include "fsr_engine.h"

// This hook never changes context attributes or the result returned by EGL.
// It only probes the already-current context after the game's own call succeeds.
static bool g_contextProbeDone = false;

SDECL_HOOK(EGLBoolean, EglMakeCurrent,
    EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context)
{
    EGLBoolean result = EglMakeCurrent(display, draw, read, context);

    if (result == EGL_TRUE && context != EGL_NO_CONTEXT && !g_contextProbeDone)
    {
        const char* version = (const char*)glGetString(GL_VERSION);
        const char* renderer = (const char*)glGetString(GL_RENDERER);
        const char* vendor = (const char*)glGetString(GL_VENDOR);

        if (version)
        {
            g_contextProbeDone = true;
            logger->Info("[GLES3.2] Current game GL context: %s | %s | %s",
                version, renderer ? renderer : "unknown", vendor ? vendor : "unknown");

            if (strstr(version, "OpenGL ES 3.2") != NULL)
            {
                bool ready = FSR_Initialize();
                logger->Info("[GLES3.2] FSR compute shader initialization: %s%s",
                    ready ? "SUCCESS" : "FAILED",
                    ready ? "" : FSR_GetLastError());
            }
            else
            {
                logger->Error("[GLES3.2] Refusing FSR initialization: runtime is not OpenGL ES 3.2");
            }

            WriteRendererDiagnostic("GL_CONTEXT_READY", version, renderer, vendor, true, false);
        }
    }

    return result;
}

void InstallEGLCreateContextHook()
{
    void* eglHandle = aml ? aml->GetLibHandle("libEGL.so") : NULL;
    if (!eglHandle)
    {
        logger->Error("[GLES3.2] libEGL.so unavailable; runtime GL probe not installed");
        return;
    }

    // Only hook eglMakeCurrent as a passive observer. eglCreateContext is untouched.
    HOOKSYM(EglMakeCurrent, eglHandle, "eglMakeCurrent");
    logger->Info("[GLES3.2] Passive eglMakeCurrent observer installed; no context forcing or fallback");
}

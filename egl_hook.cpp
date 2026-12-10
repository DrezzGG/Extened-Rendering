#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <cstring>
#include "renderer_config.h"
#include "fsr_engine.h"
#include "render_trace.h"

static bool g_contextProbeDone = false;
static bool g_renderTraceInstalled = false;
static unsigned int g_presentedFrames = 0;
static bool g_traceSnapshotWritten = false;

static void InstallGameGLTrace()
{
    if (g_renderTraceInstalled || !aml) return;
    void* glHandle = aml->GetLibHandle("libGLESv2.so");
    if (!glHandle)
    {
        logger->Error("[AML FSR] libGLESv2.so unavailable; render-target trace not installed");
        return;
    }
    InstallRenderTraceHooks(glHandle);
    void* gameHandle = aml->GetLibHandle("libGTASA.so");
    InstallRenderWareTraceHooks(gameHandle);
    g_renderTraceInstalled = true;
    logger->Info("[AML FSR] Passive GL texture/FBO trace hooks installed");
}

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
            logger->Info("[AML FSR] Current game GL context: %s | %s | %s",
                version, renderer ? renderer : "unknown", vendor ? vendor : "unknown");
            if (strstr(version, "OpenGL ES 3.2") != NULL)
            {
                bool ready = FSR_Initialize();
                logger->Info("[AML FSR] FSR compute shader initialization: %s%s",
                    ready ? "SUCCESS" : "FAILED", ready ? "" : FSR_GetLastError());
                InstallGameGLTrace();
            }
            else
                logger->Error("[AML FSR] Refusing FSR initialization: runtime is not OpenGL ES 3.2");
            WriteRendererDiagnostic("GL_CONTEXT_READY", version, renderer, vendor, true, false);
        }
    }
    return result;
}

SDECL_HOOK(EGLBoolean, EglSwapBuffers, EGLDisplay display, EGLSurface surface)
{
    EGLBoolean result = EglSwapBuffers(display, surface);
    if (result == EGL_TRUE && g_renderTraceInstalled && !g_traceSnapshotWritten)
    {
        ++g_presentedFrames;
        if (g_presentedFrames >= 300)
        {
            AppendRenderTraceDiagnostic();
            g_traceSnapshotWritten = true;
            logger->Info("[AML FSR] One-time render-target snapshot written after %u frames",
                g_presentedFrames);
        }
    }
    return result;
}

void InstallEGLCreateContextHook()
{
    void* eglHandle = aml ? aml->GetLibHandle("libEGL.so") : NULL;
    if (!eglHandle)
    {
        logger->Error("[AML FSR] libEGL.so unavailable; runtime GL probe not installed");
        return;
    }
    HOOKSYM(EglMakeCurrent, eglHandle, "eglMakeCurrent");
    HOOKSYM(EglSwapBuffers, eglHandle, "eglSwapBuffers");
    logger->Info("[AML FSR] Passive eglMakeCurrent/eglSwapBuffers observers installed");
}

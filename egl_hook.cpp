#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <cstring>
#include <cstdio>
#include <cerrno>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "renderer_config.h"
#include "fsr_engine.h"
#include "render_trace.h"

static void AppendRuntimeCapabilities(bool computeAttempted, bool computeReady, const char* computeError)
{
    char path[1200] = {};
    if (!GetRendererFilePath("AmlFsr-Diagnostic.log", path, sizeof(path))) { if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_PATH_ERROR: runtime capabilities"); return; }
    FILE* file = fopen(path, "a");
    if (!file) { if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_OPEN_ERROR: %s errno=%d", path, errno); return; }

    const char* shading = (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
    const char* extensions = (const char*)glGetString(GL_EXTENSIONS);
    GLint maxTexture = 0, maxImageUnits = 0, maxComputeTextureUnits = 0;
    GLint maxComputeInvocations = 0, maxComputeCount[3] = {}, maxComputeSize[3] = {};
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
    glGetIntegerv(GL_MAX_IMAGE_UNITS, &maxImageUnits);
    glGetIntegerv(GL_MAX_COMPUTE_TEXTURE_IMAGE_UNITS, &maxComputeTextureUnits);
    glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, &maxComputeInvocations);
    // Android exposes this GLES 3.1+ entry point through eglGetProcAddress
    // on some drivers; a direct symbol reference can fail ARM32 linking.
    typedef void (GL_APIENTRYP GetIntegeriVFn)(GLenum, GLuint, GLint*);
    GetIntegeriVFn getIntegeriV =
        (GetIntegeriVFn)eglGetProcAddress("glGetIntegeri_v");
    if (getIntegeriV)
    {
        getIntegeriV(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 0, &maxComputeCount[0]);
        getIntegeriV(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 1, &maxComputeCount[1]);
        getIntegeriV(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 2, &maxComputeCount[2]);
        getIntegeriV(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 0, &maxComputeSize[0]);
        getIntegeriV(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 1, &maxComputeSize[1]);
        getIntegeriV(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 2, &maxComputeSize[2]);
    }

    fprintf(file, "\n[OpenGL ES 3.2 Compute Capability]\n");
    fprintf(file, "GLSL version: %s\n", shading ? shading : "NOT AVAILABLE");
    fprintf(file, "FSR compute initialization attempted: %s\n", computeAttempted ? "YES" : "NO");
    fprintf(file, "FSR compute shader initialization: %s\n", computeReady ? "SUCCESS" : (computeAttempted ? "FAILED" : "NOT ATTEMPTED"));
    if (computeAttempted && !computeReady)
        fprintf(file, "FSR initialization error: %s\n", (computeError && computeError[0]) ? computeError : "no error string");
    fprintf(file, "GL_MAX_TEXTURE_SIZE: %d\nGL_MAX_IMAGE_UNITS: %d\n", maxTexture, maxImageUnits);
    fprintf(file, "GL_MAX_COMPUTE_TEXTURE_IMAGE_UNITS: %d\n", maxComputeTextureUnits);
    fprintf(file, "GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS: %d\n", maxComputeInvocations);
    fprintf(file, "GL_MAX_COMPUTE_WORK_GROUP_COUNT: %d, %d, %d\n",
        maxComputeCount[0], maxComputeCount[1], maxComputeCount[2]);
    fprintf(file, "GL_MAX_COMPUTE_WORK_GROUP_SIZE: %d, %d, %d\n",
        maxComputeSize[0], maxComputeSize[1], maxComputeSize[2]);
    fprintf(file, "GL_EXT_color_buffer_float: %s\n",
        (extensions && strstr(extensions, "GL_EXT_color_buffer_float")) ? "YES" : "NO");
    fprintf(file, "GL_EXT_color_buffer_half_float: %s\n",
        (extensions && strstr(extensions, "GL_EXT_color_buffer_half_float")) ? "YES" : "NO");
    bool flushOk = fflush(file) == 0; int closeResult = fclose(file);
    if (logger && (!flushOk || closeResult != 0)) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_WRITE_ERROR: capabilities flush=%s close=%d errno=%d", flushOk ? "OK" : "FAILED", closeResult, errno);
}

static bool g_contextProbeDone = false;
static EGLContext g_lastObservedContext = EGL_NO_CONTEXT;
static EGLContext g_pendingDestroyedContext = EGL_NO_CONTEXT;
static bool g_renderTraceInstalled = false;
static const unsigned int kRenderTraceCaptureFrames = 180;
static unsigned int g_presentedFrames = 0;
static bool g_traceSnapshotWritten = false;
static bool g_fsrSelfTestDone = false;
static bool g_fsrSelfTestPassed = false;
static char g_fsrSelfTestDetails[256] = "NOT RUN";

static EGLint g_presentSurfaceWidth = 0, g_presentSurfaceHeight = 0;
static GLint g_presentDrawFbo = -1, g_presentReadFbo = -1;
static GLint g_presentViewport[4] = {};
static GLint g_presentScissor[4] = {};
static GLint g_presentSampleBuffers = -1, g_presentSamples = -1;
static GLint g_presentRedBits = -1, g_presentGreenBits = -1;
static GLint g_presentBlueBits = -1, g_presentAlphaBits = -1;
static GLint g_presentDepthBits = -1, g_presentStencilBits = -1;
static GLenum g_presentGlError = GL_NO_ERROR;

static void CapturePresentationBoundary(EGLDisplay display, EGLSurface surface)
{
    // Read-only snapshot immediately before eglSwapBuffers. This does not bind,
    // allocate, clear, or modify any game framebuffer or texture.
    eglQuerySurface(display, surface, EGL_WIDTH, &g_presentSurfaceWidth);
    eglQuerySurface(display, surface, EGL_HEIGHT, &g_presentSurfaceHeight);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &g_presentDrawFbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &g_presentReadFbo);
    glGetIntegerv(GL_VIEWPORT, g_presentViewport);
    glGetIntegerv(GL_SCISSOR_BOX, g_presentScissor);
    glGetIntegerv(GL_SAMPLE_BUFFERS, &g_presentSampleBuffers);
    glGetIntegerv(GL_SAMPLES, &g_presentSamples);
    glGetIntegerv(GL_RED_BITS, &g_presentRedBits);
    glGetIntegerv(GL_GREEN_BITS, &g_presentGreenBits);
    glGetIntegerv(GL_BLUE_BITS, &g_presentBlueBits);
    glGetIntegerv(GL_ALPHA_BITS, &g_presentAlphaBits);
    glGetIntegerv(GL_DEPTH_BITS, &g_presentDepthBits);
    glGetIntegerv(GL_STENCIL_BITS, &g_presentStencilBits);
    g_presentGlError = glGetError();
}
 

static bool g_liveFrameProbeAttempted = false;
static bool g_liveFrameProbePassed = false;
static char g_liveFrameProbeDetails[512] = "NOT RUN";
static GLuint g_liveFrameTexture = 0;
static GLuint g_liveFrameFramebuffer = 0;
static EGLint g_liveFrameWidth = 0, g_liveFrameHeight = 0;
static EGLint g_liveLowWidth = 0, g_liveLowHeight = 0;
typedef void (GL_APIENTRYP PFN_DREZZ_EGL_BLIT_FRAMEBUFFER)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
static PFN_DREZZ_EGL_BLIT_FRAMEBUFFER g_liveBlitFramebuffer = NULL;

// One-shot presentation-boundary integration probe. It copies the completed
// back buffer into a private low-resolution RGBA8 target, runs EASU+RCAS,
// and presents the result. It never redirects or edits GTA's scene rendering.
static void SetLiveProbeFailure(const char* stage, GLenum glError, EGLint eglError)
{
    snprintf(g_liveFrameProbeDetails, sizeof(g_liveFrameProbeDetails),
        "%s | GL=0x%X EGL=0x%X", stage ? stage : "unknown", (unsigned int)glError, (unsigned int)eglError);
    logger->Error("[AML FSR] Live-frame probe: %s", g_liveFrameProbeDetails);
}

// One-shot presentation-boundary probe. It copies the completed back buffer
// into a private low-resolution RGBA8 target, runs EASU+RCAS, and presents it.
// It never redirects or edits GTA's scene rendering.
static bool RunLiveFrameProbe(EGLDisplay display, EGLSurface surface)
{
    EGLint width = 0, height = 0;
    while (glGetError() != GL_NO_ERROR) {}
    if (!eglQuerySurface(display, surface, EGL_WIDTH, &width))
    {
        SetLiveProbeFailure("eglQuerySurface(EGL_WIDTH) failed", glGetError(), eglGetError());
        return false;
    }
    if (!eglQuerySurface(display, surface, EGL_HEIGHT, &height))
    {
        SetLiveProbeFailure("eglQuerySurface(EGL_HEIGHT) failed", glGetError(), eglGetError());
        return false;
    }
    g_liveFrameWidth = width;
    g_liveFrameHeight = height;
    if (width <= 0 || height <= 0)
    {
        SetLiveProbeFailure("invalid EGL surface dimensions", glGetError(), eglGetError());
        return false;
    }

    GLint readFbo = -1, drawFbo = -1, viewport[4] = {};
    GLint samples = -1, sampleBuffers = -1, activeTexture = GL_TEXTURE0, textureBinding = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_SAMPLES, &samples);
    glGetIntegerv(GL_SAMPLE_BUFFERS, &sampleBuffers);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
    GLenum stateError = glGetError();
    if (stateError != GL_NO_ERROR)
    {
        SetLiveProbeFailure("presentation state query failed", stateError, eglGetError());
        return false;
    }

    if (readFbo != 0 || drawFbo != 0)
    {
        char msg[160]; snprintf(msg, sizeof(msg), "presentation source is not EGL back buffer (readFBO=%d drawFBO=%d)", readFbo, drawFbo);
        SetLiveProbeFailure(msg, GL_NO_ERROR, EGL_SUCCESS); return false;
    }
    if (samples != 0 || sampleBuffers != 0)
    {
        char msg[160]; snprintf(msg, sizeof(msg), "multisampled EGL back buffer unsupported by probe (samples=%d buffers=%d)", samples, sampleBuffers);
        SetLiveProbeFailure(msg, GL_NO_ERROR, EGL_SUCCESS); return false;
    }
    if (viewport[0] != 0 || viewport[1] != 0 || viewport[2] != width || viewport[3] != height)
    {
        char msg[192]; snprintf(msg, sizeof(msg), "viewport does not match EGL surface (vp=%d,%d %dx%d surface=%dx%d)",
            viewport[0], viewport[1], viewport[2], viewport[3], width, height);
        SetLiveProbeFailure(msg, GL_NO_ERROR, EGL_SUCCESS); return false;
    }

    const float scale = GetFSRScale();
    const int lowWidth = (int)(width * scale + 0.5f);
    const int lowHeight = (int)(height * scale + 0.5f);
    if (lowWidth <= 0 || lowHeight <= 0 || lowWidth >= width || lowHeight >= height)
    {
        SetLiveProbeFailure("invalid low-resolution dimensions from selected preset", GL_NO_ERROR, EGL_SUCCESS);
        return false;
    }

    if (!g_liveFrameTexture || !g_liveFrameFramebuffer ||
        g_liveFrameWidth != width || g_liveFrameHeight != height ||
        g_liveLowWidth != lowWidth || g_liveLowHeight != lowHeight)
    {
        if (g_liveFrameFramebuffer) glDeleteFramebuffers(1, &g_liveFrameFramebuffer);
        if (g_liveFrameTexture) glDeleteTextures(1, &g_liveFrameTexture);
        g_liveFrameTexture = 0;
        g_liveFrameFramebuffer = 0;

        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &textureBinding);
        glGenTextures(1, &g_liveFrameTexture);
        glBindTexture(GL_TEXTURE_2D, g_liveFrameTexture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, lowWidth, lowHeight, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glGenFramebuffers(1, &g_liveFrameFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, g_liveFrameFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, g_liveFrameTexture, 0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        const GLenum setupError = glGetError();
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, (GLuint)textureBinding);
        glActiveTexture((GLenum)activeTexture);

        if (!g_liveFrameTexture || !g_liveFrameFramebuffer ||
            status != GL_FRAMEBUFFER_COMPLETE || setupError != GL_NO_ERROR)
        {
            char msg[192]; snprintf(msg, sizeof(msg), "private RGBA8 source target setup failed (FBO=0x%X)",
                (unsigned int)status);
            SetLiveProbeFailure(msg, setupError, eglGetError());
            return false;
        }
        g_liveLowWidth = lowWidth;
        g_liveLowHeight = lowHeight;
    }

    if (!g_liveBlitFramebuffer)
        g_liveBlitFramebuffer = (PFN_DREZZ_EGL_BLIT_FRAMEBUFFER)eglGetProcAddress("glBlitFramebuffer");
    if (!g_liveBlitFramebuffer)
    {
        SetLiveProbeFailure("glBlitFramebuffer entry point unavailable", glGetError(), eglGetError());
        return false;
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_liveFrameFramebuffer);
    g_liveBlitFramebuffer(0, 0, width, height, 0, 0, lowWidth, lowHeight,
                          GL_COLOR_BUFFER_BIT, GL_LINEAR);
    GLenum captureError = glGetError();
    if (captureError != GL_NO_ERROR)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        SetLiveProbeFailure("back-buffer downsample blit failed", captureError, eglGetError());
        return false;
    }

    // The game may switch EGL contexts after the initial FSR self-test.
    // Rebind the FSR pipeline to the context that owns this live presentation
    // frame before using any FSR GL objects.
    const EGLContext frameContext = eglGetCurrentContext();
    if (frameContext == EGL_NO_CONTEXT)
    {
        SetLiveProbeFailure("no current EGL context at live-frame processing", glGetError(), eglGetError());
        return false;
    }
    if (!FSR_Initialize())
    {
        snprintf(g_liveFrameProbeDetails, sizeof(g_liveFrameProbeDetails),
            "FSR initialization for presentation context failed: %s", FSR_GetLastError());
        logger->Error("[AML FSR] Live-frame probe: %s", g_liveFrameProbeDetails);
        return false;
    }
    if (eglGetCurrentContext() != frameContext)
    {
        SetLiveProbeFailure("EGL context changed during FSR initialization", glGetError(), eglGetError());
        return false;
    }
    logger->Info("[AML FSR] Live-frame processing context confirmed: %p", (void*)frameContext);

    const bool processed = FSR_Process(g_liveFrameTexture, lowWidth, lowHeight,
                                       0, width, height);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    if (!processed)
    {
        snprintf(g_liveFrameProbeDetails, sizeof(g_liveFrameProbeDetails),
            "FSR_Process failed: %s", FSR_GetLastError());
        logger->Error("[AML FSR] Live-frame probe: %s", g_liveFrameProbeDetails);
        return false;
    }

    snprintf(g_liveFrameProbeDetails, sizeof(g_liveFrameProbeDetails),
        "PASSED: back buffer %dx%d -> private %dx%d -> EASU+RCAS -> back buffer",
        width, height, lowWidth, lowHeight);
    logger->Info("[AML FSR] Live-frame probe: %s", g_liveFrameProbeDetails);
    return true;
}
static void AppendPresentationBoundaryDiagnostic()
{
    char path[1200] = {};
    if (!GetRendererFilePath("AmlFsr-Diagnostic.log", path, sizeof(path))) { if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_PATH_ERROR: presentation boundary"); return; }
    FILE* file = fopen(path, "a");
    if (!file) { if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_OPEN_ERROR: %s errno=%d", path, errno); return; }
    fprintf(file, "\n[Presentation Boundary - before eglSwapBuffers]\n");
    fprintf(file, "EGL surface: %d x %d\n", g_presentSurfaceWidth, g_presentSurfaceHeight);
    fprintf(file, "GL draw FBO: %d | read FBO: %d\n", g_presentDrawFbo, g_presentReadFbo);
    fprintf(file, "Viewport: %d, %d, %d, %d\n", g_presentViewport[0], g_presentViewport[1], g_presentViewport[2], g_presentViewport[3]);
    fprintf(file, "Scissor: %d, %d, %d, %d\n", g_presentScissor[0], g_presentScissor[1], g_presentScissor[2], g_presentScissor[3]);
    fprintf(file, "Samples: buffers=%d samples=%d\n", g_presentSampleBuffers, g_presentSamples);
    fprintf(file, "Color bits RGBA: %d, %d, %d, %d | depth=%d stencil=%d\n",
        g_presentRedBits, g_presentGreenBits, g_presentBlueBits, g_presentAlphaBits,
        g_presentDepthBits, g_presentStencilBits);
    fprintf(file, "GL error after read-only probe: 0x%X\n", (unsigned int)g_presentGlError);
    bool flushOk = fflush(file) == 0; int closeResult = fclose(file);
    if (logger && (!flushOk || closeResult != 0)) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_WRITE_ERROR: presentation flush=%s close=%d errno=%d", flushOk ? "OK" : "FAILED", closeResult, errno);
}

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

SDECL_HOOK(EGLBoolean, EglDestroyContext,
    EGLDisplay display, EGLContext context)
{
    EGLBoolean result = EglDestroyContext(display, context);
    if (result == EGL_TRUE)
    {
        logger->Info("[AML FSR] eglDestroyContext succeeded for context=%p current=%p",
            (void*)context, (void*)eglGetCurrentContext());
        if (eglGetCurrentContext() == context)
        {
            // EGL defers destruction while a context remains current. Do not
            // discard its live pipeline until a successful make-current leaves it.
            g_pendingDestroyedContext = context;
        }
        else
        {
            FSR_AbandonContext(context);
            AbandonRenderTraceContext(context);
            if (context == g_lastObservedContext)
                g_lastObservedContext = EGL_NO_CONTEXT;
        }
    }
    return result;
}

SDECL_HOOK(EGLBoolean, EglMakeCurrent,
    EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context)
{
    EGLBoolean result = EglMakeCurrent(display, draw, read, context);
    char threadName[16]={};prctl(PR_GET_NAME,threadName,0,0,0);
    logger->Info("[AML FSR] EGL makeCurrent tid=%u thread=%s result=%s requestedContext=%p draw=%p read=%p currentContext=%p",(unsigned int)syscall(__NR_gettid),threadName,result==EGL_TRUE?"SUCCESS":"FAILED",(void*)context,(void*)draw,(void*)read,(void*)eglGetCurrentContext());
    if (result == EGL_TRUE && g_pendingDestroyedContext != EGL_NO_CONTEXT &&
        context != g_pendingDestroyedContext)
    {
        FSR_AbandonContext(g_pendingDestroyedContext);
        AbandonRenderTraceContext(g_pendingDestroyedContext);
        if (g_lastObservedContext == g_pendingDestroyedContext)
            g_lastObservedContext = EGL_NO_CONTEXT;
        g_pendingDestroyedContext = EGL_NO_CONTEXT;
    }
    if (result == EGL_TRUE && context != EGL_NO_CONTEXT && context != g_lastObservedContext)
    {
        logger->Info("[AML FSR] EGL current-context transition: previous=%p current=%p",
            (void*)g_lastObservedContext, (void*)context);
        // eglMakeCurrent can switch from a bootstrap/splash context to the
        // actual GTA render context. Reinitialize FSR for every newly-current
        // context; program/texture names are not portable between contexts.
        g_lastObservedContext = context;
        g_contextProbeDone = false;
        g_fsrSelfTestDone = false;
        g_fsrSelfTestPassed = false;
        snprintf(g_fsrSelfTestDetails, sizeof(g_fsrSelfTestDetails), "NOT RUN");
        // Keep the render-trace present counter and one-shot snapshot state
        // across EGL context switches. GTA may move between a bootstrap context
        // and its game context; resetting here can prevent the bounded
        // diagnostic snapshot from ever being reached.
        g_liveFrameProbeAttempted = false;
        g_liveFrameProbePassed = false;
        snprintf(g_liveFrameProbeDetails, sizeof(g_liveFrameProbeDetails), "NOT RUN");
        // These presentation-probe objects also belong to the previous GL
        // context. Abandon their names instead of deleting in the new context.
        g_liveFrameTexture = 0;
        g_liveFrameFramebuffer = 0;
        g_liveFrameWidth = g_liveFrameHeight = 0;
        g_liveLowWidth = g_liveLowHeight = 0;

        const char* version = (const char*)glGetString(GL_VERSION);
        const char* renderer = (const char*)glGetString(GL_RENDERER);
        const char* vendor = (const char*)glGetString(GL_VENDOR);
        if (version)
        {
            g_contextProbeDone = true;
            logger->Info("[AML FSR] Current game GL context: %s | %s | %s",
                version, renderer ? renderer : "unknown", vendor ? vendor : "unknown");
            bool computeAttempted = false;
            bool computeReady = false;
            const char* computeError = NULL;
            if (strstr(version, "OpenGL ES 3.2") != NULL)
            {
                computeAttempted = true;
                computeReady = FSR_Initialize();
                computeError = FSR_GetLastError();
                logger->Info("[AML FSR] FSR compute shader initialization: %s%s",
                    computeReady ? "SUCCESS" : "FAILED", computeReady ? "" : (computeError ? computeError : ""));
                if (computeReady && !g_fsrSelfTestDone)
                {
                    g_fsrSelfTestDone = true;
                    g_fsrSelfTestPassed = FSR_RunSelfTest();
                    computeError = FSR_GetLastError();
                    snprintf(g_fsrSelfTestDetails, sizeof(g_fsrSelfTestDetails), "%s",
                        computeError ? computeError : "no details");
                    logger->Info("[AML FSR] Standalone EASU/RCAS GPU self-test: %s%s",
                        g_fsrSelfTestPassed ? "PASSED" : "FAILED",
                        g_fsrSelfTestPassed ? "" : (computeError ? computeError : ""));
                }
                InstallGameGLTrace();
            }
            else
                logger->Error("[AML FSR] Refusing FSR initialization: runtime is not OpenGL ES 3.2");
            // WriteRendererDiagnostic opens AmlFsr.log with "w", so append
            // all runtime results only after the base diagnostic is created.
            WriteRendererDiagnostic("GL_CONTEXT_READY", version, renderer, vendor, true, false);
            AppendRuntimeCapabilities(computeAttempted, computeReady, computeError);
            if (computeAttempted)
            {
                char path[1200] = {};
                if (GetRendererFilePath("AmlFsr-Diagnostic.log", path, sizeof(path)))
                {
                    FILE* file = fopen(path, "a");
                    if (file)
                    {
                        fprintf(file, "\n[FSR GPU Self-Test]\n");
                        fprintf(file, "Attempted: %s\n", g_fsrSelfTestDone ? "YES" : "NO");
                        fprintf(file, "Result: %s\n", g_fsrSelfTestDone ?
                            (g_fsrSelfTestPassed ? "PASSED" : "FAILED") : "NOT RUN");
                        fprintf(file, "Details: %s\n", g_fsrSelfTestDetails);
                        bool flushOk = fflush(file) == 0; int closeResult = fclose(file);
                        if (logger && (!flushOk || closeResult != 0)) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_WRITE_ERROR: self-test flush=%s close=%d errno=%d", flushOk ? "OK" : "FAILED", closeResult, errno);
                    }
                    else if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_OPEN_ERROR: self-test %s errno=%d", path, errno);
                }
                else if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_PATH_ERROR: self-test results");
            }
        }
    }
    return result;
}

static void AppendRenderTraceProgressDiagnostic()
{
    char path[1200] = {};
    if (!GetRendererFilePath("AmlFsr-Diagnostic.log", path, sizeof(path))) return;
    FILE* file = fopen(path, "a");
    if (!file) return;
    fprintf(file, "\n[FSR Render Trace Progress]\n");
    fprintf(file, "Successful eglSwapBuffers captured: %u\n", g_presentedFrames);
    fprintf(file, "Render trace hooks installed: %s\n", g_renderTraceInstalled ? "YES" : "NO");
    fprintf(file, "Final snapshot written: %s\n", g_traceSnapshotWritten ? "YES" : "NO");
    bool flushOk = fflush(file) == 0;
    int closeResult = fclose(file);
    if (logger && (!flushOk || closeResult != 0))
        logger->Error("[AML FSR] Render trace progress write failed: flush=%s close=%d errno=%d",
            flushOk ? "OK" : "FAILED", closeResult, errno);
}

SDECL_HOOK(EGLBoolean, EglSwapBuffers, EGLDisplay display, EGLSurface surface)
{
    // If the game keeps its RenderWare scene target bound through presentation,
    // finish EASU+RCAS before the EGL surface is swapped.
    EndSceneResolutionRedirectAtFrameBoundary();
    const bool captureBoundary = g_renderTraceInstalled && !g_traceSnapshotWritten;
    // The final diagnostic needs the newest pre-swap state, not 180 identical
    // per-frame probes. Capture only on the frame expected to finish the window;
    // if eglSwapBuffers fails, the next attempt captures again.
    const bool capturePresentationSnapshot = captureBoundary &&
        (g_presentedFrames + 1 >= kRenderTraceCaptureFrames);
    if (capturePresentationSnapshot)
        CapturePresentationBoundary(display, surface);

    // Do not gate this diagnostic on the standalone self-test flag. That flag
    // is reset whenever EGL switches contexts, while the render-trace frame
    // counter intentionally survives those transitions. The live probe itself
    // validates its current GL programs and reports a precise failure safely.
    if (!g_liveFrameProbeAttempted &&
        g_presentedFrames >= (kRenderTraceCaptureFrames - 1))
    {
        g_liveFrameProbeAttempted = true;
        logger->Info("[AML FSR] Live-frame probe trigger reached: presents=%u selfTestDone=%s selfTestPassed=%s context=%p surface=%p",
            g_presentedFrames, g_fsrSelfTestDone ? "YES" : "NO",
            g_fsrSelfTestPassed ? "YES" : "NO",
            (void*)eglGetCurrentContext(), (void*)surface);
        g_liveFrameProbePassed = RunLiveFrameProbe(display, surface);
        char path[1200] = {};
        if (GetRendererFilePath("AmlFsr-Diagnostic.log", path, sizeof(path)))
        {
            FILE* file = fopen(path, "a");
            if (file)
            {
                fprintf(file, "\\n[Live GTA Frame FSR Probe]\\n");
                fprintf(file, "Attempted: YES\\n");
                fprintf(file, "Present count at trigger: %u\\n", g_presentedFrames);
                fprintf(file, "Self-test done: %s\\n", g_fsrSelfTestDone ? "YES" : "NO");
                fprintf(file, "Self-test passed: %s\\n", g_fsrSelfTestPassed ? "YES" : "NO");
                fprintf(file, "EGL context: %p\\n", (void*)eglGetCurrentContext());
                fprintf(file, "Result: %s\\n", g_liveFrameProbePassed ? "PASSED" : "FAILED");
                fprintf(file, "Source: %d x %d\\n", g_liveFrameWidth, g_liveFrameHeight);
                fprintf(file, "Low resolution: %d x %d\\n", g_liveLowWidth, g_liveLowHeight);
                fprintf(file, "Details: %s\\n", g_liveFrameProbeDetails);
                bool flushOk = fflush(file) == 0; int closeResult = fclose(file);
                if (logger && (!flushOk || closeResult != 0)) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_WRITE_ERROR: live probe flush=%s close=%d errno=%d", flushOk ? "OK" : "FAILED", closeResult, errno);
            }
            else if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_OPEN_ERROR: live probe %s errno=%d", path, errno);
        }
        else if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_PATH_ERROR: live probe results");
    }

    if(captureBoundary)RenderTraceOnSwapBegin(display,surface);
    EGLBoolean result = EglSwapBuffers(display, surface);
    if(captureBoundary)RenderTraceOnSwapEnd(result==EGL_TRUE);
    if (result == EGL_TRUE && captureBoundary)
    {
        ++g_presentedFrames;
        // Capture a shorter gameplay window, then disable expensive diagnostics.
        // 180 successful presents are enough to reveal persistent target-selection
        // behavior while reducing the time spent in per-draw instrumentation.
        if (g_presentedFrames == kRenderTraceCaptureFrames)
            AppendRenderTraceProgressDiagnostic();
        if (g_presentedFrames >= kRenderTraceCaptureFrames && !g_traceSnapshotWritten)
        {
            AppendRenderTraceDiagnostic();
            AppendPresentationBoundaryDiagnostic();
            DisableRenderTraceCapture();
            g_traceSnapshotWritten = true;
            logger->Info("[AML FSR] Gameplay-window render trace and pre-swap boundary snapshot written after %u successful presents",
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
    HOOKSYM(EglDestroyContext, eglHandle, "eglDestroyContext");
    HOOKSYM(EglSwapBuffers, eglHandle, "eglSwapBuffers");
    logger->Info("[AML FSR] Passive eglMakeCurrent/eglDestroyContext/eglSwapBuffers observers installed");
}

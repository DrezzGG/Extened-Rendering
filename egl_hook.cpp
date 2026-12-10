#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <cstring>
#include <cstdio>
#include "renderer_config.h"
#include "fsr_engine.h"
#include "render_trace.h"

static void AppendRuntimeCapabilities(bool computeAttempted, bool computeReady, const char* computeError)
{
    char path[1200] = {};
    if (!GetRendererFilePath("Rendering.log", path, sizeof(path))) return;
    FILE* file = fopen(path, "a");
    if (!file) return;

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
    fclose(file);
}

static bool g_contextProbeDone = false;
static bool g_renderTraceInstalled = false;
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
 
static void AppendPresentationBoundaryDiagnostic()
{
    char path[1200] = {};
    if (!GetRendererFilePath("Rendering.log", path, sizeof(path))) return;
    FILE* file = fopen(path, "a");
    if (!file) return;
    fprintf(file, "\\n[Presentation Boundary - before eglSwapBuffers]\\n");
    fprintf(file, "EGL surface: %d x %d\\n", g_presentSurfaceWidth, g_presentSurfaceHeight);
    fprintf(file, "GL draw FBO: %d | read FBO: %d\\n", g_presentDrawFbo, g_presentReadFbo);
    fprintf(file, "Viewport: %d, %d, %d, %d\\n", g_presentViewport[0], g_presentViewport[1], g_presentViewport[2], g_presentViewport[3]);
    fprintf(file, "Scissor: %d, %d, %d, %d\\n", g_presentScissor[0], g_presentScissor[1], g_presentScissor[2], g_presentScissor[3]);
    fprintf(file, "Samples: buffers=%d samples=%d\\n", g_presentSampleBuffers, g_presentSamples);
    fprintf(file, "Color bits RGBA: %d, %d, %d, %d | depth=%d stencil=%d\\n",
        g_presentRedBits, g_presentGreenBits, g_presentBlueBits, g_presentAlphaBits,
        g_presentDepthBits, g_presentStencilBits);
    fprintf(file, "GL error after read-only probe: 0x%X\\n", (unsigned int)g_presentGlError);
    fclose(file);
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
            // WriteRendererDiagnostic opens Rendering.log with "w", so append
            // all runtime results only after the base diagnostic is created.
            WriteRendererDiagnostic("GL_CONTEXT_READY", version, renderer, vendor, true, false);
            AppendRuntimeCapabilities(computeAttempted, computeReady, computeError);
            if (computeAttempted)
            {
                char path[1200] = {};
                if (GetRendererFilePath("Rendering.log", path, sizeof(path)))
                {
                    FILE* file = fopen(path, "a");
                    if (file)
                    {
                        fprintf(file, "\\n[FSR GPU Self-Test]\\n");
                        fprintf(file, "Attempted: %s\\n", g_fsrSelfTestDone ? "YES" : "NO");
                        fprintf(file, "Result: %s\\n", g_fsrSelfTestDone ?
                            (g_fsrSelfTestPassed ? "PASSED" : "FAILED") : "NOT RUN");
                        fprintf(file, "Details: %s\\n", g_fsrSelfTestDetails);
                        fclose(file);
                    }
                }
            }
        }
    }
    return result;
}

SDECL_HOOK(EGLBoolean, EglSwapBuffers, EGLDisplay display, EGLSurface surface)
{
    const bool captureBoundary = g_renderTraceInstalled && !g_traceSnapshotWritten;
    if (captureBoundary)
        CapturePresentationBoundary(display, surface);

    EGLBoolean result = EglSwapBuffers(display, surface);
    if (result == EGL_TRUE && captureBoundary)
    {
        ++g_presentedFrames;
        if (g_presentedFrames >= 300)
        {
            AppendRenderTraceDiagnostic();
            AppendPresentationBoundaryDiagnostic();
            g_traceSnapshotWritten = true;
            logger->Info("[AML FSR] Render trace and pre-swap boundary snapshot written after %u frames",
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

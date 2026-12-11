#include "fsr_engine.h"
#include "fsr_shaders_embedded.h"
#include "renderer_config.h"
#include <mod/logger.h>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <math.h>
#include <stdlib.h>
#include <EGL/egl.h>
#include <pthread.h>

#define A_CPU 1
#include "third_party/amd_fsr/ffx_a.h"
#include "third_party/amd_fsr/ffx_fsr1.h"

static void SetError(const char* message);

/*
 * Resolve GLES entry points dynamically. Android's GLESv2 link library does
 * not export every GLES 3.1/3.2 symbol for ARM32, even when the runtime
 * context supports those APIs.
 */
typedef void (GL_APIENTRYP PFN_DREZZ_TEXSTORAGE2D)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
typedef void (GL_APIENTRYP PFN_DREZZ_GETINTEGERI_V)(GLenum, GLuint, GLint*);
typedef void (GL_APIENTRYP PFN_DREZZ_BINDSAMPLER)(GLuint, GLuint);
typedef void (GL_APIENTRYP PFN_DREZZ_BINDBUFFERBASE)(GLenum, GLuint, GLuint);
typedef void (GL_APIENTRYP PFN_DREZZ_BINDIMAGETEXTURE)(GLuint, GLuint, GLint, GLboolean, GLint, GLenum, GLenum);
typedef void (GL_APIENTRYP PFN_DREZZ_DISPATCHCOMPUTE)(GLuint, GLuint, GLuint);
typedef void (GL_APIENTRYP PFN_DREZZ_MEMORYBARRIER)(GLbitfield);
typedef void (GL_APIENTRYP PFN_DREZZ_BLITFRAMEBUFFER)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);

static PFN_DREZZ_TEXSTORAGE2D p_glTexStorage2D = NULL;
static PFN_DREZZ_GETINTEGERI_V p_glGetIntegeri_v = NULL;
static PFN_DREZZ_BINDSAMPLER p_glBindSampler = NULL;
static PFN_DREZZ_BINDBUFFERBASE p_glBindBufferBase = NULL;
static PFN_DREZZ_BINDIMAGETEXTURE p_glBindImageTexture = NULL;
static PFN_DREZZ_DISPATCHCOMPUTE p_glDispatchCompute = NULL;
static PFN_DREZZ_MEMORYBARRIER p_glMemoryBarrier = NULL;
static PFN_DREZZ_BLITFRAMEBUFFER p_glBlitFramebuffer = NULL;

#define glTexStorage2D p_glTexStorage2D
#define glGetIntegeri_v p_glGetIntegeri_v
#define glBindSampler p_glBindSampler
#define glBindBufferBase p_glBindBufferBase
#define glBindImageTexture p_glBindImageTexture
#define glDispatchCompute p_glDispatchCompute
#define glMemoryBarrier p_glMemoryBarrier
#define glBlitFramebuffer p_glBlitFramebuffer

static bool LoadFsrGlesEntryPoints()
{
    if (p_glTexStorage2D && p_glGetIntegeri_v && p_glBindSampler &&
        p_glBindBufferBase && p_glBindImageTexture && p_glDispatchCompute &&
        p_glMemoryBarrier && p_glBlitFramebuffer) return true;

    p_glTexStorage2D = (PFN_DREZZ_TEXSTORAGE2D)eglGetProcAddress("glTexStorage2D");
    p_glGetIntegeri_v = (PFN_DREZZ_GETINTEGERI_V)eglGetProcAddress("glGetIntegeri_v");
    p_glBindSampler = (PFN_DREZZ_BINDSAMPLER)eglGetProcAddress("glBindSampler");
    p_glBindBufferBase = (PFN_DREZZ_BINDBUFFERBASE)eglGetProcAddress("glBindBufferBase");
    p_glBindImageTexture = (PFN_DREZZ_BINDIMAGETEXTURE)eglGetProcAddress("glBindImageTexture");
    p_glDispatchCompute = (PFN_DREZZ_DISPATCHCOMPUTE)eglGetProcAddress("glDispatchCompute");
    p_glMemoryBarrier = (PFN_DREZZ_MEMORYBARRIER)eglGetProcAddress("glMemoryBarrier");
    p_glBlitFramebuffer = (PFN_DREZZ_BLITFRAMEBUFFER)eglGetProcAddress("glBlitFramebuffer");

    if (!p_glTexStorage2D || !p_glGetIntegeri_v || !p_glBindSampler ||
        !p_glBindBufferBase || !p_glBindImageTexture || !p_glDispatchCompute ||
        !p_glMemoryBarrier || !p_glBlitFramebuffer)
    {
        SetError("Required GLES 3.2 entry point unavailable through eglGetProcAddress");
        return false;
    }
    return true;
}

struct FSRConstants
{
    uint32_t const0[4];
    uint32_t const1[4];
    uint32_t const2[4];
    uint32_t const3[4];
    uint32_t const0RCAS[4];
    struct { uint32_t width, height; } input;
    struct { uint32_t width, height; } output;
    uint32_t Sample[4];
};

static GLuint g_easuProgram = 0;
static GLuint g_rcasProgram = 0;
static GLuint g_constantsBuffer = 0;
static GLuint g_intermediateTexture = 0;
static GLuint g_outputTexture = 0;
static GLuint g_outputFramebuffer = 0;
static int g_outputWidth = 0;
static int g_outputHeight = 0;
static bool g_initialized = false;
static EGLContext g_initializedContext = EGL_NO_CONTEXT;
static char g_lastError[256] = "FSR compute pipeline not initialized";

static unsigned long CurrentFsrThreadTag()
{
    return (unsigned long)(uintptr_t)pthread_self();
}

static void SetError(const char* message)
{
    snprintf(g_lastError, sizeof(g_lastError), "%s", message ? message : "unknown error");
    logger->Error("[FSR] %s", g_lastError);
}

const char* FSR_GetLastError() { return g_lastError; }

static GLuint CompileComputeProgram(const char* source, const char* label)
{
    GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
    if (!shader) { SetError("glCreateShader(COMPUTE) failed"); return 0; }

    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE)
    {
        char log[2048] = {};
        GLsizei length = 0;
        glGetShaderInfoLog(shader, sizeof(log) - 1, &length, log);
        char message[2400] = {};
        snprintf(message, sizeof(message), "%s shader compile failed: %s", label, log);
        SetError(message);
        glDeleteShader(shader);
        return 0;
    }

    GLuint program = glCreateProgram();
    if (!program)
    {
        glDeleteShader(shader);
        SetError("glCreateProgram failed");
        return 0;
    }

    glAttachShader(program, shader);
    glLinkProgram(program);
    glDeleteShader(shader);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE)
    {
        char log[2048] = {};
        GLsizei length = 0;
        glGetProgramInfoLog(program, sizeof(log) - 1, &length, log);
        char message[2400] = {};
        snprintf(message, sizeof(message), "%s program link failed: %s", label, log);
        SetError(message);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

static GLuint CreateStorageTexture(int width, int height)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA16F, width, height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return texture;
}

static bool EnsureOutputTargets(int width, int height)
{
    if (g_outputWidth == width && g_outputHeight == height &&
        g_intermediateTexture && g_outputTexture && g_outputFramebuffer)
        return true;

    GLint oldActive = 0, oldTexture = 0, oldRead = 0, oldDraw = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldActive);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);

    if (g_intermediateTexture) glDeleteTextures(1, &g_intermediateTexture);
    if (g_outputTexture) glDeleteTextures(1, &g_outputTexture);
    if (g_outputFramebuffer) glDeleteFramebuffers(1, &g_outputFramebuffer);

    g_intermediateTexture = CreateStorageTexture(width, height);
    g_outputTexture = CreateStorageTexture(width, height);
    glGenFramebuffers(1, &g_outputFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, g_outputFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           g_outputTexture, 0);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)oldRead);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)oldDraw);
    glBindTexture(GL_TEXTURE_2D, (GLuint)oldTexture);
    glActiveTexture((GLenum)oldActive);

    if (!g_intermediateTexture || !g_outputTexture ||
        !g_outputFramebuffer || status != GL_FRAMEBUFFER_COMPLETE)
    {
        SetError("Could not create complete RGBA16F FSR output targets");
        return false;
    }

    g_outputWidth = width;
    g_outputHeight = height;
    logger->Info("[FSR] Allocated two %dx%d RGBA16F compute targets", width, height);
    return true;
}

bool FSR_Initialize()
{
    const EGLContext initContext = eglGetCurrentContext();
    if (initContext == EGL_NO_CONTEXT) { SetError("FSR_Initialize called without a current EGL context"); return false; }
    if (g_initialized && g_initializedContext == initContext) return true;
    if (g_initialized && g_initializedContext != initContext)
    {
        // GL object names belong to their creating context. Do not delete them
        // after switching contexts: the same numeric names may refer to
        // unrelated objects in the new context. Abandon the old names and
        // rebuild the pipeline in the context that will process the frame.
        logger->Info("[FSR] EGL context changed (%p -> %p); abandoning old context objects",
            (void*)g_initializedContext, (void*)initContext);
        g_easuProgram = g_rcasProgram = g_constantsBuffer = 0;
        g_intermediateTexture = g_outputTexture = g_outputFramebuffer = 0;
        g_outputWidth = g_outputHeight = 0;
        g_initialized = false;
        g_initializedContext = EGL_NO_CONTEXT;
    }
    if (!LoadFsrGlesEntryPoints()) return false;

    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3 || (major == 3 && minor < 2))
    {
        SetError("OpenGL ES 3.2 is required; compute pipeline was not initialized");
        return false;
    }

    g_easuProgram = CompileComputeProgram(kFsrEasuComputeShader, "EASU");
    if (!g_easuProgram) return false;

    g_rcasProgram = CompileComputeProgram(kFsrRcasComputeShader, "RCAS");
    if (!g_rcasProgram)
    {
        glDeleteProgram(g_easuProgram);
        g_easuProgram = 0;
        return false;
    }

    glGenBuffers(1, &g_constantsBuffer);
    if (!g_constantsBuffer)
    {
        SetError("Could not allocate FSR uniform buffer");
        FSR_Shutdown();
        return false;
    }

    g_initializedContext = initContext;
    g_initialized = true;
    logger->Info("[FSR] Program objects created in EGL context %p (EASU=%u RCAS=%u thread=0x%lx)",
        (void*)g_initializedContext, (unsigned int)g_easuProgram, (unsigned int)g_rcasProgram,
        CurrentFsrThreadTag());
    snprintf(g_lastError, sizeof(g_lastError), "Ready; awaiting the game's low-resolution scene texture");
    logger->Info("[FSR] EASU and RCAS compute programs compiled for OpenGL ES %d.%d", major, minor);
    return true;
}

// A small, deterministic GPU test. It never touches the game's render targets.
// Reports the exact stage and readback statistics instead of collapsing every
// failure into a generic FBO/GL error message.
bool FSR_RunSelfTest()
{
    // Programs and all other GL object names are owned by one EGL context.
    // A self-test must never reuse objects left behind by a previous context.
    const EGLContext testContext = eglGetCurrentContext();
    if (testContext == EGL_NO_CONTEXT) {
        SetError("FSR_RunSelfTest called without a current EGL context");
        return false;
    }
    if (!g_initialized || g_initializedContext != testContext) {
        if (!FSR_Initialize()) return false;
    }
    if (g_initializedContext != eglGetCurrentContext()) {
        SetError("EGL context changed before FSR GPU self-test");
        return false;
    }

    const int inW = 32, inH = 32, outW = 64, outH = 64;
    GLubyte pixels[inW * inH * 4];
    for (int y = 0; y < inH; ++y) {
        for (int x = 0; x < inW; ++x) {
            const int i = (y * inW + x) * 4;
            pixels[i + 0] = (GLubyte)(x * 255 / (inW - 1));
            pixels[i + 1] = (GLubyte)(y * 255 / (inH - 1));
            pixels[i + 2] = (GLubyte)(((x ^ y) & 4) ? 220 : 32);
            pixels[i + 3] = 255;
        }
    }

    GLint oldActive = 0, oldTexture0 = 0, oldRead = 0, oldDraw = 0;
    GLint oldPack = 4, oldPackBuffer = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldActive);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
    glGetIntegerv(GL_PACK_ALIGNMENT, &oldPack);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &oldPackBuffer);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture0);

    GLuint source = 0, destination = 0, framebuffer = 0;
    GLenum fboStatus = 0;
    GLenum setupError = GL_NO_ERROR, readError = GL_NO_ERROR;
    GLenum finalError = GL_NO_ERROR;
    bool processOk = false, readOk = false, finite = false;
    float minR = 1.0f, maxR = 0.0f, minG = 1.0f, maxG = 0.0f;
    float minA = 1.0f, maxA = 0.0f;
    const char* failStage = "texture/FBO setup";
    char processDetail[256] = {};

    glGenTextures(1, &source);
    glBindTexture(GL_TEXTURE_2D, source);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, inW, inH, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    glGenTextures(1, &destination);
    glBindTexture(GL_TEXTURE_2D, destination);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA16F, outW, outH);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, destination, 0);
    fboStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    setupError = glGetError();

    if (source && destination && framebuffer &&
        fboStatus == GL_FRAMEBUFFER_COMPLETE && setupError == GL_NO_ERROR)
    {
        failStage = "FSR_Process";
        while (glGetError() != GL_NO_ERROR) {}
        processOk = FSR_Process(source, inW, inH, framebuffer, outW, outH);
        snprintf(processDetail, sizeof(processDetail), "%s", FSR_GetLastError());

        if (processOk)
        {
            failStage = "glReadPixels";
            float* result = (float*)malloc(outW * outH * 4 * sizeof(float));
            if (result)
            {
                glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
                glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, outW, outH, GL_RGBA, GL_FLOAT, result);
                readError = glGetError();
                if (readError == GL_NO_ERROR)
                {
                    finite = true;
                    for (int i = 0; i < outW * outH; ++i) {
                        const float r = result[i * 4 + 0];
                        const float g = result[i * 4 + 1];
                        const float a = result[i * 4 + 3];
                        if (!(r == r) || !(g == g) || !(a == a) ||
                            r < -0.01f || r > 1.01f || g < -0.01f || g > 1.01f ||
                            a < 0.90f || a > 1.10f) finite = false;
                        if (r < minR) minR = r;
                        if (r > maxR) maxR = r;
                        if (g < minG) minG = g;
                        if (g > maxG) maxG = g;
                        if (a < minA) minA = a;
                        if (a > maxA) maxA = a;
                    }
                    readOk = true;
                }
                free(result);
            }
            else {
                failStage = "readback allocation";
            }
        }
    }
    else {
        failStage = "texture/FBO setup";
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)oldRead);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)oldDraw);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)oldPackBuffer);
    glPixelStorei(GL_PACK_ALIGNMENT, oldPack);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)oldTexture0);
    glActiveTexture((GLenum)oldActive);
    if (framebuffer) glDeleteFramebuffers(1, &framebuffer);
    if (source) glDeleteTextures(1, &source);
    if (destination) glDeleteTextures(1, &destination);
    finalError = glGetError();

    const bool passed = processOk && readOk && finite &&
                        (maxR - minR > 0.50f) && (maxG - minG > 0.50f) &&
                        finalError == GL_NO_ERROR;
    if (!passed)
    {
        char message[512] = {};
        snprintf(message, sizeof(message),
            "GPU self-test FAILED stage=%s FBO=0x%X setupGL=0x%X readGL=0x%X finalGL=0x%X process=%s finite=%s R=[%.3f,%.3f] G=[%.3f,%.3f] A=[%.3f,%.3f] detail=%s",
            failStage, (unsigned int)fboStatus, (unsigned int)setupError,
            (unsigned int)readError, (unsigned int)finalError,
            processOk ? "OK" : "FAIL", finite ? "YES" : "NO",
            minR, maxR, minG, maxG, minA, maxA,
            processDetail[0] ? processDetail : "n/a");
        SetError(message);
        return false;
    }

    logger->Info("[FSR] GPU self-test PASSED: synthetic %dx%d -> %dx%d through EASU + RCAS; R=[%.3f,%.3f] G=[%.3f,%.3f]",
                 inW, inH, outW, outH, minR, maxR, minG, maxG);
    snprintf(g_lastError, sizeof(g_lastError), "GPU self-test passed: EASU + RCAS executed and readback verified");
    return true;
}

void FSR_Shutdown()
{
    if (g_intermediateTexture) glDeleteTextures(1, &g_intermediateTexture);
    if (g_outputTexture) glDeleteTextures(1, &g_outputTexture);
    if (g_outputFramebuffer) glDeleteFramebuffers(1, &g_outputFramebuffer);
    if (g_constantsBuffer) glDeleteBuffers(1, &g_constantsBuffer);
    if (g_easuProgram) glDeleteProgram(g_easuProgram);
    if (g_rcasProgram) glDeleteProgram(g_rcasProgram);

    g_intermediateTexture = g_outputTexture = g_outputFramebuffer = 0;
    g_constantsBuffer = g_easuProgram = g_rcasProgram = 0;
    g_outputWidth = g_outputHeight = 0;
    g_initialized = false;
    g_initializedContext = EGL_NO_CONTEXT;
}

bool FSR_Process(GLuint sourceTexture, int sourceWidth, int sourceHeight,
                 GLuint destinationFramebuffer, int outputWidth, int outputHeight)
{
    const EGLContext processContext = eglGetCurrentContext();
    if (processContext == EGL_NO_CONTEXT) {
        SetError("FSR_Process called without a current EGL context");
        return false;
    }
    // Recover automatically if the caller is now running in a different
    // current context. FSR_Initialize abandons old context-local names safely.
    if (!g_initialized || g_initializedContext != processContext) {
        if (!FSR_Initialize()) return false;
    }
    if (processContext != g_initializedContext || processContext != eglGetCurrentContext()) {
        char contextMessage[192] = {};
        snprintf(contextMessage, sizeof(contextMessage),
            "EGL context mismatch before FSR_Process (initialized=%p current=%p)",
            (void*)g_initializedContext, (void*)processContext);
        SetError(contextMessage);
        return false;
    }
    if (!sourceTexture || sourceWidth <= 0 || sourceHeight <= 0 ||
        outputWidth <= sourceWidth || outputHeight <= sourceHeight)
    {
        SetError("Invalid FSR source or output dimensions; output must be larger than input");
        return false;
    }

    GLint maxTextureSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    if (maxTextureSize <= 0 || sourceWidth > maxTextureSize ||
        sourceHeight > maxTextureSize || outputWidth > maxTextureSize ||
        outputHeight > maxTextureSize)
    {
        SetError("FSR dimensions exceed GL_MAX_TEXTURE_SIZE");
        return false;
    }

    if (sourceTexture == g_intermediateTexture || sourceTexture == g_outputTexture)
    {
        SetError("FSR source texture aliases an internal pipeline texture");
        return false;
    }
    if (destinationFramebuffer == g_outputFramebuffer)
    {
        SetError("Destination framebuffer aliases the FSR output framebuffer");
        return false;
    }
    if (!EnsureOutputTargets(outputWidth, outputHeight)) return false;

    FSRConstants constants = {};
    constants.input.width = (uint32_t)sourceWidth;
    constants.input.height = (uint32_t)sourceHeight;
    constants.output.width = (uint32_t)outputWidth;
    constants.output.height = (uint32_t)outputHeight;
    FsrEasuCon(constants.const0, constants.const1, constants.const2, constants.const3,
               (float)sourceWidth, (float)sourceHeight,
               (float)sourceWidth, (float)sourceHeight,
               (float)outputWidth, (float)outputHeight);
    memcpy(constants.const0RCAS, constants.const0, sizeof(constants.const0));
    FsrRcasCon(constants.const0RCAS, GetFSRSharpness());

    GLint oldRead = 0, oldDraw = 0, oldProgram = 0, oldActive = 0;
    GLint oldTexture = 0, oldGenericUbo = 0, oldIndexedUbo = 0;
    GLint oldMinFilter = GL_LINEAR, oldMagFilter = GL_LINEAR;
    GLint oldWrapS = GL_CLAMP_TO_EDGE, oldWrapT = GL_CLAMP_TO_EDGE;
    GLint oldViewport[4] = {}, oldScissorBox[4] = {};
    GLint oldImageName = 0, oldImageLevel = 0, oldImageLayered = 0, oldImageLayer = 0;
    GLint oldImageAccess = 0, oldImageFormat = 0;
    GLint oldSamplerUnit1 = 0;
    GLboolean scissorEnabled = glIsEnabled(GL_SCISSOR_TEST);

    GLenum firstPipelineError = GL_NO_ERROR;
    char firstPipelineStage[80] = {};
    auto CheckPipelineStage = [&](const char* stage) {
        GLenum e = glGetError();
        if (e != GL_NO_ERROR && firstPipelineError == GL_NO_ERROR) {
            firstPipelineError = e;
            snprintf(firstPipelineStage, sizeof(firstPipelineStage), "%s", stage);
        }
        while (glGetError() != GL_NO_ERROR) {}
    };

    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
    glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldActive);
    glGetIntegerv(GL_VIEWPORT, oldViewport);
    glGetIntegerv(GL_SCISSOR_BOX, oldScissorBox);
    glGetIntegerv(GL_UNIFORM_BUFFER_BINDING, &oldGenericUbo);
    glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, 0, &oldIndexedUbo);
    CheckPipelineStage("query GL_UNIFORM_BUFFER_BINDING");
    glGetIntegeri_v(GL_IMAGE_BINDING_NAME, 2, &oldImageName);
    CheckPipelineStage("query GL_IMAGE_BINDING_NAME");
    glGetIntegeri_v(GL_IMAGE_BINDING_LEVEL, 2, &oldImageLevel);
    CheckPipelineStage("query GL_IMAGE_BINDING_LEVEL");
    glGetIntegeri_v(GL_IMAGE_BINDING_LAYERED, 2, &oldImageLayered);
    CheckPipelineStage("query GL_IMAGE_BINDING_LAYERED");
    glGetIntegeri_v(GL_IMAGE_BINDING_LAYER, 2, &oldImageLayer);
    CheckPipelineStage("query GL_IMAGE_BINDING_LAYER");
    glGetIntegeri_v(GL_IMAGE_BINDING_ACCESS, 2, &oldImageAccess);
    CheckPipelineStage("query GL_IMAGE_BINDING_ACCESS");
    glGetIntegeri_v(GL_IMAGE_BINDING_FORMAT, 2, &oldImageFormat);
    CheckPipelineStage("query GL_IMAGE_BINDING_FORMAT");
    // In OpenGL ES, query the sampler bound to the active texture unit
    // with glGetIntegerv. The indexed glGetIntegeri_v form is rejected by
    // some GLES drivers (including PowerVR) with GL_INVALID_ENUM.
    glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_SAMPLER_BINDING, &oldSamplerUnit1);
    CheckPipelineStage("query GL_SAMPLER_BINDING on active texture unit 1");
    // The host game may have a sampler object bound to unit 1. Sampler objects
    // override texture parameters, so detach it while FSR samples its inputs.
    glBindSampler(1, 0);
    CheckPipelineStage("detach sampler unit 1");
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
    glBindTexture(GL_TEXTURE_2D, sourceTexture);
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &oldMinFilter);
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, &oldMagFilter);
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &oldWrapS);
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &oldWrapT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    CheckPipelineStage("source texture parameters");

    glBindBuffer(GL_UNIFORM_BUFFER, g_constantsBuffer);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(constants), &constants, GL_STREAM_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, g_constantsBuffer);
    CheckPipelineStage("uniform buffer setup");

    const GLuint groupsX = (GLuint)((outputWidth + 15) / 16);
    const GLuint groupsY = (GLuint)((outputHeight + 15) / 16);

    // Pass 1: AMD EASU edge-adaptive spatial upsampling.
    // Verify the program object immediately before binding it. This separates
    // an invalid/deleted program from an error left by earlier host GL work.
    bool programValidityFailed = false;
    char programValidityDetail[320] = {};
    GLint easuLinked = GL_FALSE;
    const EGLContext validityContext = eglGetCurrentContext();
    const GLboolean easuIsProgram = glIsProgram(g_easuProgram);
    const GLenum isProgramError = glGetError();
    if (easuIsProgram && isProgramError == GL_NO_ERROR) {
        glGetProgramiv(g_easuProgram, GL_LINK_STATUS, &easuLinked);
    }
    const GLenum linkQueryError = glGetError();
    GLenum beforeUseError = glGetError();
    if (beforeUseError != GL_NO_ERROR) {
        GLenum extra = GL_NO_ERROR;
        while ((extra = glGetError()) != GL_NO_ERROR) {}
        char message[224] = {};
        snprintf(message, sizeof(message),
            "Pre-existing GL error before EASU bind: 0x%X (program=%u thread=0x%lx)",
            (unsigned int)beforeUseError, (unsigned int)g_easuProgram,
            CurrentFsrThreadTag());
        SetError(message);
        firstPipelineError = beforeUseError;
        snprintf(firstPipelineStage, sizeof(firstPipelineStage), "pre-EASU program check");
    }
    if (isProgramError != GL_NO_ERROR || linkQueryError != GL_NO_ERROR)
        CheckPipelineStage("EASU validity query");
    if (!easuIsProgram || easuLinked != GL_TRUE ||
        isProgramError != GL_NO_ERROR || linkQueryError != GL_NO_ERROR) {
        programValidityFailed = true;
        snprintf(programValidityDetail, sizeof(programValidityDetail),
            "EASU program invalid: id=%u isProgram=%s linked=%s isProgramGL=0x%X linkQueryGL=0x%X ownerContext=%p currentContext=%p thread=0x%lx",
            (unsigned int)g_easuProgram, easuIsProgram ? "YES" : "NO",
            easuLinked == GL_TRUE ? "YES" : "NO", (unsigned int)isProgramError,
            (unsigned int)linkQueryError, (void*)g_initializedContext,
            (void*)validityContext, CurrentFsrThreadTag());
        SetError(programValidityDetail);
    }

    if (!programValidityFailed) {
        glUseProgram(g_easuProgram);
        GLint boundEasuProgram = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &boundEasuProgram);
        GLenum useProgramError = glGetError();
        if (useProgramError != GL_NO_ERROR && firstPipelineError == GL_NO_ERROR) {
            firstPipelineError = useProgramError;
            snprintf(firstPipelineStage, sizeof(firstPipelineStage), "EASU glUseProgram");
        }
        if ((GLuint)boundEasuProgram != g_easuProgram && firstPipelineError == GL_NO_ERROR) {
            firstPipelineError = GL_INVALID_OPERATION;
            snprintf(firstPipelineStage, sizeof(firstPipelineStage), "EASU program bind verification");
        }
        if (useProgramError != GL_NO_ERROR || (GLuint)boundEasuProgram != g_easuProgram) {
            char message[224] = {};
            snprintf(message, sizeof(message),
                "EASU bind check failed: id=%u isProgram=%s linked=%s current=%d GL=0x%X thread=0x%lx",
                (unsigned int)g_easuProgram, easuIsProgram ? "YES" : "NO",
                easuLinked == GL_TRUE ? "YES" : "NO", boundEasuProgram,
                (unsigned int)useProgramError, CurrentFsrThreadTag());
            SetError(message);
        }
        glBindTexture(GL_TEXTURE_2D, sourceTexture);
        CheckPipelineStage("EASU bind source texture");
        glBindImageTexture(2, g_intermediateTexture, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        CheckPipelineStage("EASU bind output image");
        glDispatchCompute(groupsX, groupsY, 1);
        CheckPipelineStage("EASU glDispatchCompute");
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
        CheckPipelineStage("EASU glMemoryBarrier");
    }

    // Validate RCAS in the same current context before binding it.
    if (!programValidityFailed) {
        GLint rcasLinked = GL_FALSE;
        const GLboolean rcasIsProgram = glIsProgram(g_rcasProgram);
        const GLenum rcasIsProgramError = glGetError();
        if (rcasIsProgram && rcasIsProgramError == GL_NO_ERROR)
            glGetProgramiv(g_rcasProgram, GL_LINK_STATUS, &rcasLinked);
        const GLenum rcasLinkQueryError = glGetError();
        if (!rcasIsProgram || rcasLinked != GL_TRUE ||
            rcasIsProgramError != GL_NO_ERROR || rcasLinkQueryError != GL_NO_ERROR) {
            programValidityFailed = true;
            snprintf(programValidityDetail, sizeof(programValidityDetail),
                "RCAS program invalid: id=%u isProgram=%s linked=%s isProgramGL=0x%X linkQueryGL=0x%X ownerContext=%p currentContext=%p thread=0x%lx",
                (unsigned int)g_rcasProgram, rcasIsProgram ? "YES" : "NO",
                rcasLinked == GL_TRUE ? "YES" : "NO",
                (unsigned int)rcasIsProgramError, (unsigned int)rcasLinkQueryError,
                (void*)g_initializedContext, (void*)eglGetCurrentContext(),
                CurrentFsrThreadTag());
            SetError(programValidityDetail);
        }
    }

    // Pass 2: AMD RCAS contrast-adaptive sharpening, writing to a distinct target.
    if (!programValidityFailed) {
        glUseProgram(g_rcasProgram);
        glBindTexture(GL_TEXTURE_2D, g_intermediateTexture);
        glBindImageTexture(2, g_outputTexture, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        glDispatchCompute(groupsX, groupsY, 1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT |
                        GL_TEXTURE_FETCH_BARRIER_BIT);
        CheckPipelineStage("RCAS dispatch and barrier");
    }

    // Present the upscaled result into the caller-selected framebuffer.
    if (!programValidityFailed) {
        glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, g_outputFramebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, destinationFramebuffer);
        glBlitFramebuffer(0, 0, outputWidth, outputHeight,
                          0, 0, outputWidth, outputHeight,
                          GL_COLOR_BUFFER_BIT, GL_LINEAR);
        CheckPipelineStage("final framebuffer blit");
    }

    // Restore the GL state touched by the two compute passes and final blit.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)oldRead);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)oldDraw);
    glBindImageTexture(2, (GLuint)oldImageName, oldImageLevel,
                       oldImageLayered ? GL_TRUE : GL_FALSE, oldImageLayer,
                       oldImageAccess ? (GLenum)oldImageAccess : GL_READ_ONLY,
                       oldImageFormat ? (GLenum)oldImageFormat : GL_RGBA16F);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, (GLuint)oldIndexedUbo);
    glBindBuffer(GL_UNIFORM_BUFFER, (GLuint)oldGenericUbo);
    glBindTexture(GL_TEXTURE_2D, sourceTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, oldMinFilter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, oldMagFilter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, oldWrapS);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, oldWrapT);
    glBindTexture(GL_TEXTURE_2D, (GLuint)oldTexture);
    glBindSampler(1, (GLuint)oldSamplerUnit1);
    glActiveTexture((GLenum)oldActive);
    glUseProgram((GLuint)oldProgram);
    glViewport(oldViewport[0], oldViewport[1], oldViewport[2], oldViewport[3]);
    glScissor(oldScissorBox[0], oldScissorBox[1], oldScissorBox[2], oldScissorBox[3]);
    if (scissorEnabled) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    CheckPipelineStage("GL state restoration");

    GLenum error = firstPipelineError;
    if (error != GL_NO_ERROR)
    {
        char message[192] = {};
        snprintf(message, sizeof(message),
            "OpenGL error at %s: 0x%X (EASU id=%u ownerContext=%p currentContext=%p thread=0x%lx)",
            firstPipelineStage[0] ? firstPipelineStage : "pipeline",
            (unsigned int)error, (unsigned int)g_easuProgram,
            (void*)g_initializedContext, (void*)eglGetCurrentContext(),
            CurrentFsrThreadTag());
        SetError(message);
        return false;
    }
    if (programValidityFailed) {
        SetError(programValidityDetail);
        return false;
    }

    snprintf(g_lastError, sizeof(g_lastError), "EASU + RCAS completed: %dx%d -> %dx%d",
             sourceWidth, sourceHeight, outputWidth, outputHeight);
    return true;
}

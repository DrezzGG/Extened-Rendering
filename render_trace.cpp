#include <mod/amlmod.h>
#include <mod/logger.h>
#include <GLES3/gl3.h>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <stdint.h>
#include <dlfcn.h>
#include <EGL/egl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <time.h>
#include <sys/prctl.h>
#include "renderer_config.h"
#include "fsr_engine.h"

// Experimental E2 integration build: enable guarded RenderWare scene redirection.
// Redirect only a validated matching scene target; all failed checks retain the native framebuffer.
static const bool kEnableSceneRedirectForDiagnosticBuild = true;

#ifndef AML_FSR_BUILD_ID
#define AML_FSR_BUILD_ID "UNKNOWN_BUILD"
#endif

// Some GLES3 headers omit texture-level query tokens used by the trace.
#ifndef GL_TEXTURE_WIDTH
#define GL_TEXTURE_WIDTH 0x1000
#endif
#ifndef GL_TEXTURE_HEIGHT
#define GL_TEXTURE_HEIGHT 0x1001
#endif
#ifndef GL_TEXTURE_INTERNAL_FORMAT
#define GL_TEXTURE_INTERNAL_FORMAT 0x1003
#endif

// Bounded diagnostic-only state. No GL resources are created or modified.
struct TextureInfo {
    GLuint id; GLsizei width, height; GLenum format;
    unsigned int sampleBindings, sampledUnitMask;
    GLuint firstUseFbo, lastUseFbo, firstUseProgram, lastUseProgram;
    GLint firstUseViewport[4], lastUseViewport[4];
    uintptr_t firstUseCamera, lastUseCamera, firstUseRwTarget, lastUseRwTarget;
    uintptr_t firstUseCaller, lastUseCaller;
    uintptr_t firstAllocationCaller, lastAllocationCaller;
    uintptr_t allocationModuleOffset;
    char allocationModule[64];
    unsigned int firstUseUnit, lastUseUnit;
    bool hasDrawUse, used;
};
struct AttachmentInfo { GLuint fbo; GLenum attachment; GLuint object; GLenum objectType; bool used; };
struct RenderbufferInfo { GLuint id; GLsizei width, height; GLenum format; bool used; };
struct FramebufferInfo {
    GLuint id;
    uintptr_t generationCaller, generationOffset, lastBindCaller;
    char generationModule[64];
    unsigned int bindCalls;
    bool used;
};

static TextureInfo* FindTexture(GLuint id, bool create);
static FramebufferInfo* FindFramebuffer(GLuint id, bool create);

static TextureInfo g_textures[1024] = {};
static AttachmentInfo g_attachments[128] = {};
static RenderbufferInfo g_renderbuffers[64] = {};
static FramebufferInfo g_framebuffers[128] = {};
static unsigned int g_framebufferGenCalls = 0;
static unsigned int g_texImageCalls = 0, g_texStorageCalls = 0;
static unsigned int g_fboTextureAttachCalls = 0, g_fboRenderbufferAttachCalls = 0;
static unsigned int g_renderbufferStorageCalls = 0, g_blitCalls = 0;
static GLint g_lastBlitSrc[4] = {}, g_lastBlitDst[4] = {};
static GLbitfield g_lastBlitMask = 0;
static GLuint g_lastTexture = 0, g_lastFbo = 0, g_lastRenderbuffer = 0;
static unsigned int g_callsFromGTASA = 0, g_callsFromOther = 0, g_callsUnknown = 0;
static char g_lastCaller[256] = "unknown";

struct DrawTargetInfo {
    GLuint fbo;
    GLint viewport[4];
    GLuint program;
    uintptr_t rwTarget;
    uintptr_t camera;
    unsigned int draws;
    GLenum lastMode;
    GLsizei lastCount;
    uintptr_t firstCaller;
    GLuint sampledTextures[8];
    GLuint lastSampledTextures[8];
    bool used;
};
static DrawTargetInfo g_drawTargets[512] = {};
static unsigned int g_drawTargetOverflow = 0;
static unsigned int g_textureMetadataQueries = 0, g_textureMetadataRecovered = 0, g_textureMetadataMisses = 0;
static unsigned int g_framebufferBindCalls = 0;
static unsigned int g_viewportCalls = 0, g_activeTextureCalls = 0, g_bindTextureCalls = 0;
struct RenderCallsiteInfo {
    uintptr_t caller;
    uintptr_t moduleOffset;
    char module[96];
    GLenum eventType;
    GLenum target;
    GLuint framebuffer;
    GLint viewport[4];
    unsigned int calls;
    bool used;
};
static RenderCallsiteInfo g_renderCallsites[96];
static unsigned int g_clearCalls = 0, g_scissorCalls = 0, g_deleteTextureCalls = 0;
static GLbitfield g_lastClearMask = 0;
static GLint g_lastScissor[4] = {};
static GLenum g_activeTextureUnit = GL_TEXTURE0;
static GLuint g_boundTexture2D[8] = {};

static unsigned int g_drawArraysCalls = 0, g_drawElementsCalls = 0;

// Read-only snapshots around high-level scene callbacks. These records establish
// whether each callback runs with a current EGL context and on which thread;
// they do not alter GL state or redirect the game's render targets.
struct SceneBoundarySnapshot {
    unsigned int threadId;
    uintptr_t context;
    uintptr_t surface;
    GLint drawFbo;
    GLint viewport[4];
    bool hasContext;
};
struct SceneBoundaryEvent {
    unsigned int ready;
    unsigned int kind; // 1=RenderScene, 2=NewTileRendererCB
    int flag;
    uintptr_t camera;
    int tileX, tileY;
    SceneBoundarySnapshot entry, exit;
};
static const unsigned int kSceneBoundaryCapacity = 64;
static SceneBoundaryEvent g_sceneBoundaryEvents[kSceneBoundaryCapacity] = {};
static volatile unsigned int g_sceneBoundaryReserved = 0;
static volatile unsigned int g_sceneBoundaryOverflow = 0;
// Persist symbol-resolution and inline-hook results so a zero-event trace can
// distinguish an inactive callback from a failed hook installation.
static uintptr_t g_renderSceneSymbolAddress = 0;
static uintptr_t g_tileRendererSymbolAddress = 0;
static bool g_renderSceneHookAttempted = false;
static bool g_renderSceneHookInstalled = false;
static bool g_tileRendererHookAttempted = false;
static bool g_tileRendererHookInstalled = false;

static void CaptureSceneBoundarySnapshot(SceneBoundarySnapshot* snapshot)
{
    if (!snapshot) return;
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->threadId = (unsigned int)syscall(__NR_gettid);
    EGLContext context = eglGetCurrentContext();
    EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
    snapshot->context = (uintptr_t)context;
    snapshot->surface = (uintptr_t)surface;
    snapshot->hasContext = context != EGL_NO_CONTEXT;
    if (snapshot->hasContext) {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &snapshot->drawFbo);
        glGetIntegerv(GL_VIEWPORT, snapshot->viewport);
    }
}

static void SaveSceneBoundaryEvent(const SceneBoundaryEvent& event)
{
    const unsigned int index = __sync_fetch_and_add(&g_sceneBoundaryReserved, 1);
    if (index >= kSceneBoundaryCapacity) {
        __sync_fetch_and_add(&g_sceneBoundaryOverflow, 1);
        return;
    }
    SceneBoundaryEvent& slot = g_sceneBoundaryEvents[index];
    slot.kind = event.kind;
    slot.flag = event.flag;
    slot.camera = event.camera;
    slot.tileX = event.tileX;
    slot.tileY = event.tileY;
    slot.entry = event.entry;
    slot.exit = event.exit;
    __atomic_store_n(&slot.ready, 1u, __ATOMIC_RELEASE);
}

// Keep hooks installed for ABI safety, but stop expensive per-draw analysis once the one-shot trace is saved.
static bool g_captureRenderDiagnostics = true;

// Runtime scene-resolution redirection. The target is scoped to RenderScene(bool)
// and is deliberately disabled for unsupported surfaces/contexts. A native
// framebuffer remains the fallback whenever allocation or processing fails.
struct SceneRedirectFrame {
    bool active;
    EGLContext context;
    EGLSurface surface;
    int width, height, lowWidth, lowHeight;
    GLint drawFbo, readFbo;
    GLint viewport[4], scissor[4];
    GLboolean scissorEnabled;
};
static thread_local SceneRedirectFrame g_sceneFrame = {};
static thread_local bool g_sceneRedirectActive = false;
static thread_local bool g_sceneRedirectTargetBound = false;
static thread_local bool g_sceneInternalGl = false;
static GLuint g_sceneTargetFbo = 0;
static GLuint g_sceneTargetTexture = 0;
static GLuint g_sceneTargetDepthStencil = 0;
static EGLContext g_sceneTargetContext = EGL_NO_CONTEXT;
static uintptr_t g_sceneCandidateRwTarget = 0;
static GLuint g_sceneCandidateFbo = 0;
static EGLContext g_sceneCandidateContext = EGL_NO_CONTEXT;
static int g_sceneTargetWidth = 0, g_sceneTargetHeight = 0;
static int g_sceneTargetLowWidth = 0, g_sceneTargetLowHeight = 0;
static bool g_sceneRedirectLogged = false;
static bool g_sceneTargetFailureLogged = false;
static bool g_sceneDepthBlitLogged = false;
// The previous bind-time gate never reached BeginSceneResolutionRedirect on-device.
// Record the exact viewport-target matching stages and also retry at the first
// full-size viewport, after RenderWare has established its real draw target.
static volatile unsigned int g_sceneViewportChecks = 0;
static volatile unsigned int g_sceneViewportKnownTarget = 0;
static volatile unsigned int g_sceneViewportSizeMatches = 0;
static volatile unsigned int g_sceneViewportAttachmentMatches = 0;
static volatile unsigned int g_sceneViewportBeginAttempts = 0;
static volatile unsigned int g_sceneViewportBeginSuccess = 0;
static volatile unsigned int g_sceneViewportNoTarget = 0;
static volatile unsigned int g_sceneViewportSizeMismatch = 0;
static volatile unsigned int g_sceneViewportAttachmentMismatch = 0;
static volatile unsigned int g_sceneViewportLiveQuerySuccess = 0;
static volatile unsigned int g_sceneViewportLiveQueryFailure = 0;
static volatile unsigned int g_sceneViewportDefaultFramebuffer = 0;
static volatile unsigned int g_sceneViewportNoContext = 0;
// Bind-time counters cover the actual RenderWare candidate path. The viewport
// fallback often runs after the game has returned to the EGL default FBO.
static volatile unsigned int g_sceneBindCandidateChecks = 0;
static volatile unsigned int g_sceneBindCandidateMatches = 0;
static volatile unsigned int g_sceneBindCandidateRejects = 0;
static GLenum g_sceneViewportLastColorType = GL_NONE, g_sceneViewportLastDepthType = GL_NONE;
static GLuint g_sceneViewportLastColorObject = 0, g_sceneViewportLastDepthObject = 0;
static GLsizei g_sceneViewportLastColorWidth = 0, g_sceneViewportLastColorHeight = 0;
static GLsizei g_sceneViewportLastDepthWidth = 0, g_sceneViewportLastDepthHeight = 0;
static GLenum g_sceneViewportLastColorFormat = GL_NONE, g_sceneViewportLastDepthFormat = GL_NONE;
static uintptr_t g_sceneViewportLastRwTarget = 0;
static GLuint g_sceneViewportLastFbo = 0;
static EGLContext g_sceneViewportLastContext = EGL_NO_CONTEXT;
static GLint g_sceneViewportLastRect[4] = {};
typedef void (GL_APIENTRYP PFN_DREZZ_SCENE_BLITFRAMEBUFFER)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
static PFN_DREZZ_SCENE_BLITFRAMEBUFFER g_sceneBlitFramebuffer = NULL;

// Runtime counters distinguish an installed hook from a redirect that actually
// activates and completes. They are read by the one-shot AmlFsr.log snapshot.
enum SceneRedirectRejectReason {
    kSceneRejectNone = 0,
    kSceneRejectDrawFalse,
    kSceneRejectFsrDisabled,
    kSceneRejectAlreadyActive,
    kSceneRejectNoContext,
    kSceneRejectNoSurface,
    kSceneRejectSurfaceQuery,
    kSceneRejectFramebufferState,
    kSceneRejectInvalidScale,
    kSceneRejectFsrInitialize,
    kSceneRejectTargetAllocation,
    kSceneRejectCount
};
static volatile unsigned int g_sceneRedirectAttempts = 0;
// Device trace identified GTA's repeated default-backbuffer bind at this exact
// libGTASA callsite. It is a guarded fallback when RenderWare target metadata
// is absent; every attempt still passes the normal EGL/viewport/FBO checks.
static volatile unsigned int g_defaultBackbufferBindChecks = 0;
static volatile unsigned int g_defaultBackbufferBindMatches = 0;
static volatile unsigned int g_defaultBackbufferBeginAttempts = 0;
static volatile unsigned int g_defaultBackbufferBeginSuccess = 0;
static volatile unsigned int g_defaultBackbufferBeginRejected = 0;
static uintptr_t g_defaultBackbufferLastCallsiteOffset = 0;
static GLint g_defaultBackbufferLastViewport[4] = {};
static EGLint g_defaultBackbufferLastSurfaceWidth = 0;
static EGLint g_defaultBackbufferLastSurfaceHeight = 0;
static volatile unsigned int g_sceneRedirectRejects[kSceneRejectCount] = {};
static volatile unsigned int g_sceneRedirectActivated = 0;
static volatile unsigned int g_sceneRedirectFsrCompleted = 0;
static volatile unsigned int g_sceneRedirectFsrFailed = 0;
static volatile unsigned int g_sceneRedirectLinearFallback = 0;
static volatile int g_sceneRedirectLastReason = kSceneRejectNone;
static volatile GLint g_sceneRedirectLastDrawFbo = -1;
static volatile GLint g_sceneRedirectLastReadFbo = -1;
static volatile GLint g_sceneRedirectLastViewport[4] = {};
static volatile int g_sceneRedirectLastSurfaceWidth = 0;
static volatile int g_sceneRedirectLastSurfaceHeight = 0;
static volatile int g_sceneRedirectLastLowWidth = 0;
static volatile int g_sceneRedirectLastLowHeight = 0;

static void RecordSceneRedirectRejection(unsigned int reason,
    GLint drawFbo = -1, GLint readFbo = -1, const GLint* viewport = NULL,
    int width = 0, int height = 0, int lowWidth = 0, int lowHeight = 0)
{
    if (reason > kSceneRejectNone && reason < kSceneRejectCount)
        __sync_fetch_and_add(&g_sceneRedirectRejects[reason], 1u);
    __atomic_store_n(&g_sceneRedirectLastReason, (int)reason, __ATOMIC_RELAXED);
    __atomic_store_n(&g_sceneRedirectLastDrawFbo, drawFbo, __ATOMIC_RELAXED);
    __atomic_store_n(&g_sceneRedirectLastReadFbo, readFbo, __ATOMIC_RELAXED);
    if (viewport) {
        for (unsigned int i = 0; i < 4; ++i)
            __atomic_store_n(&g_sceneRedirectLastViewport[i], viewport[i], __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_sceneRedirectLastSurfaceWidth, width, __ATOMIC_RELAXED);
    __atomic_store_n(&g_sceneRedirectLastSurfaceHeight, height, __ATOMIC_RELAXED);
    __atomic_store_n(&g_sceneRedirectLastLowWidth, lowWidth, __ATOMIC_RELAXED);
    __atomic_store_n(&g_sceneRedirectLastLowHeight, lowHeight, __ATOMIC_RELAXED);
}

static const char* SceneRedirectRejectName(int reason)
{
    switch (reason) {
        case kSceneRejectNone: return "NO_REJECTION_LAST_SUCCESS";
        case kSceneRejectDrawFalse: return "DRAW_FALSE";
        case kSceneRejectFsrDisabled: return "FSR_DISABLED";
        case kSceneRejectAlreadyActive: return "ALREADY_ACTIVE";
        case kSceneRejectNoContext: return "NO_EGL_CONTEXT";
        case kSceneRejectNoSurface: return "NO_EGL_SURFACE";
        case kSceneRejectSurfaceQuery: return "SURFACE_QUERY_FAILED";
        case kSceneRejectFramebufferState: return "UNSUPPORTED_FRAMEBUFFER_OR_VIEWPORT";
        case kSceneRejectInvalidScale: return "INVALID_RENDER_SCALE";
        case kSceneRejectFsrInitialize: return "FSR_INITIALIZE_FAILED";
        case kSceneRejectTargetAllocation: return "SCENE_TARGET_ALLOCATION_FAILED";
        default: return "UNKNOWN";
    }
}

static bool EnsureSceneRedirectTarget(EGLContext context, int width, int height,
    int lowWidth, int lowHeight)
{
    if (g_sceneTargetContext != context) {
        // GL names are context-local. Never delete old names after switching
        // to a different EGL context because they may alias unrelated objects.
        g_sceneTargetFbo = g_sceneTargetTexture = g_sceneTargetDepthStencil = 0;
        g_sceneTargetWidth = g_sceneTargetHeight = 0;
        g_sceneTargetLowWidth = g_sceneTargetLowHeight = 0;
        g_sceneTargetContext = context;
    }
    if (g_sceneTargetFbo && g_sceneTargetTexture && g_sceneTargetDepthStencil &&
        g_sceneTargetWidth == width && g_sceneTargetHeight == height &&
        g_sceneTargetLowWidth == lowWidth && g_sceneTargetLowHeight == lowHeight)
        return true;

    GLint oldActive = GL_TEXTURE0, oldTexture = 0, oldRenderbuffer = 0;
    GLint oldRead = 0, oldDraw = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldActive);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &oldRenderbuffer);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);

    if (g_sceneTargetFbo) glDeleteFramebuffers(1, &g_sceneTargetFbo);
    if (g_sceneTargetTexture) glDeleteTextures(1, &g_sceneTargetTexture);
    if (g_sceneTargetDepthStencil) glDeleteRenderbuffers(1, &g_sceneTargetDepthStencil);
    g_sceneTargetFbo = g_sceneTargetTexture = g_sceneTargetDepthStencil = 0;

    glGenTextures(1, &g_sceneTargetTexture);
    glBindTexture(GL_TEXTURE_2D, g_sceneTargetTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, lowWidth, lowHeight, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    glGenRenderbuffers(1, &g_sceneTargetDepthStencil);
    glBindRenderbuffer(GL_RENDERBUFFER, g_sceneTargetDepthStencil);
    // Match the game's observed GL_DEPTH_COMPONENT24 attachment so depth
    // can be copied back to the original RenderWare target after upscaling.
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, lowWidth, lowHeight);

    glGenFramebuffers(1, &g_sceneTargetFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_sceneTargetFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, g_sceneTargetTexture, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, g_sceneTargetDepthStencil);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)oldRead);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)oldDraw);
    glBindRenderbuffer(GL_RENDERBUFFER, (GLuint)oldRenderbuffer);
    glBindTexture(GL_TEXTURE_2D, (GLuint)oldTexture);
    glActiveTexture((GLenum)oldActive);

    if (!g_sceneTargetFbo || !g_sceneTargetTexture ||
        !g_sceneTargetDepthStencil || status != GL_FRAMEBUFFER_COMPLETE) {
        if (g_sceneTargetFbo) glDeleteFramebuffers(1, &g_sceneTargetFbo);
        if (g_sceneTargetTexture) glDeleteTextures(1, &g_sceneTargetTexture);
        if (g_sceneTargetDepthStencil) glDeleteRenderbuffers(1, &g_sceneTargetDepthStencil);
        g_sceneTargetFbo = g_sceneTargetTexture = g_sceneTargetDepthStencil = 0;
        if (!g_sceneTargetFailureLogged) {
            logger->Error("[AML FSR] Scene target unavailable: FBO status=0x%X; native rendering retained",
                (unsigned int)status);
            g_sceneTargetFailureLogged = true;
        }
        return false;
    }

    g_sceneTargetWidth = width;
    g_sceneTargetHeight = height;
    g_sceneTargetLowWidth = lowWidth;
    g_sceneTargetLowHeight = lowHeight;
    logger->Info("[AML FSR] Scene target ready: %dx%d -> %dx%d (RGBA8 + DEPTH_COMPONENT24)",
        width, height, lowWidth, lowHeight);
    return true;
}

static bool BeginSceneResolutionRedirectForRenderTarget(GLenum bindTarget,
    GLuint destinationFramebuffer, int width, int height)
{
    if (!kEnableSceneRedirectForDiagnosticBuild) return false;
    __sync_fetch_and_add(&g_sceneRedirectAttempts, 1u);
    if (bindTarget != GL_FRAMEBUFFER && bindTarget != GL_DRAW_FRAMEBUFFER) {
        RecordSceneRedirectRejection(kSceneRejectFramebufferState);
        return false;
    }
    if (!IsFSREnabled()) { RecordSceneRedirectRejection(kSceneRejectFsrDisabled); return false; }
    if (g_sceneRedirectActive) { RecordSceneRedirectRejection(kSceneRejectAlreadyActive); return false; }

    const EGLContext context = eglGetCurrentContext();
    if (context == EGL_NO_CONTEXT) {
        RecordSceneRedirectRejection(kSceneRejectNoContext);
        return false;
    }
    const EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
    if (surface == EGL_NO_SURFACE) {
        RecordSceneRedirectRejection(kSceneRejectNoSurface);
        return false;
    }

    EGLint surfaceWidth = 0, surfaceHeight = 0;
    EGLDisplay display = eglGetCurrentDisplay();
    if (display == EGL_NO_DISPLAY ||
        !eglQuerySurface(display, surface, EGL_WIDTH, &surfaceWidth) ||
        !eglQuerySurface(display, surface, EGL_HEIGHT, &surfaceHeight) ||
        surfaceWidth <= 0 || surfaceHeight <= 0) {
        RecordSceneRedirectRejection(kSceneRejectSurfaceQuery,
            -1, -1, NULL, surfaceWidth, surfaceHeight, width, height);
        return false;
    }

    GLint drawFbo = -1, readFbo = -1, viewport[4] = {};
    GLint samples = -1, sampleBuffers = -1;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_SAMPLES, &samples);
    glGetIntegerv(GL_SAMPLE_BUFFERS, &sampleBuffers);

    if ((GLuint)drawFbo != destinationFramebuffer ||
        samples != 0 || sampleBuffers != 0 ||
        viewport[0] != 0 || viewport[1] != 0 ||
        viewport[2] != width || viewport[3] != height ||
        glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        RecordSceneRedirectRejection(kSceneRejectFramebufferState,
            drawFbo, readFbo, viewport, width, height);
        return false;
    }

    const float scale = GetFSRScale();
    const int lowWidth = (int)(width * scale + 0.5f);
    const int lowHeight = (int)(height * scale + 0.5f);
    if (lowWidth <= 0 || lowHeight <= 0 ||
        lowWidth >= width || lowHeight >= height) {
        RecordSceneRedirectRejection(kSceneRejectInvalidScale,
            drawFbo, readFbo, viewport, width, height, lowWidth, lowHeight);
        return false;
    }

    // FSR setup binds its own private objects. Suppress scene-target discovery
    // while those internal FBO binds occur inside RQRenderTarget::Select.
    g_sceneInternalGl = true;
    const bool fsrReady = FSR_Initialize();
    const bool targetReady = fsrReady &&
        EnsureSceneRedirectTarget(context, width, height, lowWidth, lowHeight);
    g_sceneInternalGl = false;
    if (!fsrReady) {
        RecordSceneRedirectRejection(kSceneRejectFsrInitialize,
            drawFbo, readFbo, viewport, width, height, lowWidth, lowHeight);
        return false;
    }
    if (!targetReady) {
        RecordSceneRedirectRejection(kSceneRejectTargetAllocation,
            drawFbo, readFbo, viewport, width, height, lowWidth, lowHeight);
        return false;
    }

    SceneRedirectFrame& frame = g_sceneFrame;
    memset(&frame, 0, sizeof(frame));
    frame.context = context;
    frame.surface = surface;
    frame.width = width;
    frame.height = height;
    frame.lowWidth = lowWidth;
    frame.lowHeight = lowHeight;
    frame.drawFbo = drawFbo;
    frame.readFbo = readFbo;
    memcpy(frame.viewport, viewport, sizeof(viewport));
    glGetIntegerv(GL_SCISSOR_BOX, frame.scissor);
    frame.scissorEnabled = glIsEnabled(GL_SCISSOR_TEST);
    frame.active = true;

    g_sceneRedirectActive = true;
    g_sceneRedirectTargetBound = true;
    g_sceneInternalGl = true;
    glBindFramebuffer(bindTarget, g_sceneTargetFbo);
    glViewport(0, 0, lowWidth, lowHeight);
    if (frame.scissorEnabled) {
        GLint sx = (GLint)(frame.scissor[0] * scale + 0.5f);
        GLint sy = (GLint)(frame.scissor[1] * scale + 0.5f);
        GLsizei sw = (GLsizei)(frame.scissor[2] * scale + 0.5f);
        GLsizei sh = (GLsizei)(frame.scissor[3] * scale + 0.5f);
        glScissor(sx, sy, sw, sh);
    }
    g_sceneInternalGl = false;

    __sync_fetch_and_add(&g_sceneRedirectActivated, 1u);
    RecordSceneRedirectRejection(kSceneRejectNone,
        drawFbo, readFbo, viewport, width, height, lowWidth, lowHeight);
    if (!g_sceneRedirectLogged) {
        logger->Info("[AML FSR] RenderWare scene target redirected: %dx%d -> %dx%d (destination FBO=%u)",
            width, height, lowWidth, lowHeight, destinationFramebuffer);
        g_sceneRedirectLogged = true;
    }
    return true;
}

static void EndSceneResolutionRedirect()
{
    SceneRedirectFrame& frame = g_sceneFrame;
    if (!frame.active) return;

    // Disable game-call remapping before FSR touches the presentation FBO.
    g_sceneRedirectActive = false;
    g_sceneRedirectTargetBound = false;
    g_sceneInternalGl = true;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_sceneTargetFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)frame.drawFbo);
    glDisable(GL_SCISSOR_TEST);

    // The game target has a 24-bit depth renderbuffer. Copy the low-resolution
    // depth result back with nearest filtering so later passes do not sample
    // stale full-resolution depth. Color is still reconstructed by EASU+RCAS.
    if (!g_sceneBlitFramebuffer)
        g_sceneBlitFramebuffer = (PFN_DREZZ_SCENE_BLITFRAMEBUFFER)eglGetProcAddress("glBlitFramebuffer");
    bool depthCopied = false;
    if (g_sceneBlitFramebuffer) {
        g_sceneBlitFramebuffer(0, 0, frame.lowWidth, frame.lowHeight,
            0, 0, frame.width, frame.height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        const GLenum depthBlitError = glGetError();
        depthCopied = depthBlitError == GL_NO_ERROR;
        if (!depthCopied) {
            logger->Error("[AML FSR] Scene depth upscale blit failed: GL=0x%X; color FSR will continue",
                (unsigned int)depthBlitError);
            while (glGetError() != GL_NO_ERROR) {}
        }
    } else {
        logger->Error("[AML FSR] glBlitFramebuffer unavailable; scene depth remains native target data");
    }

    const bool fsrPresented = FSR_Process(g_sceneTargetTexture,
        frame.lowWidth, frame.lowHeight, (GLuint)frame.drawFbo,
        frame.width, frame.height);
    if (depthCopied && !g_sceneDepthBlitLogged) {
        logger->Info("[AML FSR] Scene depth returned to native target with GL_NEAREST");
        g_sceneDepthBlitLogged = true;
    }

    if (fsrPresented) {
        __sync_fetch_and_add(&g_sceneRedirectFsrCompleted, 1u);
    } else {
        __sync_fetch_and_add(&g_sceneRedirectFsrFailed, 1u);
        // Preserve a visible frame if EASU/RCAS fails after scene rendering.
        glBindFramebuffer(GL_READ_FRAMEBUFFER, g_sceneTargetFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)frame.drawFbo);
        if (!g_sceneBlitFramebuffer)
            g_sceneBlitFramebuffer = (PFN_DREZZ_SCENE_BLITFRAMEBUFFER)eglGetProcAddress("glBlitFramebuffer");
        if (g_sceneBlitFramebuffer) {
            g_sceneBlitFramebuffer(0, 0, frame.lowWidth, frame.lowHeight,
                                   0, 0, frame.width, frame.height,
                                   GL_COLOR_BUFFER_BIT, GL_LINEAR);
            __sync_fetch_and_add(&g_sceneRedirectLinearFallback, 1u);
        }
        logger->Error("[AML FSR] Scene upscaling failed; linear framebuffer fallback %s: %s",
            g_sceneBlitFramebuffer ? "attempted" : "unavailable", FSR_GetLastError());
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)frame.readFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)frame.drawFbo);
    glViewport(frame.viewport[0], frame.viewport[1],
               frame.viewport[2], frame.viewport[3]);
    glScissor(frame.scissor[0], frame.scissor[1],
              frame.scissor[2], frame.scissor[3]);
    if (frame.scissorEnabled) glEnable(GL_SCISSOR_TEST);
    else glDisable(GL_SCISSOR_TEST);
    g_sceneInternalGl = false;
    frame.active = false;
}

void AbandonRenderTraceContext(EGLContext context)
{
    if (context == EGL_NO_CONTEXT) return;

    // Context-owned GL names cannot be deleted safely after the EGL context
    // has been destroyed. Drop the names and force fresh allocation if EGL
    // later reuses the same pointer value for another context.
    if (g_sceneTargetContext == context) {
        g_sceneTargetFbo = 0;
        g_sceneTargetTexture = 0;
        g_sceneTargetDepthStencil = 0;
        g_sceneTargetWidth = g_sceneTargetHeight = 0;
        g_sceneTargetLowWidth = g_sceneTargetLowHeight = 0;
        g_sceneTargetContext = EGL_NO_CONTEXT;
    }
    if (g_sceneCandidateContext == context) {
        g_sceneCandidateContext = EGL_NO_CONTEXT;
        g_sceneCandidateRwTarget = 0;
        g_sceneCandidateFbo = 0;
    }
    if (g_sceneFrame.context == context) {
        g_sceneFrame.active = false;
        g_sceneRedirectActive = false;
        g_sceneRedirectTargetBound = false;
        g_sceneInternalGl = false;
        memset(&g_sceneFrame, 0, sizeof(g_sceneFrame));
    }
}

void DisableRenderTraceCapture()
{
    // Stop expensive diagnostic collection, but keep the lightweight target
    // metadata and GL interception needed by the active FSR render path.
    g_captureRenderDiagnostics = false;
}

void EndSceneResolutionRedirectAtFrameBoundary()
{
    if (!g_sceneRedirectActive) return;
    if (eglGetCurrentContext() != g_sceneFrame.context) {
        logger->Error("[AML FSR] Cannot close scene redirect at present: EGL context changed; native target will be restored on the next matching bind");
        return;
    }
    EndSceneResolutionRedirect();
}
static GLuint g_lastDrawFbo = 0;
static GLint g_lastDrawViewport[4] = {};
static GLuint g_lastDrawProgram = 0;
static GLuint g_currentDrawFbo = 0, g_currentReadFbo = 0, g_currentProgram = 0;
static GLint g_currentViewport[4] = {};
static uintptr_t g_currentRwTarget = 0;
// Chronological ring buffer of GTASA-owned render-state transitions.
struct RenderEvent {
    unsigned int frameEpoch;
    char threadName[16];
    uintptr_t moduleOffset;
    uintptr_t eglContext, eglSurface;
    unsigned int threadId;
    unsigned long long timestampNs;
    GLuint fbo, program;
    GLint viewport[4];
    GLenum eventType, mode;
    GLsizei count;
    GLbitfield clearMask;
    GLuint queriedFbo;
    GLint queriedViewport[4];
    bool stateQueryValid;
};
// Deep diagnostics retain a longer gameplay window and more draw context.
// This is a bounded in-memory ring; no per-event disk writes are performed.
static const unsigned int kRenderEventCapacity = 2048;
static RenderEvent g_renderEvents[kRenderEventCapacity] = {};
static unsigned int g_renderEventHead = 0, g_renderEventCount = 0;
static unsigned long long g_renderEventTotal = 0;
static unsigned int g_renderEventOverwritten = 0;
static volatile unsigned int g_renderFrameEpoch = 0;
static unsigned int g_frameDrawSampleBudget = 0;
static void GetCurrentThreadName(char name[16]) { if (!name) return; memset(name, 0, 16); prctl(PR_GET_NAME, name, 0, 0, 0); }
static unsigned long long GetMonotonicTimestampNs() { struct timespec ts = {}; if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0; return (unsigned long long)ts.tv_sec * 1000000000ULL + (unsigned long long)ts.tv_nsec; }

// Capture game-owned framebuffer blits in chronological order. This lets the
// final trace distinguish scene-target upscaling from the game's later
// composition into the EGL back buffer, without reading or modifying pixels.
struct BlitTraceEvent {
    unsigned int sequence;
    uintptr_t moduleOffset;
    unsigned int threadId;
    unsigned long long timestampNs;
    GLuint readFbo, drawFbo;
    GLint src[4], dst[4];
    GLbitfield mask;
    GLenum filter;
};
static const unsigned int kBlitTraceCapacity = 128;
static BlitTraceEvent g_blitTraceEvents[kBlitTraceCapacity] = {};
static volatile unsigned int g_blitTraceReserved = 0;

static void RecordGameBlitTrace(uintptr_t caller,
    GLint sx0, GLint sy0, GLint sx1, GLint sy1,
    GLint dx0, GLint dy0, GLint dx1, GLint dy1,
    GLbitfield mask, GLenum filter)
{
    Dl_info info = {};
    if (!caller || dladdr((void*)caller, &info) == 0 ||
        !info.dli_fname || !strstr(info.dli_fname, "libGTASA.so")) return;

    const unsigned int sequence = __sync_fetch_and_add(&g_blitTraceReserved, 1u);
    BlitTraceEvent& event = g_blitTraceEvents[sequence % kBlitTraceCapacity];
    __atomic_store_n(&event.sequence, 0u, __ATOMIC_RELAXED);
    event.moduleOffset = info.dli_fbase ?
        caller - (uintptr_t)info.dli_fbase : 0;
    event.threadId = (unsigned int)syscall(__NR_gettid);
    struct timespec eventTime = {};
    if (clock_gettime(CLOCK_MONOTONIC, &eventTime) == 0)
        event.timestampNs = (unsigned long long)eventTime.tv_sec * 1000000000ULL +
                            (unsigned long long)eventTime.tv_nsec;
    GLint readFbo = 0, drawFbo = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    event.readFbo = (GLuint)readFbo;
    event.drawFbo = (GLuint)drawFbo;
    event.src[0] = sx0; event.src[1] = sy0; event.src[2] = sx1; event.src[3] = sy1;
    event.dst[0] = dx0; event.dst[1] = dy0; event.dst[2] = dx1; event.dst[3] = dy1;
    event.mask = mask;
    event.filter = filter;
    __atomic_store_n(&event.sequence, sequence + 1u, __ATOMIC_RELEASE);
}
static unsigned int g_transitionDrawBudget = 0;
static void RecordRenderEvent(uintptr_t caller, GLenum eventType,
    GLenum mode, GLsizei count, GLbitfield clearMask)
{
    Dl_info info = {};
    if (!caller || dladdr((void*)caller, &info) == 0 ||
        !info.dli_fname || !strstr(info.dli_fname, "libGTASA.so")) return;

    if (eventType == 1 || eventType == 2 || eventType == 3)
        g_transitionDrawBudget = 8;
    else if (eventType == 4) {
        if (g_transitionDrawBudget > 0) --g_transitionDrawBudget;
        else if (g_frameDrawSampleBudget > 0) --g_frameDrawSampleBudget;
        else return;
    } else return;

    RenderEvent& e = g_renderEvents[g_renderEventHead];
    memset(&e, 0, sizeof(e));
    e.frameEpoch = __atomic_load_n(&g_renderFrameEpoch, __ATOMIC_ACQUIRE); GetCurrentThreadName(e.threadName);
    if (info.dli_fbase) e.moduleOffset = caller - (uintptr_t)info.dli_fbase;
    e.eglContext = (uintptr_t)eglGetCurrentContext();
    e.eglSurface = (uintptr_t)eglGetCurrentSurface(EGL_DRAW);
    e.threadId = (unsigned int)syscall(SYS_gettid);
    e.timestampNs = GetMonotonicTimestampNs();
    e.fbo = g_currentDrawFbo; e.program = g_currentProgram;
    memcpy(e.viewport, g_currentViewport, sizeof(e.viewport));
    e.eventType = eventType; e.mode = mode; e.count = count;
    e.clearMask = clearMask;
    if (eglGetCurrentContext() != EGL_NO_CONTEXT && eventType != 4) {
        GLint actualFbo = -1;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &actualFbo);
        glGetIntegerv(GL_VIEWPORT, e.queriedViewport);
        e.queriedFbo = (GLuint)actualFbo;
        e.stateQueryValid = true;
    }
    g_renderEventHead = (g_renderEventHead + 1) % kRenderEventCapacity;
    ++g_renderEventTotal;
    if (g_renderEventCount < kRenderEventCapacity) ++g_renderEventCount;
    else ++g_renderEventOverwritten;
}

static uintptr_t g_lastRwTargetSelected = 0;
static bool g_lastRwTargetForce = false;

struct RenderTargetInfo {
    uintptr_t object;
    unsigned int width, height;
    int colorType;
    uintptr_t auxiliary;
    bool externalDepth;
    unsigned int selectCalls;
    unsigned int forceSelectCalls;
    bool used;
};
static const unsigned int kRenderTargetCapacity = 256;
static RenderTargetInfo g_renderTargets[kRenderTargetCapacity] = {};
static unsigned int g_renderTargetMetadataRecorded = 0;
static unsigned int g_renderTargetMetadataUpdated = 0;
static unsigned int g_renderTargetMetadataOverflow = 0;
static RenderTargetInfo* FindRecordedRenderTarget(uintptr_t object);
static uintptr_t g_rqSelectInProgressTarget = 0;
// RenderQueue executes target-select commands on its dedicated GL thread.
// Track that thread's actual selected target instead of the producer thread's
// most recently queued target, which can already have advanced.
static thread_local uintptr_t g_renderThreadCurrentRwTarget = 0;
static thread_local bool g_renderThreadTargetKnown = false;
static volatile unsigned int g_renderThreadTargetSelectCommandCalls = 0;
static volatile uintptr_t g_renderThreadLastSelectedTarget = 0;
static uintptr_t g_rqTargetSelectCommandSymbolAddress = 0;
struct RenderQueueCommandEvent { unsigned int ready, sequence, eventType, frameEpoch, threadId; unsigned long long timestampNs; uintptr_t target, callerOffset, context, surface; char threadName[16]; };
static const unsigned int kRenderQueueCommandEventCapacity=256;
static RenderQueueCommandEvent g_renderQueueCommandEvents[kRenderQueueCommandEventCapacity]={};
static volatile unsigned int g_renderQueueCommandEventReserved=0;
static void RecordRenderQueueCommandEvent(unsigned int type,uintptr_t target,uintptr_t caller){
 if(!g_captureRenderDiagnostics)return;
 const unsigned int seq=__sync_fetch_and_add(&g_renderQueueCommandEventReserved,1u);RenderQueueCommandEvent& e=g_renderQueueCommandEvents[seq%kRenderQueueCommandEventCapacity];
 __atomic_store_n(&e.ready,0u,__ATOMIC_RELAXED);e.sequence=seq;e.eventType=type;e.frameEpoch=__atomic_load_n(&g_renderFrameEpoch,__ATOMIC_ACQUIRE);e.threadId=(unsigned int)syscall(__NR_gettid);e.timestampNs=GetMonotonicTimestampNs();e.target=target;
 e.context=(uintptr_t)eglGetCurrentContext();e.surface=(uintptr_t)eglGetCurrentSurface(EGL_DRAW);GetCurrentThreadName(e.threadName);Dl_info di={};e.callerOffset=0;
 if(caller&&dladdr((void*)caller,&di)!=0&&di.dli_fbase)e.callerOffset=caller-(uintptr_t)di.dli_fbase;__atomic_store_n(&e.ready,seq+1u,__ATOMIC_RELEASE);
}

// RenderQueue::ProcessCommand is the consumer-side dispatch point. Its ARM32
// ABI is RenderQueue* (r0), char* cursor (r1) -> char* next cursor (r0).
// The command word is [flags:16 | commandId:16], followed by command payload.
static uintptr_t g_renderQueueProcessCommandSymbolAddress = 0;
static uintptr_t g_graphicsThreadSymbolAddress = 0;
static bool g_graphicsThreadHookAttempted = false;
static bool g_graphicsThreadHookInstalled = false;
static volatile unsigned int g_graphicsThreadEntryCalls = 0;
static volatile unsigned int g_graphicsThreadExitCalls = 0;
static volatile unsigned int g_graphicsThreadEntryTid = 0;
static volatile unsigned int g_graphicsThreadExitTid = 0;
static volatile uintptr_t g_graphicsThreadEntryContext = 0;
static volatile uintptr_t g_graphicsThreadExitContext = 0;
static volatile uintptr_t g_graphicsThreadEntrySurface = 0;
static volatile uintptr_t g_graphicsThreadExitSurface = 0;
static volatile uintptr_t g_graphicsThreadEntryCaller = 0;
static volatile uintptr_t g_graphicsThreadExitCaller = 0;
static volatile unsigned int g_renderQueueProcessCommandEntryCalls = 0;
static bool g_renderQueueProcessCommandHookAttempted = false;
static bool g_renderQueueProcessCommandHookInstalled = false;
static const unsigned int kRenderQueueDispatchCapacity = 512;
struct RenderQueueDispatchEvent {
    unsigned int ready, sequence, commandId, flags, frameEpoch, threadId;
    unsigned int payloadWords, payload[4], consumedBytes;
    unsigned long long timestampNs;
    uintptr_t queue, cursor, callerOffset, context, surface;
    char threadName[16];
};
static RenderQueueDispatchEvent g_renderQueueDispatchEvents[kRenderQueueDispatchCapacity] = {};
static volatile unsigned int g_renderQueueDispatchReserved = 0;
static volatile unsigned int g_renderQueueCommandCounts[50] = {};

static const char* GetRenderQueueCommandName(unsigned int id)
{
    static const char* names[50] = {
        "rqVertexBufferSelect", "rqVertexBufferCreate", "rqVertexBufferUpdate",
        "rqVertexBufferCPU", "rqVertexBufferDelete", "rqIndexBufferSelect",
        "rqIndexBufferCreate", "rqIndexBufferUpdate", "rqIndexBufferCPU",
        "rqIndexBufferDelete", "rqVertexStateCreate", "rqVertexStateApply",
        "rqVertexStateDelete", "rqSetVertexDescription", "rqDrawIndexed",
        "rqDrawNonIndexed", "rqBuildShader", "rqSelectShader", "rqDeleteShader",
        "rqInitTexture", "rqTextureMipMode", "rqTextureWrap", "rqTextureMip",
        "rqTextureAniso", "rqSelectTexture", "rqDeleteTexture", "rqTargetCreate",
        "rqTargetSelect", "rqTargetDelete", "rqTargetViewport", "rqTargetClear",
        "rqTargetScissor", "rqEnableDepthRead", "rqEnableDepthWrite",
        "rqEnableBlend", "rqBlendFunc", "rqDepthFunc", "rqSetCull",
        "rqDisableCull", "rqSetAlphaTest", "rqSetZBias", "rqSetWindingOrder",
        "rqFree", "rqCopy", "rqInit", "rqReadPixels", "rqSwapBuffers",
        "rqDebugMarker", "rqShutdown", "rqCleanup"
    };
    return id < 50 ? names[id] : "UNKNOWN";
}

static unsigned int GetRenderQueuePayloadWordCount(unsigned int id)
{
    switch (id) {
        case 14: case 15: return 3;
        case 26: case 27: case 28: return 1;
        case 29: case 31: return 4;
        case 30: return 4;
        case 32: case 33: case 34: case 36: case 37: case 38:
        case 40: case 41: return 1;
        case 35: case 39: return 2;
        case 45: return 4;
        default: return 0;
    }
}

static bool ShouldRecordRenderQueueCommand(unsigned int id)
{
    return (id >= 14 && id <= 15) || (id >= 26 && id <= 41) ||
           id == 45 || id == 46 || id == 47;
}

static void RecordRenderQueueDispatch(void* queue, char* cursor,
    unsigned int header, char* next, uintptr_t caller, unsigned long long timestampNs)
{
    if (!g_captureRenderDiagnostics) return;
    const unsigned int id = header & 0xFFFFu;
    const unsigned int flags = header >> 16;
    if (id < 50) __sync_fetch_and_add(&g_renderQueueCommandCounts[id], 1u);
    if (!ShouldRecordRenderQueueCommand(id)) return;

    const unsigned int sequence = __sync_fetch_and_add(&g_renderQueueDispatchReserved, 1u);
    RenderQueueDispatchEvent& event = g_renderQueueDispatchEvents[sequence % kRenderQueueDispatchCapacity];
    __atomic_store_n(&event.ready, 0u, __ATOMIC_RELAXED);
    event.sequence = sequence;
    event.commandId = id;
    event.flags = flags;
    event.frameEpoch = __atomic_load_n(&g_renderFrameEpoch, __ATOMIC_ACQUIRE);
    event.threadId = (unsigned int)syscall(__NR_gettid);
    event.timestampNs = timestampNs;
    event.queue = (uintptr_t)queue;
    event.cursor = (uintptr_t)cursor;
    event.context = (uintptr_t)eglGetCurrentContext();
    event.surface = (uintptr_t)eglGetCurrentSurface(EGL_DRAW);
    event.consumedBytes = next && cursor && (uintptr_t)next >= (uintptr_t)cursor
        ? (unsigned int)((uintptr_t)next - (uintptr_t)cursor) : 0u;
    event.payloadWords = GetRenderQueuePayloadWordCount(id);
    memset(event.payload, 0, sizeof(event.payload));
    if (cursor && event.payloadWords) {
        for (unsigned int i = 0; i < event.payloadWords; ++i)
            memcpy(&event.payload[i], cursor + sizeof(unsigned int) + i * sizeof(unsigned int),
                   sizeof(unsigned int));
    }
    GetCurrentThreadName(event.threadName);
    Dl_info callerInfo = {};
    event.callerOffset = 0;
    if (caller && dladdr((void*)caller, &callerInfo) != 0 && callerInfo.dli_fbase)
        event.callerOffset = caller - (uintptr_t)callerInfo.dli_fbase;
    __atomic_store_n(&event.ready, sequence + 1u, __ATOMIC_RELEASE);
}

// Native GTA SA alternate-render-target telemetry. Symbol names, addresses,
// and ABIs are confirmed against the matching ARM32 ELF and SDK source.
static uintptr_t g_altBackTargetGlobal = 0;
static uintptr_t g_altSetSymbolAddress = 0, g_altBindSymbolAddress = 0;
static uintptr_t g_altFlushSymbolAddress = 0, g_altSwapSymbolAddress = 0;
static uintptr_t g_altIsSymbolAddress = 0, g_altDrawingSymbolAddress = 0;
static uintptr_t g_altRenderWidthGlobal = 0, g_altRenderHeightGlobal = 0, g_altFlushedGlobal = 0;
static uintptr_t g_altNoRenderTargetGlobal = 0;
static volatile unsigned int g_altSetCalls = 0, g_altBindCalls = 0;
static volatile unsigned int g_altFlushCalls = 0, g_altSwapCalls = 0;
static volatile unsigned int g_altIsCalls = 0, g_altIsTrueCalls = 0, g_altIsFalseCalls = 0;
static volatile unsigned int g_altDrawingCalls = 0, g_altDrawingTrueCalls = 0, g_altDrawingFalseCalls = 0;
static volatile uintptr_t g_altBackTargetAfterSet = 0, g_altBackTargetAfterBind = 0;
static volatile uintptr_t g_altBackTargetAfterFlush = 0, g_altBackTargetAfterSwap = 0;
static volatile int g_altLastWidth = 0, g_altLastHeight = 0;
static volatile unsigned int g_altLastNoRenderTarget = 0;

static uintptr_t ReadAltBackTargetGlobal()
{
    return g_altBackTargetGlobal ? *(volatile uintptr_t*)g_altBackTargetGlobal : 0;
}
static unsigned int ReadAltNoRenderTargetGlobal()
{
    return g_altNoRenderTargetGlobal ?
        (unsigned int)(*(volatile unsigned char*)g_altNoRenderTargetGlobal) : 0xFFFFFFFFu;
}
static int ReadAltIntGlobal(uintptr_t address)
{
    return address ? *(volatile int*)address : -1;
}
static unsigned int ReadAltFlushedGlobal()
{
    return g_altFlushedGlobal ?
        (unsigned int)(*(volatile unsigned char*)g_altFlushedGlobal) : 0xFFFFFFFFu;
}

static uintptr_t GetRenderTargetForCurrentGlThread()
{
    if (g_renderThreadTargetKnown) return g_renderThreadCurrentRwTarget;
    if (g_rqSelectInProgressTarget) return g_rqSelectInProgressTarget;
    return g_currentRwTarget;
}
static unsigned int g_renderTargetCreateCalls = 0;
static unsigned int g_renderTargetCreateWithDepthCalls = 0;
static uintptr_t g_activeCamera = 0;
static uintptr_t g_lastCameraBegin = 0, g_lastCameraEnd = 0;
static unsigned int g_cameraBeginCalls = 0, g_cameraEndCalls = 0;
static unsigned int g_cameraDrawCalls = 0, g_cameraDefaultFboDraws = 0, g_cameraOtherFboDraws = 0;
static unsigned int g_cameraFramebufferBinds = 0, g_cameraViewportChanges = 0, g_cameraClearCalls = 0;
static GLuint g_cameraBeginFbo = 0, g_cameraEndFboBefore = 0, g_cameraEndFboAfter = 0;
static GLint g_cameraBeginViewport[4] = {}, g_cameraEndViewportBefore[4] = {}, g_cameraEndViewportAfter[4] = {};
struct CameraBoundarySnapshot {
    uintptr_t context, surface;
    unsigned int threadId;
    GLuint drawFbo;
    GLenum colorObjectType;
    GLint colorObjectName;
};

struct CameraSessionInfo {
    uintptr_t camera;
    unsigned int sessions, sessionsWithDraws, sessionsWithoutDraws;
    unsigned int lastDraws, lastClears, lastViewports;
    GLuint beginFbo, endFbo;
    CameraBoundarySnapshot beginSnapshot, endSnapshot;
    uintptr_t beginRwTarget, endRwTarget, firstRwTarget, lastRwTarget;
    unsigned int rwTargetSelects;
    GLint firstViewport[4], lastViewport[4];
    GLuint firstDrawFbo, lastDrawFbo, firstProgram, lastProgram;
    GLuint firstTex0, firstTex5, lastTex0, lastTex5;
    bool hasFirstDraw, used;
};
static CameraSessionInfo g_cameraSessions[8] = {};
// Camera callbacks and GLES draws may execute on different threads. Keep the
// active camera association thread-local to avoid attributing unrelated draws.
static __thread uintptr_t g_threadActiveCamera = 0;
static __thread CameraSessionInfo* g_threadActiveCameraSession = NULL;
static unsigned int g_cameraCrossThreadDraws = 0;
static unsigned int g_cameraCrossThreadFirstTid = 0;
static unsigned int g_cameraCrossThreadLastTid = 0;
static uintptr_t g_cameraCrossThreadLastCamera = 0;

// Camera callbacks are telemetry only during passive E0-E1 diagnosis.
static volatile unsigned int g_cameraEndPending = 0;
static volatile unsigned int g_cameraRedirectStarts = 0;
static volatile unsigned int g_cameraRedirectEnds = 0;
static bool IsGlobalCameraActive()
{
    return __atomic_load_n(&g_activeCamera, __ATOMIC_ACQUIRE) != 0;
}

// Camera callbacks are telemetry only; they must not control GL-thread scene redirects.
// Camera callback state retained for diagnostics only.
static CameraSessionInfo* FindCameraSession(uintptr_t camera, bool create)
{
    if (!camera) return NULL;
    CameraSessionInfo* empty = NULL;
    for (unsigned int i=0; i<8; ++i) {
        if (g_cameraSessions[i].used && g_cameraSessions[i].camera == camera)
            return &g_cameraSessions[i];
        if (!g_cameraSessions[i].used && !empty) empty = &g_cameraSessions[i];
    }
    if (create && empty) {
        memset(empty, 0, sizeof(*empty));
        empty->used = true;
        empty->camera = camera;
        return empty;
    }
    return NULL;
}

static void CaptureCameraBoundarySnapshot(CameraBoundarySnapshot* snapshot,
    GLint viewport[4])
{
    if (!snapshot) return;
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->threadId = (unsigned int)syscall(__NR_gettid);
    EGLContext context = eglGetCurrentContext();
    EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
    snapshot->context = (uintptr_t)context;
    snapshot->surface = (uintptr_t)surface;
    if (context == EGL_NO_CONTEXT) return;

    GLint fbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    snapshot->drawFbo = (GLuint)fbo;
    if (fbo != 0) {
        GLint objectType = GL_NONE;
        GLint objectName = 0;
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,
            GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &objectType);
        if (objectType != GL_NONE) {
            glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,
                GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &objectName);
        }
        snapshot->colorObjectType = (GLenum)objectType;
        snapshot->colorObjectName = objectName;
    }
}

static unsigned int g_rqSelectCalls = 0;
static unsigned int g_rqSelectNullTargetCalls = 0, g_rqSelectNonNullTargetCalls = 0;
static uintptr_t g_rqSelectFirstTarget = 0;
static bool g_rqSelectFirstForce = false;
struct RqSelectCallsiteInfo {
    uintptr_t caller, offset, target;
    char module[64];
    bool force, used;
    unsigned int calls;
};
static RqSelectCallsiteInfo g_rqSelectCallsites[32] = {};
static unsigned int g_rqViewportCalls = 0;
static int g_rqLastViewportX = 0, g_rqLastViewportY = 0;
static unsigned int g_rqLastViewportW = 0, g_rqLastViewportH = 0;

static void RecordCaller(void* address);

static void RecordRenderCallsite(uintptr_t caller, GLenum eventType, GLenum target,
    GLuint framebuffer, const GLint* viewport)
{
    Dl_info info = {};
    const char* module = "unknown";
    uintptr_t offset = 0;
    if (caller && dladdr((void*)caller, &info) != 0 && info.dli_fname) {
        module = strrchr(info.dli_fname, '/');
        module = module ? module + 1 : info.dli_fname;
        if (info.dli_fbase) offset = caller - (uintptr_t)info.dli_fbase;
    }
    RenderCallsiteInfo* empty = NULL;
    for (unsigned int i = 0; i < 96; ++i) {
        RenderCallsiteInfo& entry = g_renderCallsites[i];
        if (entry.used && entry.caller == caller && entry.eventType == eventType &&
            entry.target == target && entry.framebuffer == framebuffer &&
            entry.viewport[0] == viewport[0] && entry.viewport[1] == viewport[1] &&
            entry.viewport[2] == viewport[2] && entry.viewport[3] == viewport[3]) {
            ++entry.calls;
            return;
        }
        if (!entry.used && !empty) empty = &entry;
    }
    if (!empty) return;
    empty->used = true;
    empty->caller = caller;
    empty->moduleOffset = offset;
    snprintf(empty->module, sizeof(empty->module), "%s", module);
    empty->eventType = eventType;
    empty->target = target;
    empty->framebuffer = framebuffer;
    memcpy(empty->viewport, viewport, sizeof(empty->viewport));
    empty->calls = 1;
}

static void RecordDrawTarget(GLenum mode, GLsizei count, uintptr_t caller)
{
    GLint* vp=g_currentViewport;
    GLuint fbo=g_currentDrawFbo, program=g_currentProgram;
    uintptr_t rwTarget=GetRenderTargetForCurrentGlThread();
    uintptr_t camera=g_threadActiveCamera;
    const uintptr_t globalCamera = __atomic_load_n(&g_activeCamera, __ATOMIC_ACQUIRE);
    if (!camera && globalCamera) {
        const unsigned int tid = (unsigned int)syscall(__NR_gettid);
        __sync_fetch_and_add(&g_cameraCrossThreadDraws, 1u);
        if (!g_cameraCrossThreadFirstTid) g_cameraCrossThreadFirstTid = tid;
        g_cameraCrossThreadLastTid = tid;
        g_cameraCrossThreadLastCamera = globalCamera;
        camera = globalCamera;
    }
    GLuint sampled[8];
    memcpy(sampled,g_boundTexture2D,sizeof(sampled));
    for(unsigned int unit=0;unit<8;++unit) if(sampled[unit]) {
        TextureInfo* texture=FindTexture(sampled[unit],true);
        if(texture) {
            ++texture->sampleBindings;
            texture->sampledUnitMask |= (1u<<unit);
            if (!texture->hasDrawUse) {
                texture->firstUseFbo=fbo; texture->firstUseProgram=program;
                memcpy(texture->firstUseViewport,vp,sizeof(texture->firstUseViewport));
                texture->firstUseCamera=camera; texture->firstUseRwTarget=rwTarget;
                texture->firstUseCaller=caller; texture->firstUseUnit=unit;
                texture->hasDrawUse=true;
            }
            texture->lastUseFbo=fbo; texture->lastUseProgram=program;
            memcpy(texture->lastUseViewport,vp,sizeof(texture->lastUseViewport));
            texture->lastUseCamera=camera; texture->lastUseRwTarget=rwTarget;
            texture->lastUseCaller=caller; texture->lastUseUnit=unit;
        }
    }
    g_lastDrawFbo=fbo;
    if (camera) {
        ++g_cameraDrawCalls;
        if (fbo == 0) ++g_cameraDefaultFboDraws;
        else ++g_cameraOtherFboDraws;
        if (g_threadActiveCameraSession) {
            CameraSessionInfo& c = *g_threadActiveCameraSession;
            ++c.lastDraws;
            if (!c.hasFirstDraw) {
                c.hasFirstDraw = true;
                c.firstDrawFbo = fbo;
                c.firstProgram = program;
                memcpy(c.firstViewport, vp, sizeof(c.firstViewport));
                c.firstTex0 = sampled[0];
                c.firstTex5 = sampled[5];
            }
            c.lastDrawFbo = fbo;
            c.lastProgram = program;
            memcpy(c.lastViewport, vp, sizeof(c.lastViewport));
            c.lastTex0 = sampled[0];
            c.lastTex5 = sampled[5];
        }
    }
    for(int i=0;i<4;++i) g_lastDrawViewport[i]=vp[i];
    g_lastDrawProgram=(GLuint)program;
    DrawTargetInfo* empty=NULL;
    for(unsigned int i=0;i<512;++i) {
        DrawTargetInfo& d=g_drawTargets[i];
        if(d.used && d.fbo==fbo && d.viewport[0]==vp[0] &&
           d.viewport[1]==vp[1] && d.viewport[2]==vp[2] && d.viewport[3]==vp[3] &&
           d.program==(GLuint)program && d.rwTarget==rwTarget && d.camera==camera) {
            ++d.draws; d.lastMode=mode; d.lastCount=count;
            memcpy(d.lastSampledTextures,sampled,sizeof(sampled)); return;
        }
        if(!d.used && !empty) empty=&d;
    }
    if(empty) {
        empty->used=true; empty->fbo=fbo; empty->program=program; empty->rwTarget=rwTarget; empty->camera=camera;
        for(int i=0;i<4;++i) empty->viewport[i]=vp[i];
        empty->draws=1; empty->lastMode=mode; empty->lastCount=count;
        empty->firstCaller=caller;
        memcpy(empty->sampledTextures,sampled,sizeof(sampled));
        memcpy(empty->lastSampledTextures,sampled,sizeof(sampled));
    } else {
        ++g_drawTargetOverflow;
    }
}

struct LiveFramebufferAttachment {
    GLenum objectType;
    GLuint object;
    GLsizei width;
    GLsizei height;
    GLenum format;
};

// Query the currently-bound framebuffer itself. The old metadata-only test
// keyed attachments by numeric GL names globally; those names can be reused
// in different EGL contexts, and color attachments may be renderbuffers.
static bool QueryLiveFramebufferAttachment(GLenum attachment,
    LiveFramebufferAttachment* result)
{
    if (!result) return false;
    memset(result, 0, sizeof(*result));

    GLint objectType = GL_NONE;
    GLint objectName = 0;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, attachment,
        GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &objectType);
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, attachment,
        GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &objectName);
    if (objectType == GL_NONE || objectName <= 0) return false;

    result->objectType = (GLenum)objectType;
    result->object = (GLuint)objectName;

    if (result->objectType == GL_RENDERBUFFER) {
        GLint previousRenderbuffer = 0;
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &previousRenderbuffer);
        glBindRenderbuffer(GL_RENDERBUFFER, result->object);
        GLint width = 0, height = 0, format = 0;
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &width);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &height);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &format);
        glBindRenderbuffer(GL_RENDERBUFFER, (GLuint)previousRenderbuffer);
        result->width = width;
        result->height = height;
        result->format = (GLenum)format;
    } else if (result->objectType == GL_TEXTURE) {
        GLint previousActiveTexture = GL_TEXTURE0;
        GLint previousTexture = 0;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveTexture);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        glBindTexture(GL_TEXTURE_2D, result->object);
        GLint width = 0, height = 0, format = 0;
        typedef void (GL_APIENTRYP PFN_DREZZ_GETTEXLEVELPARAMETERIV)(
            GLenum, GLint, GLenum, GLint*);
        static PFN_DREZZ_GETTEXLEVELPARAMETERIV getTexLevelParameteriv = NULL;
        if (!getTexLevelParameteriv) {
            getTexLevelParameteriv = (PFN_DREZZ_GETTEXLEVELPARAMETERIV)
                eglGetProcAddress("glGetTexLevelParameteriv");
        }
        if (getTexLevelParameteriv) {
            getTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
            getTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
            getTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
        } else {
            TextureInfo* knownTexture = FindTexture(result->object, false);
            if (knownTexture) {
                width = knownTexture->width;
                height = knownTexture->height;
                format = (GLint)knownTexture->format;
            }
        }
        glBindTexture(GL_TEXTURE_2D, (GLuint)previousTexture);
        glActiveTexture((GLenum)previousActiveTexture);
        result->width = width;
        result->height = height;
        result->format = (GLenum)format;
    }
    return result->width > 0 && result->height > 0 && result->format != GL_NONE;
}

static bool IsColorRenderableFormat(GLenum format)
{
    return format == GL_RGB || format == GL_RGBA ||
        format == GL_R8 || format == GL_RG8 ||
        format == GL_RGB8 || format == GL_RGBA8 ||
        format == GL_RGB565 || format == GL_RGBA4 ||
        format == GL_RGB5_A1 || format == GL_RGB10_A2 ||
        format == GL_SRGB8_ALPHA8;
}

static bool IsMatchingRenderWareSceneFramebuffer(
    const LiveFramebufferAttachment& color,
    const LiveFramebufferAttachment& depth,
    unsigned int width, unsigned int height)
{
    if (!width || !height) return false;
    const bool colorMatches = color.objectType != GL_NONE &&
        IsColorRenderableFormat(color.format) &&
        color.width == (GLsizei)width && color.height == (GLsizei)height;
    const bool depthMatches = depth.objectType != GL_NONE &&
        depth.width == (GLsizei)width && depth.height == (GLsizei)height;
    return colorMatches && depthMatches;
}

static bool IsKnownGameBackbufferBindCallsite(uintptr_t caller)
{
    Dl_info info = {};
    if (!caller || dladdr((void*)caller, &info) == 0 ||
        !info.dli_fname || !info.dli_fbase)
        return false;
    const char* module = strrchr(info.dli_fname, '/');
    module = module ? module + 1 : info.dli_fname;
    if (strcmp(module, "libGTASA.so") != 0) return false;
    const uintptr_t offset = caller - (uintptr_t)info.dli_fbase;
    g_defaultBackbufferLastCallsiteOffset = offset;
    return offset == 0x1D0FAF;
}

SDECL_HOOK(void, GlBindFramebuffer, GLenum target, GLuint framebuffer)
{
    if (g_sceneInternalGl) { GlBindFramebuffer(target, framebuffer); return; }

    const uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    const bool affectsDraw = target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER;
    const bool affectsRead = target == GL_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER;

    // A default-framebuffer bind is a real presentation boundary. Other
    // temporary FBOs may be shadow/reflection/post-process targets, so leave
    // the main scene redirect suspended rather than finalizing it prematurely.
    if (g_sceneRedirectActive && affectsDraw && framebuffer == 0 &&
        eglGetCurrentContext() == g_sceneFrame.context) {
        EndSceneResolutionRedirect();
    }

    if (g_sceneRedirectActive) {
        const bool mainTarget = framebuffer == (GLuint)g_sceneFrame.drawFbo;
        if (affectsDraw) g_sceneRedirectTargetBound = mainTarget;
        if ((affectsDraw || affectsRead) && mainTarget)
            framebuffer = g_sceneTargetFbo;
    }

    const uintptr_t selectingTarget = GetRenderTargetForCurrentGlThread();
    RenderTargetInfo* selectingInfo = FindRecordedRenderTarget(selectingTarget);
    const EGLContext currentContext = eglGetCurrentContext();
    const bool candidateBind = !g_sceneRedirectActive && affectsDraw &&
        framebuffer != 0 && selectingTarget && selectingInfo &&
        selectingInfo->width > 0 && selectingInfo->height > 0 &&
        (g_rqSelectInProgressTarget != 0 || selectingTarget == g_currentRwTarget ||
         (selectingTarget == g_sceneCandidateRwTarget &&
          framebuffer == g_sceneCandidateFbo &&
          currentContext == g_sceneCandidateContext));

    GlBindFramebuffer(target, framebuffer);

    // The device trace shows gameplay draws directly into EGL's default
    // framebuffer: 1,158 camera-associated draws used FBO 0, and the game
    // rebinds FBO 0 from libGTASA.so+0x1D0FAF once per frame. RenderWare target
    // selection is null on this binary, so use this verified callsite only as
    // a guarded fallback. Begin performs EGL, viewport, sample and FBO checks.
    if (!g_sceneRedirectActive && affectsDraw && target == GL_FRAMEBUFFER &&
        framebuffer == 0 && IsKnownGameBackbufferBindCallsite(caller)) {
        __sync_fetch_and_add(&g_defaultBackbufferBindChecks, 1u);
        EGLDisplay display = eglGetCurrentDisplay();
        EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
        EGLint surfaceWidth = 0, surfaceHeight = 0;
        GLint viewport[4] = {};
        glGetIntegerv(GL_VIEWPORT, viewport);
        const bool surfaceValid = display != EGL_NO_DISPLAY &&
            surface != EGL_NO_SURFACE &&
            eglQuerySurface(display, surface, EGL_WIDTH, &surfaceWidth) &&
            eglQuerySurface(display, surface, EGL_HEIGHT, &surfaceHeight) &&
            surfaceWidth > 0 && surfaceHeight > 0;
        memcpy(g_defaultBackbufferLastViewport, viewport, sizeof(viewport));
        g_defaultBackbufferLastSurfaceWidth = surfaceWidth;
        g_defaultBackbufferLastSurfaceHeight = surfaceHeight;
        if (surfaceValid && viewport[0] == 0 && viewport[1] == 0 &&
            viewport[2] == surfaceWidth && viewport[3] == surfaceHeight) {
            __sync_fetch_and_add(&g_defaultBackbufferBindMatches, 1u);
            __sync_fetch_and_add(&g_defaultBackbufferBeginAttempts, 1u);
            if (BeginSceneResolutionRedirectForRenderTarget(
                    target, 0, (int)surfaceWidth, (int)surfaceHeight)) {
                __sync_fetch_and_add(&g_defaultBackbufferBeginSuccess, 1u);
            } else {
                __sync_fetch_and_add(&g_defaultBackbufferBeginRejected, 1u);
            }
        } else {
            __sync_fetch_and_add(&g_defaultBackbufferBeginRejected, 1u);
        }
    }

    if (candidateBind && !g_sceneRedirectActive) {
        GLint actualDrawFbo = -1;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &actualDrawFbo);
        if ((GLuint)actualDrawFbo == framebuffer) {
            __sync_fetch_and_add(&g_sceneBindCandidateChecks, 1u);
            LiveFramebufferAttachment liveColor = {};
            LiveFramebufferAttachment liveDepth = {};
            const bool colorQueried = QueryLiveFramebufferAttachment(
                GL_COLOR_ATTACHMENT0, &liveColor);
            bool depthQueried = QueryLiveFramebufferAttachment(
                GL_DEPTH_ATTACHMENT, &liveDepth);
            if (!depthQueried)
                depthQueried = QueryLiveFramebufferAttachment(
                    GL_DEPTH_STENCIL_ATTACHMENT, &liveDepth);
            const bool attachmentsMatch = colorQueried && depthQueried &&
                IsMatchingRenderWareSceneFramebuffer(liveColor, liveDepth,
                    selectingInfo->width, selectingInfo->height);
            if (attachmentsMatch) {
                __sync_fetch_and_add(&g_sceneBindCandidateMatches, 1u);
                g_sceneCandidateRwTarget = selectingTarget;
                g_sceneCandidateFbo = framebuffer;
                g_sceneCandidateContext = currentContext;
                BeginSceneResolutionRedirectForRenderTarget(target, framebuffer,
                    (int)selectingInfo->width, (int)selectingInfo->height);
            } else {
                __sync_fetch_and_add(&g_sceneBindCandidateRejects, 1u);
            }
        }
    }

    if (!g_captureRenderDiagnostics) return;
    GLint actualDrawFbo = (GLint)framebuffer;
    GLint actualReadFbo = (GLint)framebuffer;
    if (g_sceneRedirectActive || affectsDraw || affectsRead) {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &actualDrawFbo);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &actualReadFbo);
    }
    if (affectsDraw) g_currentDrawFbo = (GLuint)actualDrawFbo;
    if (affectsRead) g_currentReadFbo = (GLuint)actualReadFbo;
    if (affectsDraw) RecordRenderEvent(caller, 1, 0, 0, 0);
    FramebufferInfo* fbInfo = FindFramebuffer((GLuint)actualDrawFbo, true);
    if (fbInfo) { fbInfo->lastBindCaller = caller; ++fbInfo->bindCalls; }
    ++g_framebufferBindCalls;
    RecordRenderCallsite(caller, 1, target, (GLuint)actualDrawFbo, g_currentViewport);
    if (g_threadActiveCamera) ++g_cameraFramebufferBinds;
}

static bool TryBeginSceneResolutionRedirectFromViewport(
    GLint x, GLint y, GLsizei width, GLsizei height)
{
    if (!kEnableSceneRedirectForDiagnosticBuild || g_sceneInternalGl || g_sceneRedirectActive ||
        x != 0 || y != 0 || width <= 0 || height <= 0)
        return false;

    __sync_fetch_and_add(&g_sceneViewportChecks, 1u);

    const uintptr_t selectedTarget = GetRenderTargetForCurrentGlThread();
    g_sceneViewportLastRwTarget = selectedTarget;
    g_sceneViewportLastRect[0] = x;
    g_sceneViewportLastRect[1] = y;
    g_sceneViewportLastRect[2] = width;
    g_sceneViewportLastRect[3] = height;
    if (!selectedTarget) {
        __sync_fetch_and_add(&g_sceneViewportNoTarget, 1u);
        return false;
    }

    RenderTargetInfo* targetInfo = FindRecordedRenderTarget(selectedTarget);
    if (!targetInfo || !targetInfo->width || !targetInfo->height) {
        __sync_fetch_and_add(&g_sceneViewportNoTarget, 1u);
        return false;
    }
    __sync_fetch_and_add(&g_sceneViewportKnownTarget, 1u);

    if (targetInfo->width != (unsigned int)width ||
        targetInfo->height != (unsigned int)height) {
        __sync_fetch_and_add(&g_sceneViewportSizeMismatch, 1u);
        return false;
    }
    __sync_fetch_and_add(&g_sceneViewportSizeMatches, 1u);

    GLint drawFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    const EGLContext context = eglGetCurrentContext();
    g_sceneViewportLastFbo = (GLuint)drawFbo;
    g_sceneViewportLastContext = context;
    if (context == EGL_NO_CONTEXT) {
        __sync_fetch_and_add(&g_sceneViewportNoContext, 1u);
        return false;
    }
    if (drawFbo <= 0) {
        // The viewport fallback also runs for normal EGL back-buffer setup.
        // FBO 0 is not a RenderWare attachment candidate, not a query failure.
        __sync_fetch_and_add(&g_sceneViewportDefaultFramebuffer, 1u);
        return false;
    }

    LiveFramebufferAttachment liveColor = {};
    LiveFramebufferAttachment liveDepth = {};
    const bool colorQueried = QueryLiveFramebufferAttachment(GL_COLOR_ATTACHMENT0, &liveColor);
    bool depthQueried = QueryLiveFramebufferAttachment(GL_DEPTH_ATTACHMENT, &liveDepth);
    if (!depthQueried)
        depthQueried = QueryLiveFramebufferAttachment(GL_DEPTH_STENCIL_ATTACHMENT, &liveDepth);
    g_sceneViewportLastColorType = liveColor.objectType;
    g_sceneViewportLastColorObject = liveColor.object;
    g_sceneViewportLastColorWidth = liveColor.width;
    g_sceneViewportLastColorHeight = liveColor.height;
    g_sceneViewportLastColorFormat = liveColor.format;
    g_sceneViewportLastDepthType = liveDepth.objectType;
    g_sceneViewportLastDepthObject = liveDepth.object;
    g_sceneViewportLastDepthWidth = liveDepth.width;
    g_sceneViewportLastDepthHeight = liveDepth.height;
    g_sceneViewportLastDepthFormat = liveDepth.format;

    if (!colorQueried || !depthQueried ||
        !IsMatchingRenderWareSceneFramebuffer(liveColor, liveDepth,
            targetInfo->width, targetInfo->height)) {
        __sync_fetch_and_add(&g_sceneViewportAttachmentMismatch, 1u);
        __sync_fetch_and_add(&g_sceneViewportLiveQueryFailure, 1u);
        return false;
    }
    __sync_fetch_and_add(&g_sceneViewportAttachmentMatches, 1u);
    __sync_fetch_and_add(&g_sceneViewportLiveQuerySuccess, 1u);

    g_sceneCandidateRwTarget = selectedTarget;
    g_sceneCandidateFbo = (GLuint)drawFbo;
    g_sceneCandidateContext = context;
    __sync_fetch_and_add(&g_sceneViewportBeginAttempts, 1u);
    const bool started = BeginSceneResolutionRedirectForRenderTarget(
        GL_FRAMEBUFFER, (GLuint)drawFbo, (int)targetInfo->width,
        (int)targetInfo->height);
    if (started) __sync_fetch_and_add(&g_sceneViewportBeginSuccess, 1u);
    return started;
}

SDECL_HOOK(void, GlViewport, GLint x, GLint y, GLsizei width, GLsizei height)
{
    if (g_sceneInternalGl) { GlViewport(x, y, width, height); return; }
    if (g_sceneRedirectActive && g_sceneRedirectTargetBound) {
        const float sx = (float)g_sceneFrame.lowWidth / (float)g_sceneFrame.width;
        const float sy = (float)g_sceneFrame.lowHeight / (float)g_sceneFrame.height;
        x = (GLint)(x * sx + 0.5f); y = (GLint)(y * sy + 0.5f);
        width = (GLsizei)(width * sx + 0.5f);
        height = (GLsizei)(height * sy + 0.5f);
    }
    if (!g_captureRenderDiagnostics) {
        GlViewport(x, y, width, height);
        TryBeginSceneResolutionRedirectFromViewport(x, y, width, height);
        return;
    }
    uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    GlViewport(x,y,width,height);
    g_currentViewport[0]=x; g_currentViewport[1]=y;
    g_currentViewport[2]=width; g_currentViewport[3]=height;
    RecordRenderEvent(caller, 2, 0, 0, 0);
    ++g_viewportCalls;
    RecordRenderCallsite(caller, 2, (GLenum)g_currentDrawFbo,
        g_currentDrawFbo, g_currentViewport);
    if (g_threadActiveCamera) {
        ++g_cameraViewportChanges;
        if (g_threadActiveCameraSession) {
            ++g_threadActiveCameraSession->lastViewports;
            memcpy(g_threadActiveCameraSession->lastViewport, g_currentViewport,
                   sizeof(g_threadActiveCameraSession->lastViewport));
        }
    }
    TryBeginSceneResolutionRedirectFromViewport(x, y, width, height);
}
SDECL_HOOK(void, GlActiveTexture, GLenum texture)
{
    if (!g_captureRenderDiagnostics) { GlActiveTexture(texture); return; }
    GlActiveTexture(texture);
    g_activeTextureUnit=texture;
    ++g_activeTextureCalls;
}

SDECL_HOOK(void, GlBindTexture, GLenum target, GLuint texture)
{
    if (!g_captureRenderDiagnostics) { GlBindTexture(target, texture); return; }
    GlBindTexture(target,texture);
    ++g_bindTextureCalls;
    if(target==GL_TEXTURE_2D && g_activeTextureUnit>=GL_TEXTURE0 &&
       g_activeTextureUnit<GL_TEXTURE0+8) {
        g_boundTexture2D[g_activeTextureUnit-GL_TEXTURE0]=texture;
        // GLES does not expose glGetTexLevelParameteriv in the NDK GLES API.
        // Dimensions are recorded by the glTexImage2D/glTexStorage2D hooks.
        // Textures first observed after allocation remain explicitly unresolved.
        if(texture) {
            TextureInfo* info=FindTexture(texture,true);
            if(info && (info->width<=0 || info->height<=0)) {
                ++g_textureMetadataQueries;
                ++g_textureMetadataMisses;
            }
        }
    }
}

SDECL_HOOK(void, GlDeleteTextures, GLsizei count, const GLuint* textures)
{
    if (!g_captureRenderDiagnostics) { GlDeleteTextures(count, textures); return; }
    GlDeleteTextures(count,textures);
    ++g_deleteTextureCalls;
    if(!textures || count<=0) return;
    for(GLsizei i=0;i<count;++i) {
        for(unsigned int unit=0;unit<8;++unit)
            if(g_boundTexture2D[unit]==textures[i]) g_boundTexture2D[unit]=0;
        TextureInfo* info=FindTexture(textures[i],false);
        if(info) info->used=false;
    }
}

SDECL_HOOK(void, GlClear, GLbitfield mask)
{
    if (g_sceneInternalGl) { GlClear(mask); return; }
    if (!g_captureRenderDiagnostics) { GlClear(mask); return; }
    GlClear(mask);
    ++g_clearCalls;
    if (g_threadActiveCamera) {
        ++g_cameraClearCalls;
        if (g_threadActiveCameraSession) ++g_threadActiveCameraSession->lastClears;
    }
    g_lastClearMask=mask;
    RecordRenderEvent((uintptr_t)__builtin_return_address(0), 3, 0, 0, mask);
}

SDECL_HOOK(void, GlScissor, GLint x, GLint y, GLsizei width, GLsizei height)
{
    if (g_sceneInternalGl) { GlScissor(x, y, width, height); return; }
    if (g_sceneRedirectActive && g_sceneRedirectTargetBound) {
        const float sx = (float)g_sceneFrame.lowWidth / (float)g_sceneFrame.width;
        const float sy = (float)g_sceneFrame.lowHeight / (float)g_sceneFrame.height;
        x = (GLint)(x * sx + 0.5f); y = (GLint)(y * sy + 0.5f);
        width = (GLsizei)(width * sx + 0.5f);
        height = (GLsizei)(height * sy + 0.5f);
    }
    if (!g_captureRenderDiagnostics) { GlScissor(x, y, width, height); return; }
    GlScissor(x,y,width,height);
    ++g_scissorCalls;
    g_lastScissor[0]=x; g_lastScissor[1]=y;
    g_lastScissor[2]=width; g_lastScissor[3]=height;
}

SDECL_HOOK(void, GlUseProgram, GLuint program)
{
    if (!g_captureRenderDiagnostics) { GlUseProgram(program); return; }
    GlUseProgram(program);
    g_currentProgram=program;
}

SDECL_HOOK(void, GlDrawArrays, GLenum mode, GLint first, GLsizei count)
{
    if (g_sceneInternalGl) { GlDrawArrays(mode, first, count); return; }
    if (!g_captureRenderDiagnostics) { GlDrawArrays(mode, first, count); return; }
    uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    GlDrawArrays(mode, first, count);
    ++g_drawArraysCalls;
    RecordCaller((void*)caller);
    RecordDrawTarget(mode, count, caller);
    RecordRenderEvent(caller, 4, mode, count, 0);
}
SDECL_HOOK(void, GlDrawElements, GLenum mode, GLsizei count, GLenum type, const void* indices)
{
    if (g_sceneInternalGl) { GlDrawElements(mode, count, type, indices); return; }
    if (!g_captureRenderDiagnostics) { GlDrawElements(mode, count, type, indices); return; }
    uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    GlDrawElements(mode, count, type, indices);
    ++g_drawElementsCalls;
    RecordCaller((void*)caller);
    RecordDrawTarget(mode, count, caller);
    RecordRenderEvent(caller, 4, mode, count, 0);
}


static void RecordRenderTargetCreate(void* object, unsigned int width,
    unsigned int height, int colorType, uintptr_t auxiliary, bool externalDepth)
{
    if (!object) return;
    RenderTargetInfo* empty = NULL;
    for (unsigned int i = 0; i < kRenderTargetCapacity; ++i) {
        RenderTargetInfo& info = g_renderTargets[i];
        if (info.used && info.object == (uintptr_t)object) {
            info.width = width; info.height = height; info.colorType = colorType;
            info.auxiliary = auxiliary; info.externalDepth = externalDepth;
            __sync_fetch_and_add(&g_renderTargetMetadataUpdated, 1u);
            return;
        }
        if (!info.used && !empty) empty = &info;
    }
    if (empty) {
        empty->object = (uintptr_t)object; empty->width = width; empty->height = height;
        empty->colorType = colorType; empty->auxiliary = auxiliary;
        empty->externalDepth = externalDepth; empty->used = true;
        __sync_fetch_and_add(&g_renderTargetMetadataRecorded, 1u);
    } else {
        __sync_fetch_and_add(&g_renderTargetMetadataOverflow, 1u);
    }
}

// Both Create overloads are static factories returning the RQRenderTarget
// object later passed as `this` to Select. Recording their dimensions lets us
// identify the actual scene target without dereferencing unknown game memory.
SDECL_HOOK(void*, RqRenderTargetCreate, unsigned int width, unsigned int height,
    int colorType, int depthType)
{
    void* result = RqRenderTargetCreate(width, height, colorType, depthType);
    if (g_captureRenderDiagnostics) ++g_renderTargetCreateCalls;
    // Keep runtime target metadata alive after the one-shot diagnostic snapshot;
    // the redirect must continue to identify objects created later in gameplay.
    RecordRenderTargetCreate(result, width, height, colorType,
        (uintptr_t)(unsigned int)depthType, false);
    return result;
}

SDECL_HOOK(void*, RqRenderTargetCreateWithDepth, unsigned int width, unsigned int height,
    int colorType, void* depthTarget)
{
    void* result = RqRenderTargetCreateWithDepth(width, height, colorType, depthTarget);
    if (g_captureRenderDiagnostics) ++g_renderTargetCreateWithDepthCalls;
    RecordRenderTargetCreate(result, width, height, colorType,
        (uintptr_t)depthTarget, true);
    return result;
}

struct RenderTargetSelectContextEvent {
    unsigned int ready;
    uintptr_t selectedTarget;
    uintptr_t previousTarget;
    bool force;
    SceneBoundarySnapshot entry, exit;
};
static const unsigned int kRenderTargetSelectContextCapacity = 256;
static RenderTargetSelectContextEvent g_renderTargetSelectContextEvents[kRenderTargetSelectContextCapacity] = {};
static volatile unsigned int g_renderTargetSelectContextReserved = 0;

// Keep the newest transitions, not just the first events during startup.
// eglSwapBuffers writes the snapshot after gameplay; a ring buffer ensures
// the recorded EGL/FBO boundary data still represents that later window.
static void SaveRenderTargetSelectContextEvent(uintptr_t selectedTarget,
    uintptr_t previousTarget, bool force,
    const SceneBoundarySnapshot& entry, const SceneBoundarySnapshot& exit)
{
    const unsigned int sequence = __sync_fetch_and_add(&g_renderTargetSelectContextReserved, 1u);
    const unsigned int index = sequence % kRenderTargetSelectContextCapacity;
    RenderTargetSelectContextEvent& slot = g_renderTargetSelectContextEvents[index];
    __atomic_store_n(&slot.ready, 0u, __ATOMIC_RELAXED);
    slot.selectedTarget = selectedTarget;
    slot.previousTarget = previousTarget;
    slot.force = force;
    slot.entry = entry;
    slot.exit = exit;
    __atomic_store_n(&slot.ready, sequence + 1u, __ATOMIC_RELEASE);
}

// RenderQueue dispatches rqTargetSelect on its dedicated GL thread. The
// command payload starts with the exact RQRenderTarget pointer, synchronizing
// target identity with the FBO bind/viewport operations that follow.
SDECL_HOOK(void, RqCommandTargetSelect, char** queueData)
{
    void* target = NULL;
    if (queueData && *queueData)
        memcpy(&target, *queueData, sizeof(target));
    g_renderThreadCurrentRwTarget = (uintptr_t)target;
    g_renderThreadTargetKnown = true;
    RecordRenderQueueCommandEvent(1u,(uintptr_t)target,(uintptr_t)__builtin_return_address(0));
    __sync_fetch_and_add(&g_renderThreadTargetSelectCommandCalls, 1u);
    __atomic_store_n(&g_renderThreadLastSelectedTarget, (uintptr_t)target, __ATOMIC_RELAXED);
    RqCommandTargetSelect(queueData);
}

// Passive consumer-side command trace. No queue data or game state is modified.
SDECL_HOOK(char*, RenderQueueProcessCommand, void* self, char* cursor)
{
    __sync_fetch_and_add(&g_renderQueueProcessCommandEntryCalls, 1u);
    if (!g_captureRenderDiagnostics)
        return RenderQueueProcessCommand(self, cursor);
    unsigned int header = 0;
    if (cursor) memcpy(&header, cursor, sizeof(header));
    const uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    const unsigned long long timestampNs = GetMonotonicTimestampNs();
    char* next = RenderQueueProcessCommand(self, cursor);
    RecordRenderQueueDispatch(self, cursor, header, next, caller, timestampNs);
    return next;
}

 // ELF inspection identifies GraphicsThread(void*) as the actual GL consumer
 // containing the observed rqTargetSelect callsite (+0x1D22C1). ProcessCommand
 // is only 0x1A bytes and has no runtime entries on the device, so trace the
 // owning thread boundary directly without changing queue data.
SDECL_HOOK(void*, GraphicsThread, void* argument)
{
    __sync_fetch_and_add(&g_graphicsThreadEntryCalls, 1u);
    __atomic_store_n(&g_graphicsThreadEntryTid, (unsigned int)syscall(__NR_gettid), __ATOMIC_RELAXED);
    __atomic_store_n(&g_graphicsThreadEntryContext, (uintptr_t)eglGetCurrentContext(), __ATOMIC_RELAXED);
    __atomic_store_n(&g_graphicsThreadEntrySurface, (uintptr_t)eglGetCurrentSurface(EGL_DRAW), __ATOMIC_RELAXED);
    __atomic_store_n(&g_graphicsThreadEntryCaller, (uintptr_t)__builtin_return_address(0), __ATOMIC_RELAXED);
    void* result = GraphicsThread(argument);
    __atomic_store_n(&g_graphicsThreadExitTid, (unsigned int)syscall(__NR_gettid), __ATOMIC_RELAXED);
    __atomic_store_n(&g_graphicsThreadExitContext, (uintptr_t)eglGetCurrentContext(), __ATOMIC_RELAXED);
    __atomic_store_n(&g_graphicsThreadExitSurface, (uintptr_t)eglGetCurrentSurface(EGL_DRAW), __ATOMIC_RELAXED);
    __atomic_store_n(&g_graphicsThreadExitCaller, (uintptr_t)__builtin_return_address(0), __ATOMIC_RELAXED);
    __sync_fetch_and_add(&g_graphicsThreadExitCalls, 1u);
    return result;
}

// ABI verified against the matching RenderWare SDK header: Select is STATIC, with
// signature Select(RQRenderTarget* toSelect, bool force). ARM32 uses r0=target,
// r1=force; there is no implicit this pointer.
SDECL_HOOK(void, EmuSetAltRenderTarget, int width, int height)
{
    EmuSetAltRenderTarget(width, height);
    __sync_fetch_and_add(&g_altSetCalls, 1u);
    g_altLastWidth = width; g_altLastHeight = height;
    g_altBackTargetAfterSet = ReadAltBackTargetGlobal();
    g_altLastNoRenderTarget = ReadAltNoRenderTargetGlobal();
}

SDECL_HOOK(void, EmuBindAltRenderTarget)
{
    EmuBindAltRenderTarget();
    __sync_fetch_and_add(&g_altBindCalls, 1u);
    g_altBackTargetAfterBind = ReadAltBackTargetGlobal();
    g_altLastNoRenderTarget = ReadAltNoRenderTargetGlobal();
}

SDECL_HOOK(void, EmuFlushAltRenderTarget)
{
    EmuFlushAltRenderTarget();
    __sync_fetch_and_add(&g_altFlushCalls, 1u);
    g_altBackTargetAfterFlush = ReadAltBackTargetGlobal();
    g_altLastNoRenderTarget = ReadAltNoRenderTargetGlobal();
}

SDECL_HOOK(void, EmuSwapAltRenderTarget)
{
    EmuSwapAltRenderTarget();
    __sync_fetch_and_add(&g_altSwapCalls, 1u);
    g_altBackTargetAfterSwap = ReadAltBackTargetGlobal();
    g_altLastNoRenderTarget = ReadAltNoRenderTargetGlobal();
}

SDECL_HOOK(int, EmuIsAltRenderTarget)
{
    const int result = EmuIsAltRenderTarget();
    __sync_fetch_and_add(&g_altIsCalls, 1u);
    if (result) __sync_fetch_and_add(&g_altIsTrueCalls, 1u);
    else __sync_fetch_and_add(&g_altIsFalseCalls, 1u);
    return result;
}

SDECL_HOOK(GLboolean, EmuIsAltDrawing)
{
    const GLboolean result = EmuIsAltDrawing();
    __sync_fetch_and_add(&g_altDrawingCalls, 1u);
    if (result) __sync_fetch_and_add(&g_altDrawingTrueCalls, 1u);
    else __sync_fetch_and_add(&g_altDrawingFalseCalls, 1u);
    return result;
}

SDECL_HOOK(void, RqRenderTargetSelect, void* target, bool force)
{
    const uintptr_t previousTarget = g_currentRwTarget;
    const uintptr_t previousInProgress = g_rqSelectInProgressTarget;
    // Finalize the main scene only when RenderWare changes logical targets.
    // Temporary framebuffer operations inside the same camera pass are allowed
    // to run natively and the scene redirect resumes when the main target returns.
    if (g_sceneRedirectActive &&
        (uintptr_t)target != g_sceneCandidateRwTarget &&
        eglGetCurrentContext() == g_sceneFrame.context) {
        EndSceneResolutionRedirect();
    }
    g_rqSelectInProgressTarget = (uintptr_t)target;
    if (!g_captureRenderDiagnostics) {
        RqRenderTargetSelect(target, force);
        g_rqSelectInProgressTarget = previousInProgress;
        g_lastRwTargetSelected = (uintptr_t)target;
        g_currentRwTarget = (uintptr_t)target;
        g_lastRwTargetForce = force;
        return;
    }
    uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    const bool captureContext = target != NULL || previousTarget != 0;
    SceneBoundarySnapshot selectEntry = {};
    SceneBoundarySnapshot selectExit = {};
    if (captureContext) CaptureSceneBoundarySnapshot(&selectEntry);
    RqRenderTargetSelect(target, force);
    g_rqSelectInProgressTarget = previousInProgress;
    if (captureContext) {
        CaptureSceneBoundarySnapshot(&selectExit);
        SaveRenderTargetSelectContextEvent((uintptr_t)target, previousTarget,
            force, selectEntry, selectExit);
    }
    ++g_rqSelectCalls;
    if (g_rqSelectCalls == 1) {
        g_rqSelectFirstTarget = (uintptr_t)target;
        g_rqSelectFirstForce = force;
    }
    if (target) ++g_rqSelectNonNullTargetCalls;
    else ++g_rqSelectNullTargetCalls;

    Dl_info callerInfo = {};
    const char* module = "unknown";
    uintptr_t offset = 0;
    if (caller && dladdr((void*)caller, &callerInfo) != 0 && callerInfo.dli_fname) {
        module = strrchr(callerInfo.dli_fname, '/');
        module = module ? module + 1 : callerInfo.dli_fname;
        if (callerInfo.dli_fbase) offset = caller - (uintptr_t)callerInfo.dli_fbase;
    }
    RqSelectCallsiteInfo* empty = NULL;
    for (unsigned int i = 0; i < 32; ++i) {
        RqSelectCallsiteInfo& entry = g_rqSelectCallsites[i];
        if (entry.used && entry.caller == caller && entry.target == (uintptr_t)target && entry.force == force) {
            ++entry.calls;
            empty = NULL;
            break;
        }
        if (!entry.used && !empty) empty = &entry;
    }
    if (empty) {
        empty->used = true;
        empty->caller = caller;
        empty->offset = offset;
        empty->target = (uintptr_t)target;
        empty->force = force;
        empty->calls = 1;
        snprintf(empty->module, sizeof(empty->module), "%s", module);
    }

    // A null target is a valid deselection path; it is not automatically an ABI error.
    g_lastRwTargetSelected = (uintptr_t)target;
    g_currentRwTarget = (uintptr_t)target;
    g_lastRwTargetForce = force;
    if (g_threadActiveCameraSession) {
        CameraSessionInfo& camera = *g_threadActiveCameraSession;
        ++camera.rwTargetSelects;
        if (!camera.firstRwTarget) camera.firstRwTarget = (uintptr_t)target;
        camera.lastRwTarget = (uintptr_t)target;
    }
    for (unsigned int i = 0; i < kRenderTargetCapacity; ++i) {
        RenderTargetInfo& info = g_renderTargets[i];
        if (info.used && info.object == (uintptr_t)target) {
            ++info.selectCalls;
            if (force) ++info.forceSelectCalls;
            break;
        }
    }
}

// The public camera wrappers are 4-byte stubs in this binary.
// Trace the actual GLES camera boundary: this, camera, flags.
SDECL_HOOK(int, RwOpenGLCameraBeginUpdate, void* self, void* camera, int flags)
{
    int result = RwOpenGLCameraBeginUpdate(self, camera, flags);
    RecordRenderQueueCommandEvent(2u,(uintptr_t)camera,(uintptr_t)__builtin_return_address(0));
    __atomic_store_n(&g_activeCamera, (uintptr_t)camera, __ATOMIC_RELEASE);
    g_threadActiveCamera = (uintptr_t)camera;
    if (!g_captureRenderDiagnostics) return result;
    ++g_cameraBeginCalls;
    g_lastCameraBegin = (uintptr_t)camera;
    g_threadActiveCameraSession = FindCameraSession((uintptr_t)camera, true);
    if (g_threadActiveCameraSession) {
        g_threadActiveCameraSession->lastDraws = 0;
        g_threadActiveCameraSession->lastClears = 0;
        g_threadActiveCameraSession->lastViewports = 0;
        g_threadActiveCameraSession->hasFirstDraw = false;
        g_threadActiveCameraSession->beginFbo = 0;
        g_threadActiveCameraSession->endFbo = 0;
        g_threadActiveCameraSession->beginRwTarget = g_currentRwTarget;
        g_threadActiveCameraSession->endRwTarget = 0;
        g_threadActiveCameraSession->firstRwTarget = 0;
        g_threadActiveCameraSession->lastRwTarget = 0;
        g_threadActiveCameraSession->rwTargetSelects = 0;
        memset(g_threadActiveCameraSession->firstViewport, 0, sizeof(g_threadActiveCameraSession->firstViewport));
        memset(g_threadActiveCameraSession->lastViewport, 0, sizeof(g_threadActiveCameraSession->lastViewport));
    }
    CameraBoundarySnapshot snapshot = {};
    CaptureCameraBoundarySnapshot(&snapshot, g_cameraBeginViewport);
    g_cameraBeginFbo = snapshot.drawFbo;
    if (g_threadActiveCameraSession) {
        g_threadActiveCameraSession->beginFbo = snapshot.drawFbo;
        g_threadActiveCameraSession->beginSnapshot = snapshot;
    }
    return result;
}

SDECL_HOOK(int, RwOpenGLCameraEndUpdate, void* self, void* camera, int flags)
{
    if (!g_captureRenderDiagnostics) {
        int result = RwOpenGLCameraEndUpdate(self, camera, flags);
        uintptr_t expected = (uintptr_t)camera;
        __atomic_compare_exchange_n(&g_activeCamera, &expected, (uintptr_t)0,
                false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
        if (g_threadActiveCamera == (uintptr_t)camera) g_threadActiveCamera = 0;
        g_threadActiveCameraSession = NULL;
        return result;
    }
    CameraBoundarySnapshot snapshot = {};
    CaptureCameraBoundarySnapshot(&snapshot, g_cameraEndViewportBefore);
    g_cameraEndFboBefore = snapshot.drawFbo;
    if (g_threadActiveCameraSession && g_threadActiveCameraSession->camera == (uintptr_t)camera) {
        CameraSessionInfo& c = *g_threadActiveCameraSession;
        c.endFbo = snapshot.drawFbo;
        c.endSnapshot = snapshot;
        c.endRwTarget = g_currentRwTarget;
        ++c.sessions;
        if (c.lastDraws) ++c.sessionsWithDraws;
        else ++c.sessionsWithoutDraws;
    }
    int result = RwOpenGLCameraEndUpdate(self, camera, flags);
    RecordRenderQueueCommandEvent(3u,(uintptr_t)camera,(uintptr_t)__builtin_return_address(0));
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
        GLint fboAfter = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fboAfter);
        glGetIntegerv(GL_VIEWPORT, g_cameraEndViewportAfter);
        g_cameraEndFboAfter = (GLuint)fboAfter;
    }
    ++g_cameraEndCalls;
    g_lastCameraEnd = (uintptr_t)camera;
    uintptr_t expected = (uintptr_t)camera;
    __atomic_compare_exchange_n(&g_activeCamera, &expected, (uintptr_t)0,
            false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    if (g_threadActiveCamera == (uintptr_t)camera) g_threadActiveCamera = 0;
    g_threadActiveCameraSession = NULL;
    return result;
}

// Viewport is a static method in this binary: x, y, width, height.
SDECL_HOOK(void, RenderSceneBoundary, bool draw)
{
    const bool capture = __atomic_load_n(&g_sceneBoundaryReserved, __ATOMIC_RELAXED) < kSceneBoundaryCapacity;
    SceneBoundaryEvent event = {};
    if (capture) {
        event.kind = 1;
        event.flag = draw ? 1 : 0;
        CaptureSceneBoundarySnapshot(&event.entry);
    }

    // Camera boundary callbacks are telemetry only. Scene redirection is
    // exclusively driven by validated GL-thread RenderWare target/FBO evidence.
    RenderSceneBoundary(draw);

    if (capture) {
        CaptureSceneBoundarySnapshot(&event.exit);
        SaveSceneBoundaryEvent(event);
    }
}

SDECL_HOOK(void*, NewTileRendererBoundary, void* camera, int tileX, int tileY, void* userData)
{
    if (__atomic_load_n(&g_sceneBoundaryReserved, __ATOMIC_RELAXED) >= kSceneBoundaryCapacity)
        return NewTileRendererBoundary(camera, tileX, tileY, userData);

    SceneBoundaryEvent event = {};
    event.kind = 2;
    event.camera = (uintptr_t)camera;
    event.tileX = tileX;
    event.tileY = tileY;
    CaptureSceneBoundarySnapshot(&event.entry);
    void* result = NewTileRendererBoundary(camera, tileX, tileY, userData);
    CaptureSceneBoundarySnapshot(&event.exit);
    SaveSceneBoundaryEvent(event);
    return result;
}

SDECL_HOOK(void, RqRenderTargetViewport, int x, int y,
    unsigned int width, unsigned int height)
{
    if (!g_captureRenderDiagnostics) { RqRenderTargetViewport(x, y, width, height); return; }
    RqRenderTargetViewport(x, y, width, height);
    ++g_rqViewportCalls;
    g_rqLastViewportX = x;
    g_rqLastViewportY = y;
    g_rqLastViewportW = width;
    g_rqLastViewportH = height;
}

static void RecordCaller(void* address)
{
    Dl_info info = {};
    if (address && dladdr(address, &info) != 0 && info.dli_fname) {
        snprintf(g_lastCaller, sizeof(g_lastCaller), "%s", info.dli_fname);
        if (strstr(info.dli_fname, "libGTASA.so")) ++g_callsFromGTASA;
        else ++g_callsFromOther;
    } else {
        snprintf(g_lastCaller, sizeof(g_lastCaller), "unknown");
        ++g_callsUnknown;
    }
}

static TextureInfo* FindTexture(GLuint id, bool create)
{
    if (!id) return NULL;
    TextureInfo* empty = NULL;
    for (unsigned int i=0; i<1024; ++i) {
        if (g_textures[i].used && g_textures[i].id == id) return &g_textures[i];
        if (!g_textures[i].used && !empty) empty = &g_textures[i];
    }
    if (create && empty) { memset(empty,0,sizeof(*empty)); empty->used=true; empty->id=id; return empty; }
    return NULL;
}
static FramebufferInfo* FindFramebuffer(GLuint id, bool create)
{
    if (!id) return NULL;
    FramebufferInfo* empty = NULL;
    for (unsigned int i=0; i<128; ++i) {
        if (g_framebuffers[i].used && g_framebuffers[i].id == id) return &g_framebuffers[i];
        if (!g_framebuffers[i].used && !empty) empty = &g_framebuffers[i];
    }
    if (create && empty) {
        memset(empty, 0, sizeof(*empty));
        empty->used = true; empty->id = id;
        return empty;
    }
    return NULL;
}
static void RecordFramebufferGeneration(GLuint id, uintptr_t caller)
{
    FramebufferInfo* info = FindFramebuffer(id, true);
    if (!info) return;
    info->generationCaller = caller;
    Dl_info moduleInfo = {};
    if (dladdr((void*)caller, &moduleInfo) != 0 && moduleInfo.dli_fname) {
        const char* name = strrchr(moduleInfo.dli_fname, '/');
        name = name ? name + 1 : moduleInfo.dli_fname;
        snprintf(info->generationModule, sizeof(info->generationModule), "%s", name);
        if (moduleInfo.dli_fbase)
            info->generationOffset = caller - (uintptr_t)moduleInfo.dli_fbase;
    }
}
SDECL_HOOK(void, GlGenFramebuffers, GLsizei count, GLuint* framebuffers)
{
    if (!g_captureRenderDiagnostics) { GlGenFramebuffers(count, framebuffers); return; }
    const uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    GlGenFramebuffers(count, framebuffers);
    ++g_framebufferGenCalls;
    if (!framebuffers || count <= 0) return;
    for (GLsizei i=0; i<count; ++i) RecordFramebufferGeneration(framebuffers[i], caller);
}

SDECL_HOOK(void, GlDeleteFramebuffers, GLsizei count, const GLuint* framebuffers)
{
    if (!g_captureRenderDiagnostics) { GlDeleteFramebuffers(count, framebuffers); return; }
    GlDeleteFramebuffers(count, framebuffers);
    if (!framebuffers || count <= 0) return;
    for (GLsizei n = 0; n < count; ++n) {
        const GLuint id = framebuffers[n];
        for (unsigned int i = 0; i < 128; ++i) {
            if (g_framebuffers[i].used && g_framebuffers[i].id == id)
                memset(&g_framebuffers[i], 0, sizeof(g_framebuffers[i]));
        }
        for (unsigned int i = 0; i < 128; ++i) {
            if (g_attachments[i].used && g_attachments[i].fbo == id)
                memset(&g_attachments[i], 0, sizeof(g_attachments[i]));
        }
    }
}

static RenderbufferInfo* FindRenderbuffer(GLuint id, bool create)
{
    if (!id) return NULL;
    RenderbufferInfo* empty = NULL;
    for (unsigned int i=0; i<64; ++i) {
        if (g_renderbuffers[i].used && g_renderbuffers[i].id == id) return &g_renderbuffers[i];
        if (!g_renderbuffers[i].used && !empty) empty = &g_renderbuffers[i];
    }
    if (create && empty) { empty->used=true; empty->id=id; return empty; }
    return NULL;
}
static void SaveAttachment(GLuint fbo, GLenum attachment, GLuint object, GLenum type)
{
    AttachmentInfo* empty = NULL;
    for (unsigned int i=0; i<128; ++i) {
        if (g_attachments[i].used && g_attachments[i].fbo==fbo &&
            g_attachments[i].attachment==attachment && g_attachments[i].objectType==type) {
            g_attachments[i].object=object; return;
        }
        if (!g_attachments[i].used && !empty) empty=&g_attachments[i];
    }
    if (empty) { empty->used=true; empty->fbo=fbo; empty->attachment=attachment;
        empty->object=object; empty->objectType=type; }
}

SDECL_HOOK(void, GlTexImage2D, GLenum target, GLint level, GLint internalformat,
    GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels)
{
    if (!g_captureRenderDiagnostics) { GlTexImage2D(target, level, internalformat, width, height, border, format, type, pixels); return; }
    uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    RecordCaller((void*)caller);
    GlTexImage2D(target, level, internalformat, width, height, border, format, type, pixels);
    ++g_texImageCalls;
    if (target == GL_TEXTURE_2D) {
        GLint bound=0; glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        TextureInfo* t=FindTexture((GLuint)bound, true);
        if (t) {
            t->width=width; t->height=height; t->format=(GLenum)internalformat;
            if (!t->firstAllocationCaller) {
                t->firstAllocationCaller=caller;
                Dl_info allocationInfo = {};
                if (dladdr((void*)caller, &allocationInfo) != 0 && allocationInfo.dli_fname) {
                    const char* moduleName = strrchr(allocationInfo.dli_fname, '/');
                    moduleName = moduleName ? moduleName + 1 : allocationInfo.dli_fname;
                    snprintf(t->allocationModule, sizeof(t->allocationModule), "%s", moduleName);
                    if (allocationInfo.dli_fbase)
                        t->allocationModuleOffset = caller - (uintptr_t)allocationInfo.dli_fbase;
                }
            }
            t->lastAllocationCaller=caller;
        }
        g_lastTexture=(GLuint)bound;
    }
}
SDECL_HOOK(void, GlTexStorage2D, GLenum target, GLsizei levels, GLenum internalformat,
    GLsizei width, GLsizei height)
{
    if (!g_captureRenderDiagnostics) { GlTexStorage2D(target, levels, internalformat, width, height); return; }
    uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    RecordCaller((void*)caller);
    GlTexStorage2D(target, levels, internalformat, width, height);
    ++g_texStorageCalls;
    if (target == GL_TEXTURE_2D) {
        GLint bound=0; glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        TextureInfo* t=FindTexture((GLuint)bound, true);
        if (t) {
            t->width=width; t->height=height; t->format=internalformat;
            if (!t->firstAllocationCaller) t->firstAllocationCaller=caller;
            t->lastAllocationCaller=caller;
        }
        g_lastTexture=(GLuint)bound;
    }
}
SDECL_HOOK(void, GlFramebufferTexture2D, GLenum target, GLenum attachment,
    GLenum textarget, GLuint texture, GLint level)
{
    if (!g_captureRenderDiagnostics) { GlFramebufferTexture2D(target, attachment, textarget, texture, level); return; }
    RecordCaller(__builtin_return_address(0));
    GlFramebufferTexture2D(target, attachment, textarget, texture, level);
    ++g_fboTextureAttachCalls;
    GLint fbo=0; glGetIntegerv(target==GL_DRAW_FRAMEBUFFER ? GL_DRAW_FRAMEBUFFER_BINDING : GL_FRAMEBUFFER_BINDING, &fbo);
    SaveAttachment((GLuint)fbo, attachment, texture, GL_TEXTURE);
    g_lastFbo=(GLuint)fbo;
}
SDECL_HOOK(void, GlRenderbufferStorage, GLenum target, GLenum internalformat,
    GLsizei width, GLsizei height)
{
    if (!g_captureRenderDiagnostics) { GlRenderbufferStorage(target, internalformat, width, height); return; }
    RecordCaller(__builtin_return_address(0));
    GlRenderbufferStorage(target, internalformat, width, height);
    ++g_renderbufferStorageCalls;
    GLint rb=0; glGetIntegerv(GL_RENDERBUFFER_BINDING, &rb);
    RenderbufferInfo* r=FindRenderbuffer((GLuint)rb, true);
    if (r) { r->width=width; r->height=height; r->format=internalformat; }
    g_lastRenderbuffer=(GLuint)rb;
}
SDECL_HOOK(void, GlFramebufferRenderbuffer, GLenum target, GLenum attachment,
    GLenum renderbuffertarget, GLuint renderbuffer)
{
    if (!g_captureRenderDiagnostics) { GlFramebufferRenderbuffer(target, attachment, renderbuffertarget, renderbuffer); return; }
    RecordCaller(__builtin_return_address(0));
    GlFramebufferRenderbuffer(target, attachment, renderbuffertarget, renderbuffer);
    ++g_fboRenderbufferAttachCalls;
    GLint fbo=0; glGetIntegerv(target==GL_DRAW_FRAMEBUFFER ? GL_DRAW_FRAMEBUFFER_BINDING : GL_FRAMEBUFFER_BINDING, &fbo);
    SaveAttachment((GLuint)fbo, attachment, renderbuffer, GL_RENDERBUFFER);
    g_lastFbo=(GLuint)fbo;
}
SDECL_HOOK(void, GlBlitFramebuffer, GLint sx0, GLint sy0, GLint sx1, GLint sy1,
    GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter)
{
    if (!g_captureRenderDiagnostics) { GlBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter); return; }
    const uintptr_t caller = (uintptr_t)__builtin_return_address(0);
    RecordCaller((void*)caller);
    RecordGameBlitTrace(caller, sx0, sy0, sx1, sy1,
        dx0, dy0, dx1, dy1, mask, filter);
    ++g_blitCalls;
    g_lastBlitSrc[0]=sx0; g_lastBlitSrc[1]=sy0; g_lastBlitSrc[2]=sx1; g_lastBlitSrc[3]=sy1;
    g_lastBlitDst[0]=dx0; g_lastBlitDst[1]=dy0; g_lastBlitDst[2]=dx1; g_lastBlitDst[3]=dy1;
    g_lastBlitMask=mask;
    GlBlitFramebuffer(sx0,sy0,sx1,sy1,dx0,dy0,dx1,dy1,mask,filter);
}

void InstallRenderTraceHooks(void* glHandle)
{
    if (!glHandle) return;

    // Seed passive state tracking from the live context. Hooks may be installed
    // after the game has already selected a non-zero texture unit or FBO.
    GLint active = GL_TEXTURE0, drawFbo = 0, readFbo = 0, viewport[4] = {}, program = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    g_currentDrawFbo = (GLuint)drawFbo;
    g_currentReadFbo = (GLuint)readFbo;
    g_currentProgram = (GLuint)program;
    memcpy(g_currentViewport, viewport, sizeof(viewport));
    for (unsigned int unit = 0; unit < 8; ++unit) {
        glActiveTexture(GL_TEXTURE0 + unit);
        GLint binding = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
        g_boundTexture2D[unit] = (GLuint)binding;
    }
    glActiveTexture((GLenum)active);
    g_activeTextureUnit = (GLenum)active;
    logger->Info("[GLES3.2] Trace state seeded: drawFBO=%d readFBO=%d viewport=%dx%d activeTexture=0x%X program=%d",
        drawFbo, readFbo, viewport[2], viewport[3], (unsigned int)active, program);

    HOOKSYM(GlGenFramebuffers, glHandle, "glGenFramebuffers");
    HOOKSYM(GlDeleteFramebuffers, glHandle, "glDeleteFramebuffers");
    HOOKSYM(GlBindFramebuffer, glHandle, "glBindFramebuffer");
    HOOKSYM(GlDrawArrays, glHandle, "glDrawArrays");
    HOOKSYM(GlDrawElements, glHandle, "glDrawElements");
    HOOKSYM(GlViewport, glHandle, "glViewport");
    HOOKSYM(GlActiveTexture, glHandle, "glActiveTexture");
    HOOKSYM(GlBindTexture, glHandle, "glBindTexture");
    HOOKSYM(GlDeleteTextures, glHandle, "glDeleteTextures");
    HOOKSYM(GlClear, glHandle, "glClear");
    HOOKSYM(GlScissor, glHandle, "glScissor");
    HOOKSYM(GlUseProgram, glHandle, "glUseProgram");
    HOOKSYM(GlTexImage2D, glHandle, "glTexImage2D");
    HOOKSYM(GlTexStorage2D, glHandle, "glTexStorage2D");
    HOOKSYM(GlFramebufferTexture2D, glHandle, "glFramebufferTexture2D");
    HOOKSYM(GlRenderbufferStorage, glHandle, "glRenderbufferStorage");
    HOOKSYM(GlFramebufferRenderbuffer, glHandle, "glFramebufferRenderbuffer");
    HOOKSYM(GlBlitFramebuffer, glHandle, "glBlitFramebuffer");
    logger->Info("[GLES3.2] Render trace hooks requested: FBO, viewport, texture units, clear/scissor, draws and allocations");
}

static void LogGameSymbol(const char* label, uintptr_t address)
{
    if (!address) {
        logger->Error("[AML FSR] libGTASA symbol %s: NOT FOUND", label);
        return;
    }
    Dl_info info = {};
    if (dladdr((void*)address, &info) != 0 && info.dli_fname && info.dli_fbase) {
        const uintptr_t base = (uintptr_t)info.dli_fbase;
        logger->Info("[AML FSR] libGTASA symbol %s: %s + 0x%X (absolute=%p)",
            label, info.dli_fname, (unsigned int)(address - base), (void*)address);
    } else {
        logger->Info("[AML FSR] libGTASA symbol %s: absolute=%p (module base unavailable)",
            label, (void*)address);
    }
}

void InstallRenderWareTraceHooks(void* gameHandle)
{
    if (!gameHandle) {
        logger->Error("[AML FSR] libGTASA handle unavailable; RenderWare trace skipped");
        return;
    }

    const char* altSetSymbol = "_Z22emu_SetAltRenderTargetii";
    const char* altBindSymbol = "_Z23emu_BindAltRenderTargetv";
    const char* altFlushSymbol = "_Z24emu_FlushAltRenderTargetv";
    const char* altSwapSymbol = "_Z23emu_SwapAltRenderTargetv";
    const char* altIsSymbol = "_Z21emu_IsAltRenderTargetv";
    const char* altDrawingSymbol = "_Z16emu_IsAltDrawingv";

    g_altSetSymbolAddress = aml->GetSym(gameHandle, altSetSymbol);
    g_altBindSymbolAddress = aml->GetSym(gameHandle, altBindSymbol);
    g_altFlushSymbolAddress = aml->GetSym(gameHandle, altFlushSymbol);
    g_altSwapSymbolAddress = aml->GetSym(gameHandle, altSwapSymbol);
    g_altIsSymbolAddress = aml->GetSym(gameHandle, altIsSymbol);
    g_altDrawingSymbolAddress = aml->GetSym(gameHandle, altDrawingSymbol);
    g_altRenderWidthGlobal = aml->GetSym(gameHandle, "renderWidth");
    g_altRenderHeightGlobal = aml->GetSym(gameHandle, "renderHeight");
    g_altFlushedGlobal = aml->GetSym(gameHandle, "flushedSinceSwap");
    g_altBackTargetGlobal = aml->GetSym(gameHandle, "backTarget");
    g_altNoRenderTargetGlobal = aml->GetSym(gameHandle, "NoRenderTarget");

    LogGameSymbol("emu_SetAltRenderTarget(int,int)", g_altSetSymbolAddress);
    LogGameSymbol("emu_BindAltRenderTarget()", g_altBindSymbolAddress);
    LogGameSymbol("emu_FlushAltRenderTarget()", g_altFlushSymbolAddress);
    LogGameSymbol("emu_SwapAltRenderTarget()", g_altSwapSymbolAddress);
    LogGameSymbol("emu_IsAltRenderTarget()", g_altIsSymbolAddress);
    LogGameSymbol("emu_IsAltDrawing()", g_altDrawingSymbolAddress);
    LogGameSymbol("renderWidth global", g_altRenderWidthGlobal);
    LogGameSymbol("renderHeight global", g_altRenderHeightGlobal);
    LogGameSymbol("flushedSinceSwap global", g_altFlushedGlobal);
    LogGameSymbol("backTarget global", g_altBackTargetGlobal);
    LogGameSymbol("NoRenderTarget global", g_altNoRenderTargetGlobal);

    if (g_altSetSymbolAddress) HOOKSYM(EmuSetAltRenderTarget, gameHandle, altSetSymbol);
    if (g_altBindSymbolAddress) HOOKSYM(EmuBindAltRenderTarget, gameHandle, altBindSymbol);
    if (g_altFlushSymbolAddress) HOOKSYM(EmuFlushAltRenderTarget, gameHandle, altFlushSymbol);
    if (g_altSwapSymbolAddress) HOOKSYM(EmuSwapAltRenderTarget, gameHandle, altSwapSymbol);
    if (g_altIsSymbolAddress) HOOKSYM(EmuIsAltRenderTarget, gameHandle, altIsSymbol);
    if (g_altDrawingSymbolAddress) HOOKSYM(EmuIsAltDrawing, gameHandle, altDrawingSymbol);

    const char* selectSymbol = "_ZN14RQRenderTarget6SelectEPS_b";
    const char* viewportSymbol = "_ZN14RQRenderTarget8ViewportEiijj";
    const char* cameraBeginSymbol = "_Z26_rwOpenGLCameraBeginUpdatePvS_i";
    const char* cameraEndSymbol = "_Z24_rwOpenGLCameraEndUpdatePvS_i";
    const char* renderSceneSymbol = "_Z11RenderSceneb";
    const char* tileRendererSymbol = "_Z17NewTileRendererCBP8RwCameraiiPv";

    uintptr_t selectAddress = aml->GetSym(gameHandle, selectSymbol);
    uintptr_t viewportAddress = aml->GetSym(gameHandle, viewportSymbol);
    uintptr_t cameraBeginAddress = aml->GetSym(gameHandle, cameraBeginSymbol);
    uintptr_t cameraEndAddress = aml->GetSym(gameHandle, cameraEndSymbol);
    uintptr_t renderSceneAddress = aml->GetSym(gameHandle, renderSceneSymbol);
    uintptr_t tileRendererAddress = aml->GetSym(gameHandle, tileRendererSymbol);

    LogGameSymbol("RQRenderTarget::Select", selectAddress);
    LogGameSymbol("RQRenderTarget::Viewport", viewportAddress);
    LogGameSymbol("_rwOpenGLCameraBeginUpdate", cameraBeginAddress);
    LogGameSymbol("_rwOpenGLCameraEndUpdate", cameraEndAddress);
    LogGameSymbol("RenderScene(bool)", renderSceneAddress);
    LogGameSymbol("NewTileRendererCB", tileRendererAddress);

    if (selectAddress) { HOOKSYM(RqRenderTargetSelect, gameHandle, selectSymbol); }
    else logger->Error("[AML FSR] RQRenderTarget::Select symbol not found");

    const char* targetSelectCommandSymbol = "_Z25RQ_Command_rqTargetSelectRPc";
    uintptr_t targetSelectCommandAddress = aml->GetSym(gameHandle, targetSelectCommandSymbol);
    g_rqTargetSelectCommandSymbolAddress = targetSelectCommandAddress;
    LogGameSymbol("RQ_Command_rqTargetSelect", targetSelectCommandAddress);
    if (targetSelectCommandAddress) {
        HOOKSYM(RqCommandTargetSelect, gameHandle, targetSelectCommandSymbol);
    } else {
        logger->Info("[AML FSR] RQ_Command_rqTargetSelect unavailable; using selected-target fallback");
    }

    const char* graphicsThreadSymbol = "_Z14GraphicsThreadPv";
    g_graphicsThreadSymbolAddress = aml->GetSym(gameHandle, graphicsThreadSymbol);
    LogGameSymbol("GraphicsThread(void*)", g_graphicsThreadSymbolAddress);
    if (g_graphicsThreadSymbolAddress) {
        g_graphicsThreadHookAttempted = true;
        g_graphicsThreadHookInstalled = aml->Hook(
            (void*)g_graphicsThreadSymbolAddress,
            (void*)(&HookOf_GraphicsThread),
            (void**)(&GraphicsThread));
        logger->Info("[AML FSR] GraphicsThread hook: %s (symbol=%p original=%p)",
            g_graphicsThreadHookInstalled ? "INSTALLED" : "FAILED",
            (void*)g_graphicsThreadSymbolAddress, (void*)GraphicsThread);
    } else {
        logger->Error("[AML FSR] GraphicsThread symbol not found");
    }

    const char* processCommandSymbol = "_ZN11RenderQueue14ProcessCommandEPc";
    g_renderQueueProcessCommandSymbolAddress = aml->GetSym(gameHandle, processCommandSymbol);
    LogGameSymbol("RenderQueue::ProcessCommand(char*)", g_renderQueueProcessCommandSymbolAddress);
    if (g_renderQueueProcessCommandSymbolAddress) {
        g_renderQueueProcessCommandHookAttempted = true;
        g_renderQueueProcessCommandHookInstalled = aml->Hook(
            (void*)g_renderQueueProcessCommandSymbolAddress,
            (void*)(&HookOf_RenderQueueProcessCommand),
            (void**)(&RenderQueueProcessCommand));
        logger->Info("[AML FSR] RenderQueue::ProcessCommand hook: %s (symbol=%p original=%p)",
            g_renderQueueProcessCommandHookInstalled ? "INSTALLED" : "FAILED",
            (void*)g_renderQueueProcessCommandSymbolAddress,
            (void*)RenderQueueProcessCommand);
    } else {
        logger->Error("[AML FSR] RenderQueue::ProcessCommand symbol not found; command dispatch trace unavailable");
    }

    const char* createSymbol = "_ZN14RQRenderTarget6CreateEjj17RQTargetColorType17RQTargetDepthType";
    const char* createDepthSymbol = "_ZN14RQRenderTarget6CreateEjj17RQTargetColorTypePS_";
    if (aml->GetSym(gameHandle, createSymbol)) {
        HOOKSYM(RqRenderTargetCreate, gameHandle, createSymbol);
    } else {
        logger->Info("[AML FSR] RQRenderTarget::Create(width,height,color,depthType) absent");
    }
    if (aml->GetSym(gameHandle, createDepthSymbol)) {
        HOOKSYM(RqRenderTargetCreateWithDepth, gameHandle, createDepthSymbol);
    } else {
        logger->Info("[AML FSR] RQRenderTarget::Create(width,height,color,depthTarget) absent");
    }

    if (viewportAddress) { HOOKSYM(RqRenderTargetViewport, gameHandle, viewportSymbol); }
    else logger->Info("[AML FSR] RQRenderTarget::Viewport symbol absent");

    if (cameraBeginAddress) { HOOKSYM(RwOpenGLCameraBeginUpdate, gameHandle, cameraBeginSymbol); }
    else logger->Info("[AML FSR] _rwOpenGLCameraBeginUpdate symbol absent");

    if (cameraEndAddress) { HOOKSYM(RwOpenGLCameraEndUpdate, gameHandle, cameraEndSymbol); }
    else logger->Info("[AML FSR] _rwOpenGLCameraEndUpdate symbol absent");

    // Keep high-level callbacks diagnostic-only. Prior device traces show no
    // current EGL context at these boundaries; scene redirection is triggered
    // by the dynamically identified RenderWare framebuffer target instead.
    g_renderSceneSymbolAddress = renderSceneAddress;
    g_tileRendererSymbolAddress = tileRendererAddress;

    if (renderSceneAddress) {
        g_renderSceneHookAttempted = true;
        g_renderSceneHookInstalled = aml->Hook(
            (void*)renderSceneAddress,
            (void*)(&HookOf_RenderSceneBoundary),
            (void**)(&RenderSceneBoundary));
        logger->Info("[AML FSR] RenderScene(bool) hook: %s (symbol=%p original=%p)",
            g_renderSceneHookInstalled ? "INSTALLED" : "FAILED",
            (void*)renderSceneAddress, (void*)RenderSceneBoundary);
    } else {
        logger->Info("[AML FSR] RenderScene(bool) symbol absent");
    }

    if (tileRendererAddress) {
        g_tileRendererHookAttempted = true;
        g_tileRendererHookInstalled = aml->Hook(
            (void*)tileRendererAddress,
            (void*)(&HookOf_NewTileRendererBoundary),
            (void**)(&NewTileRendererBoundary));
        logger->Info("[AML FSR] NewTileRendererCB hook: %s (symbol=%p original=%p)",
            g_tileRendererHookInstalled ? "INSTALLED" : "FAILED",
            (void*)tileRendererAddress, (void*)NewTileRendererBoundary);
    } else {
        logger->Info("[AML FSR] NewTileRendererCB symbol absent");
    }
}

static RenderTargetInfo* FindRecordedRenderTarget(uintptr_t object)
{
    if (!object) return NULL;
    for (unsigned int i = 0; i < kRenderTargetCapacity; ++i) {
        if (g_renderTargets[i].used && g_renderTargets[i].object == object)
            return &g_renderTargets[i];
    }
    return NULL;
}

void RenderTraceOnSwapBegin(EGLDisplay display,EGLSurface surface){(void)display;if(!g_captureRenderDiagnostics)return;g_frameDrawSampleBudget=24;RenderEvent& e=g_renderEvents[g_renderEventHead];memset(&e,0,sizeof(e));e.frameEpoch=g_renderFrameEpoch;GetCurrentThreadName(e.threadName);e.eglContext=(uintptr_t)eglGetCurrentContext();e.eglSurface=(uintptr_t)surface;e.threadId=(unsigned int)syscall(__NR_gettid);e.timestampNs=GetMonotonicTimestampNs();e.fbo=g_currentDrawFbo;e.program=g_currentProgram;memcpy(e.viewport,g_currentViewport,sizeof(e.viewport));e.eventType=5;g_renderEventHead=(g_renderEventHead+1)%kRenderEventCapacity;++g_renderEventTotal;if(g_renderEventCount<kRenderEventCapacity)++g_renderEventCount;else ++g_renderEventOverwritten;}
void RenderTraceOnSwapEnd(bool success){if(success)__atomic_add_fetch(&g_renderFrameEpoch,1u,__ATOMIC_ACQ_REL);}

void AppendRenderTraceDiagnostic()
{
    char path[1200]={};
    if (!GetRendererFilePath("AmlFsr-Diagnostic.log", path, sizeof(path))) { if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_PATH_ERROR: RenderWare/GL trace"); return; }
    FILE* f=fopen(path,"a");
    if (!f) { if (logger) logger->Error("[AML FSR] DIAGNOSTIC_APPEND_OPEN_ERROR: render trace %s errno=%d", path, errno); return; }
    GLint drawFbo=0, readFbo=0, viewport[4]={};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&drawFbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&readFbo);
    glGetIntegerv(GL_VIEWPORT,viewport);
    fprintf(f,"\n[FSR Settings At Render Trace Snapshot]\n");
    fprintf(f,"FSR enabled: %s\n", IsFSREnabled() ? "YES" : "NO");
    fprintf(f,"FSR preset: %s (%d)\n", GetFSRPresetName(GetFSRPreset()), GetFSRPreset());
    fprintf(f,"FSR render scale target: %d%%\n", GetFSRScalePercent());
    fprintf(f,"FSR RCAS sharpness: %d%%\n", GetFSRSharpnessPercent());
    fprintf(f,"Scene redirect: ENABLED (validated RenderWare target + verified GTA backbuffer callsite; native fallback)\\n");
    fprintf(f,"[Verified Default Backbuffer Redirect Trigger]\\n");
    fprintf(f,"callsite=libGTASA.so+0x1D0FAF checks=%u matches=%u begin-attempts=%u begin-success=%u rejected=%u\\n",
        __atomic_load_n(&g_defaultBackbufferBindChecks, __ATOMIC_RELAXED),
        __atomic_load_n(&g_defaultBackbufferBindMatches, __ATOMIC_RELAXED),
        __atomic_load_n(&g_defaultBackbufferBeginAttempts, __ATOMIC_RELAXED),
        __atomic_load_n(&g_defaultBackbufferBeginSuccess, __ATOMIC_RELAXED),
        __atomic_load_n(&g_defaultBackbufferBeginRejected, __ATOMIC_RELAXED));
    fprintf(f,"last offset=0x%lX viewport=%d,%d %dx%d surface=%dx%d\\n",
        (unsigned long)g_defaultBackbufferLastCallsiteOffset,
        g_defaultBackbufferLastViewport[0], g_defaultBackbufferLastViewport[1],
        g_defaultBackbufferLastViewport[2], g_defaultBackbufferLastViewport[3],
        g_defaultBackbufferLastSurfaceWidth, g_defaultBackbufferLastSurfaceHeight);
    fprintf(f,"Selected RenderWare candidate: object=%p FBO=%u context=%p\n",
        (void*)g_sceneCandidateRwTarget, g_sceneCandidateFbo, (void*)g_sceneCandidateContext);
    fprintf(f,"Private scene target: FBO=%u colorTexture=%u depthRenderbuffer=%u size=%dx%d low=%dx%d\n",
        g_sceneTargetFbo, g_sceneTargetTexture, g_sceneTargetDepthStencil,
        g_sceneTargetWidth, g_sceneTargetHeight, g_sceneTargetLowWidth, g_sceneTargetLowHeight);
    fprintf(f,"\n[Native GTA SA Alternate Render Target]\n");
    fprintf(f,"Hooks: Set=%s Bind=%s Flush=%s Swap=%s IsAlt=%s IsDrawing=%s backTargetGlobal=%s NoRenderTargetGlobal=%s\n",
        g_altSetSymbolAddress ? "YES" : "NO", g_altBindSymbolAddress ? "YES" : "NO",
        g_altFlushSymbolAddress ? "YES" : "NO", g_altSwapSymbolAddress ? "YES" : "NO",
        g_altIsSymbolAddress ? "YES" : "NO", g_altDrawingSymbolAddress ? "YES" : "NO",
        g_altBackTargetGlobal ? "YES" : "NO",
        g_altNoRenderTargetGlobal ? "YES" : "NO");
    fprintf(f,"Calls: Set=%u Bind=%u Flush=%u Swap=%u IsAlt=%u (true=%u false=%u)\n",
        __atomic_load_n(&g_altSetCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_altBindCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_altFlushCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_altSwapCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_altIsCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_altIsTrueCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_altIsFalseCalls, __ATOMIC_RELAXED));
    fprintf(f,"IsDrawing calls=%u true=%u false=%u\n",
        __atomic_load_n(&g_altDrawingCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_altDrawingTrueCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_altDrawingFalseCalls, __ATOMIC_RELAXED));
    fprintf(f,"Native target state: renderSize=%dx%d NoRenderTarget=%u flushedSinceSwap=%u\n",
        ReadAltIntGlobal(g_altRenderWidthGlobal), ReadAltIntGlobal(g_altRenderHeightGlobal),
        ReadAltNoRenderTargetGlobal(), ReadAltFlushedGlobal());
    fprintf(f,"Last Set dimensions=%dx%d NoRenderTarget=%u\n",
        (int)g_altLastWidth, (int)g_altLastHeight,
        (unsigned int)g_altLastNoRenderTarget);
    fprintf(f,"backTarget snapshots: afterSet=%p afterBind=%p afterFlush=%p afterSwap=%p current=%p\n",
        (void*)g_altBackTargetAfterSet, (void*)g_altBackTargetAfterBind,
        (void*)g_altBackTargetAfterFlush, (void*)g_altBackTargetAfterSwap,
        (void*)ReadAltBackTargetGlobal());
    fprintf(f,"\n[Scene Resolution Redirect Runtime Counters]\n");
    fprintf(f,"RenderWare redirect attempts=%u activated=%u FSR completed=%u FSR failed=%u linear fallback attempts=%u\n",
        __atomic_load_n(&g_sceneRedirectAttempts, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectActivated, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectFsrCompleted, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectFsrFailed, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectLinearFallback, __ATOMIC_RELAXED));
    fprintf(f,"Rejected: draw=false=%u FSR-disabled=%u already-active=%u no-context=%u no-surface=%u surface-query=%u framebuffer-state=%u invalid-scale=%u FSR-init=%u target-allocation=%u\n",
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectDrawFalse], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectFsrDisabled], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectAlreadyActive], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectNoContext], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectNoSurface], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectSurfaceQuery], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectFramebufferState], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectInvalidScale], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectFsrInitialize], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectRejects[kSceneRejectTargetAllocation], __ATOMIC_RELAXED));
    fprintf(f,"[RenderWare Bind Candidate Attachment Checks]\n");
    fprintf(f,"checks=%u attachment-matches=%u attachment-rejects=%u\n",
        __atomic_load_n(&g_sceneBindCandidateChecks, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneBindCandidateMatches, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneBindCandidateRejects, __ATOMIC_RELAXED));
    fprintf(f,"[Viewport Trigger Candidate Counters]\n");
    fprintf(f,"checks=%u known-target=%u size-match=%u attachment-match=%u begin-attempts=%u begin-success=%u no-target=%u size-mismatch=%u attachment-mismatch=%u live-query-success=%u live-query-failure=%u default-fbo=%u no-context=%u\n",
        __atomic_load_n(&g_sceneViewportChecks, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportKnownTarget, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportSizeMatches, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportAttachmentMatches, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportBeginAttempts, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportBeginSuccess, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportNoTarget, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportSizeMismatch, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportAttachmentMismatch, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportLiveQuerySuccess, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportLiveQueryFailure, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportDefaultFramebuffer, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneViewportNoContext, __ATOMIC_RELAXED));
    fprintf(f,"last live color: type=0x%X object=%u size=%dx%d format=0x%X\n",
        (unsigned int)g_sceneViewportLastColorType, g_sceneViewportLastColorObject,
        g_sceneViewportLastColorWidth, g_sceneViewportLastColorHeight,
        (unsigned int)g_sceneViewportLastColorFormat);
    fprintf(f,"last live depth: type=0x%X object=%u size=%dx%d format=0x%X\n",
        (unsigned int)g_sceneViewportLastDepthType, g_sceneViewportLastDepthObject,
        g_sceneViewportLastDepthWidth, g_sceneViewportLastDepthHeight,
        (unsigned int)g_sceneViewportLastDepthFormat);
    fprintf(f,"last candidate: RW=%p FBO=%u EGL=%p viewport=%d,%d %dx%d\n",
        (void*)g_sceneViewportLastRwTarget, g_sceneViewportLastFbo,
        (void*)g_sceneViewportLastContext, g_sceneViewportLastRect[0],
        g_sceneViewportLastRect[1], g_sceneViewportLastRect[2],
        g_sceneViewportLastRect[3]);
    const int lastRedirectReason = __atomic_load_n(&g_sceneRedirectLastReason, __ATOMIC_RELAXED);
    GLint lastRedirectViewport[4] = {
        __atomic_load_n(&g_sceneRedirectLastViewport[0], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectLastViewport[1], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectLastViewport[2], __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectLastViewport[3], __ATOMIC_RELAXED)
    };
    fprintf(f,"Last gate=%s drawFBO=%d readFBO=%d viewport=%d,%d %dx%d surface=%dx%d low=%dx%d\n",
        SceneRedirectRejectName(lastRedirectReason),
        __atomic_load_n(&g_sceneRedirectLastDrawFbo, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectLastReadFbo, __ATOMIC_RELAXED),
        lastRedirectViewport[0], lastRedirectViewport[1],
        lastRedirectViewport[2], lastRedirectViewport[3],
        __atomic_load_n(&g_sceneRedirectLastSurfaceWidth, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectLastSurfaceHeight, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectLastLowWidth, __ATOMIC_RELAXED),
        __atomic_load_n(&g_sceneRedirectLastLowHeight, __ATOMIC_RELAXED));
    fprintf(f,"\n[High-Level Scene Callback Context Trace]\n");
    const unsigned int sceneReserved = __atomic_load_n(&g_sceneBoundaryReserved, __ATOMIC_ACQUIRE);
    const unsigned int sceneCaptured = sceneReserved < kSceneBoundaryCapacity ? sceneReserved : kSceneBoundaryCapacity;
    fprintf(f,"Reserved=%u captured-capacity=%u overflow=%u (scene redirection is driven by dynamically identified RenderWare target binds)\n",
        sceneReserved, sceneCaptured, __atomic_load_n(&g_sceneBoundaryOverflow, __ATOMIC_RELAXED));
    fprintf(f,"kind=1 RenderScene(bool), kind=2 NewTileRendererCB(camera,tileX,tileY)\n");
    fprintf(f,"RenderScene symbol=%p hook-attempted=%s hook-installed=%s original=%p\n",
        (void*)g_renderSceneSymbolAddress,
        g_renderSceneHookAttempted ? "YES" : "NO",
        g_renderSceneHookInstalled ? "YES" : "NO",
        (void*)RenderSceneBoundary);
    fprintf(f,"NewTileRendererCB symbol=%p hook-attempted=%s hook-installed=%s original=%p\n",
        (void*)g_tileRendererSymbolAddress,
        g_tileRendererHookAttempted ? "YES" : "NO",
        g_tileRendererHookInstalled ? "YES" : "NO",
        (void*)NewTileRendererBoundary);
    for (unsigned int i = 0; i < sceneCaptured; ++i) {
        const SceneBoundaryEvent& e = g_sceneBoundaryEvents[i];
        if (!__atomic_load_n(&e.ready, __ATOMIC_ACQUIRE)) continue;
        fprintf(f,"  #%u kind=%u flag=%d camera=%p tile=%d,%d\n",
            i + 1, e.kind, e.flag, (void*)e.camera, e.tileX, e.tileY);
        fprintf(f,"    ENTRY tid=%u EGL=%p surface=%p context=%s FBO=%d VP=%d,%d %dx%d\n",
            e.entry.threadId, (void*)e.entry.context, (void*)e.entry.surface,
            e.entry.hasContext ? "YES" : "NO", e.entry.drawFbo,
            e.entry.viewport[0], e.entry.viewport[1], e.entry.viewport[2], e.entry.viewport[3]);
        fprintf(f,"    EXIT  tid=%u EGL=%p surface=%p context=%s FBO=%d VP=%d,%d %dx%d\n",
            e.exit.threadId, (void*)e.exit.context, (void*)e.exit.surface,
            e.exit.hasContext ? "YES" : "NO", e.exit.drawFbo,
            e.exit.viewport[0], e.exit.viewport[1], e.exit.viewport[2], e.exit.viewport[3]);
    }
    fprintf(f,"\n[GTASA RenderWare Trace]\n");
    fprintf(f,"[RenderQueue Target Selection Trace]\n");
    fprintf(f,"command symbol=%p calls=%u last-target=%p\n",
        (void*)g_rqTargetSelectCommandSymbolAddress,
        __atomic_load_n(&g_renderThreadTargetSelectCommandCalls, __ATOMIC_RELAXED),
        (void*)__atomic_load_n(&g_renderThreadLastSelectedTarget, __ATOMIC_RELAXED));
    const unsigned int rqTotal=__atomic_load_n(&g_renderQueueCommandEventReserved,__ATOMIC_ACQUIRE);
    const unsigned int rqCaptured=rqTotal<kRenderQueueCommandEventCapacity?rqTotal:kRenderQueueCommandEventCapacity;
    fprintf(f,"RenderQueue/camera timeline records=%u total=%u capacity=%u (type 1=RQ target command, 2=camera begin, 3=camera end)\n",rqCaptured,rqTotal,kRenderQueueCommandEventCapacity);
    for(unsigned int n=0;n<rqCaptured;++n){const unsigned int seq=rqTotal-rqCaptured+n;const RenderQueueCommandEvent& e=g_renderQueueCommandEvents[seq%kRenderQueueCommandEventCapacity];if(__atomic_load_n(&e.ready,__ATOMIC_ACQUIRE)!=seq+1u)continue;
      fprintf(f,"  event#%u type=%u epoch=%u tid=%u thread=%s mono_ns=%llu context=%p surface=%p object=%p caller+0x%lx\n",e.sequence,e.eventType,e.frameEpoch,e.threadId,e.threadName,e.timestampNs,(void*)e.context,(void*)e.surface,(void*)e.target,(unsigned long)e.callerOffset);}
    const unsigned int dispatchTotal = __atomic_load_n(&g_renderQueueDispatchReserved, __ATOMIC_ACQUIRE);
    const unsigned int dispatchCaptured = dispatchTotal < kRenderQueueDispatchCapacity ? dispatchTotal : kRenderQueueDispatchCapacity;
    fprintf(f,"\n[RenderQueue Command Dispatch Timeline]\n");
    fprintf(f,"ProcessCommand symbol=%p hook-attempted=%s hook-installed=%s captured=%u total-recorded=%u capacity=%u\n",
        (void*)g_renderQueueProcessCommandSymbolAddress,
        g_renderQueueProcessCommandHookAttempted ? "YES" : "NO",
        g_renderQueueProcessCommandHookInstalled ? "YES" : "NO",
        dispatchCaptured, dispatchTotal, kRenderQueueDispatchCapacity);
    fprintf(f,"ProcessCommand hook entries observed: %u\n",
        __atomic_load_n(&g_renderQueueProcessCommandEntryCalls, __ATOMIC_RELAXED));
    fprintf(f,"[Graphics Thread Dispatch Boundary]\n");
    fprintf(f,"symbol=%p hook-attempted=%s hook-installed=%s entry=%u exit=%u\n",
        (void*)g_graphicsThreadSymbolAddress,
        g_graphicsThreadHookAttempted ? "YES" : "NO",
        g_graphicsThreadHookInstalled ? "YES" : "NO",
        __atomic_load_n(&g_graphicsThreadEntryCalls, __ATOMIC_RELAXED),
        __atomic_load_n(&g_graphicsThreadExitCalls, __ATOMIC_RELAXED));
    fprintf(f,"entry tid=%u context=%p surface=%p caller=%p | exit tid=%u context=%p surface=%p caller=%p\n",
        __atomic_load_n(&g_graphicsThreadEntryTid, __ATOMIC_RELAXED),
        (void*)__atomic_load_n(&g_graphicsThreadEntryContext, __ATOMIC_RELAXED),
        (void*)__atomic_load_n(&g_graphicsThreadEntrySurface, __ATOMIC_RELAXED),
        (void*)__atomic_load_n(&g_graphicsThreadEntryCaller, __ATOMIC_RELAXED),
        __atomic_load_n(&g_graphicsThreadExitTid, __ATOMIC_RELAXED),
        (void*)__atomic_load_n(&g_graphicsThreadExitContext, __ATOMIC_RELAXED),
        (void*)__atomic_load_n(&g_graphicsThreadExitSurface, __ATOMIC_RELAXED),
        (void*)__atomic_load_n(&g_graphicsThreadExitCaller, __ATOMIC_RELAXED));
    fprintf(f,"Command counts by ID (ID/name/count):\n");
    for (unsigned int id = 0; id < 50; ++id) {
        const unsigned int count = __atomic_load_n(&g_renderQueueCommandCounts[id], __ATOMIC_RELAXED);
        if (count) fprintf(f,"  %u/%s: %u\n", id, GetRenderQueueCommandName(id), count);
    }
    const unsigned int firstDispatchSequence = dispatchTotal - dispatchCaptured;
    for (unsigned int sequence = firstDispatchSequence; sequence < dispatchTotal; ++sequence) {
        const RenderQueueDispatchEvent& event = g_renderQueueDispatchEvents[sequence % kRenderQueueDispatchCapacity];
        if (__atomic_load_n(&event.ready, __ATOMIC_ACQUIRE) != sequence + 1u) continue;
        fprintf(f,"  cmd#%u epoch=%u tid=%u thread=%s id=%u(%s) flags=0x%X payload=%08X,%08X,%08X,%08X words=%u consumed=%u caller+0x%lx context=%p surface=%p\n",
            event.sequence, event.frameEpoch, event.threadId, event.threadName,
            event.commandId, GetRenderQueueCommandName(event.commandId), event.flags,
            event.payload[0], event.payload[1], event.payload[2], event.payload[3],
            event.payloadWords, event.consumedBytes, (unsigned long)event.callerOffset,
            (void*)event.context, (void*)event.surface);
    }
    fprintf(f,"RQRenderTarget::Select calls: %u (null-target=%u nonnull-target=%u first-target=%p first-force=%s)\n",
        g_rqSelectCalls, g_rqSelectNullTargetCalls, g_rqSelectNonNullTargetCalls,
        (void*)g_rqSelectFirstTarget, g_rqSelectFirstForce ? "YES" : "NO");
    fprintf(f,"RQRenderTarget::Select callsites (module+offset, target, force, calls):\n");
    for (unsigned int i = 0; i < 32; ++i) {
        const RqSelectCallsiteInfo& entry = g_rqSelectCallsites[i];
        if (!entry.used) continue;
        fprintf(f,"  %s+0x%lx target=%p force=%s calls=%u\n",
            entry.module, (unsigned long)entry.offset, (void*)entry.target,
            entry.force ? "YES" : "NO", entry.calls);
    }
    fprintf(f,"RQRenderTarget::Viewport calls: %u last=%d,%d %ux%u\n", g_rqViewportCalls, g_rqLastViewportX, g_rqLastViewportY, g_rqLastViewportW, g_rqLastViewportH);
    const unsigned int totalSelectEvents =
        __atomic_load_n(&g_renderTargetSelectContextReserved, __ATOMIC_ACQUIRE);
    const unsigned int storedSelectEvents =
        totalSelectEvents < kRenderTargetSelectContextCapacity ?
        totalSelectEvents : kRenderTargetSelectContextCapacity;
    const unsigned int firstSelectSequence = totalSelectEvents - storedSelectEvents;
    fprintf(f,"\n[RQRenderTarget Select EGL Context Boundary]\n");
    fprintf(f,"Captured latest target-select transitions: %u of %u total; overwritten=%u; ring capacity=%u\n",
        storedSelectEvents, totalSelectEvents,
        totalSelectEvents > kRenderTargetSelectContextCapacity ?
            totalSelectEvents - kRenderTargetSelectContextCapacity : 0u,
        kRenderTargetSelectContextCapacity);
    for (unsigned int sequence = firstSelectSequence;
         sequence < totalSelectEvents; ++sequence) {
        const RenderTargetSelectContextEvent& slot =
            g_renderTargetSelectContextEvents[sequence % kRenderTargetSelectContextCapacity];
        if (__atomic_load_n(&slot.ready, __ATOMIC_ACQUIRE) != sequence + 1u) continue;
        const RenderTargetSelectContextEvent e = slot;
        if (__atomic_load_n(&slot.ready, __ATOMIC_ACQUIRE) != sequence + 1u) continue;
        fprintf(f,"  #%u target=%p previous=%p force=%s\n", sequence + 1u,
            (void*)e.selectedTarget, (void*)e.previousTarget, e.force ? "YES" : "NO");
        fprintf(f,"    ENTRY tid=%u EGL=%p surface=%p context=%s FBO=%d VP=%d,%d %dx%d\n",
            e.entry.threadId, (void*)e.entry.context, (void*)e.entry.surface,
            e.entry.hasContext ? "YES" : "NO", e.entry.drawFbo,
            e.entry.viewport[0], e.entry.viewport[1], e.entry.viewport[2], e.entry.viewport[3]);
        fprintf(f,"    EXIT  tid=%u EGL=%p surface=%p context=%s FBO=%d VP=%d,%d %dx%d\n",
            e.exit.threadId, (void*)e.exit.context, (void*)e.exit.surface,
            e.exit.hasContext ? "YES" : "NO", e.exit.drawFbo,
            e.exit.viewport[0], e.exit.viewport[1], e.exit.viewport[2], e.exit.viewport[3]);
    }
    fprintf(f,"RQRenderTarget selected(target)=%p current=%p force=%s\n", (void*)g_lastRwTargetSelected, (void*)g_currentRwTarget, g_lastRwTargetForce ? "YES" : "NO");
    RenderTargetInfo* selectedTargetInfo = FindRecordedRenderTarget(g_lastRwTargetSelected);
    if (selectedTargetInfo) {
        fprintf(f,"Selected RQRenderTarget MATCHED factory record: size=%ux%u colorType=%d %s=%p\n",
            selectedTargetInfo->width, selectedTargetInfo->height, selectedTargetInfo->colorType,
            selectedTargetInfo->externalDepth ? "depthTarget" : "depthType",
            (void*)selectedTargetInfo->auxiliary);
    } else {
        fprintf(f,"Selected RQRenderTarget factory match: NOT FOUND (no safe dimensions available)\n");
    }
    fprintf(f,"RQRenderTarget Create calls: %u; Create-with-depth calls: %u\n",
        g_renderTargetCreateCalls, g_renderTargetCreateWithDepthCalls);
    fprintf(f,"RQRenderTarget metadata: capacity=%u recorded=%u updated=%u overflow=%u\n",
        kRenderTargetCapacity, g_renderTargetMetadataRecorded,
        g_renderTargetMetadataUpdated, g_renderTargetMetadataOverflow);
    fprintf(f,"Created RQRenderTarget objects ranked by scene draw usage (up to 64):\n");
    unsigned int targetDrawCalls[kRenderTargetCapacity] = {};
    unsigned int targetCameraDrawCalls[kRenderTargetCapacity] = {};
    bool targetPrinted[kRenderTargetCapacity] = {};
    for (unsigned int t = 0; t < kRenderTargetCapacity; ++t) {
        if (!g_renderTargets[t].used) continue;
        for (unsigned int d = 0; d < 512; ++d) {
            if (g_drawTargets[d].used && g_drawTargets[d].rwTarget == g_renderTargets[t].object) {
                targetDrawCalls[t] += g_drawTargets[d].draws;
                if (g_drawTargets[d].camera)
                    targetCameraDrawCalls[t] += g_drawTargets[d].draws;
            }
        }
    }
    for (unsigned int rank = 0; rank < 64; ++rank) {
        int best = -1;
        for (unsigned int t = 0; t < kRenderTargetCapacity; ++t) {
            if (!g_renderTargets[t].used || targetPrinted[t]) continue;
            if (best < 0 || targetCameraDrawCalls[t] > targetCameraDrawCalls[best] ||
                (targetCameraDrawCalls[t] == targetCameraDrawCalls[best] &&
                 targetDrawCalls[t] > targetDrawCalls[best]) ||
                (targetCameraDrawCalls[t] == targetCameraDrawCalls[best] &&
                 targetDrawCalls[t] == targetDrawCalls[best] &&
                 g_renderTargets[t].selectCalls > g_renderTargets[best].selectCalls))
                best = (int)t;
        }
        if (best < 0) break;
        targetPrinted[best] = true;
        RenderTargetInfo& rt = g_renderTargets[best];
        fprintf(f,"  RT=%p size=%ux%u colorType=%d %s=%p selectCalls=%u forceSelects=%u cameraDrawCalls=%u totalDrawCalls=%u\n",
            (void*)rt.object, rt.width, rt.height, rt.colorType,
            rt.externalDepth ? "depthTarget" : "depthType", (void*)rt.auxiliary,
            rt.selectCalls, rt.forceSelectCalls, targetCameraDrawCalls[best], targetDrawCalls[best]);
    }
    fprintf(f,"RwCameraBeginUpdate calls: %u last camera=%p\n", g_cameraBeginCalls, (void*)g_lastCameraBegin);
    fprintf(f,"RwCameraEndUpdate calls: %u last camera=%p\n", g_cameraEndCalls, (void*)g_lastCameraEnd);
    fprintf(f,"Active camera at snapshot: %p\n", (void*)g_activeCamera);
    fprintf(f,"Camera draw calls: %u (default FBO=%u, non-default FBO=%u)\n",
        g_cameraDrawCalls, g_cameraDefaultFboDraws, g_cameraOtherFboDraws);
    fprintf(f,"Cross-thread GL draws while another thread has active camera: %u firstTid=%u lastTid=%u camera=%p\n",
        g_cameraCrossThreadDraws, g_cameraCrossThreadFirstTid,
        g_cameraCrossThreadLastTid, (void*)g_cameraCrossThreadLastCamera);
    fprintf(f,"Cross-thread camera redirect: starts=%u ends=%u pending=%u active=%s\n",
        g_cameraRedirectStarts, g_cameraRedirectEnds,
        __atomic_load_n(&g_cameraEndPending, __ATOMIC_ACQUIRE),
        IsGlobalCameraActive() ? "YES" : "NO");
    fprintf(f,"Camera GL state changes: framebuffer binds=%u viewport changes=%u clears=%u\n",
        g_cameraFramebufferBinds, g_cameraViewportChanges, g_cameraClearCalls);
    fprintf(f,"Camera begin: FBO=%u viewport=%d,%d %dx%d\n", g_cameraBeginFbo,
        g_cameraBeginViewport[0], g_cameraBeginViewport[1],
        g_cameraBeginViewport[2], g_cameraBeginViewport[3]);
    fprintf(f,"Camera end before original: FBO=%u viewport=%d,%d %dx%d\n",
        g_cameraEndFboBefore, g_cameraEndViewportBefore[0], g_cameraEndViewportBefore[1],
        g_cameraEndViewportBefore[2], g_cameraEndViewportBefore[3]);
    fprintf(f,"Camera end after original: FBO=%u viewport=%d,%d %dx%d\n",
        g_cameraEndFboAfter, g_cameraEndViewportAfter[0], g_cameraEndViewportAfter[1],
        g_cameraEndViewportAfter[2], g_cameraEndViewportAfter[3]);
    fprintf(f,"Per-camera session detail (up to 8 camera objects):\n");
    for (unsigned int i=0; i<8; ++i) if (g_cameraSessions[i].used) {
        CameraSessionInfo& c = g_cameraSessions[i];
        fprintf(f,"  CAMERA=%p sessions=%u withDraws=%u withoutDraws=%u lastDraws=%u clears=%u viewportCalls=%u beginFBO=%u endFBO=%u\n",
            (void*)c.camera, c.sessions, c.sessionsWithDraws, c.sessionsWithoutDraws,
            c.lastDraws, c.lastClears, c.lastViewports, c.beginFbo, c.endFbo);
        fprintf(f,"    BEGIN context=%p surface=%p tid=%u FBO=%u colorType=0x%X colorObject=%d\n",
            (void*)c.beginSnapshot.context, (void*)c.beginSnapshot.surface,
            c.beginSnapshot.threadId, c.beginSnapshot.drawFbo,
            (unsigned int)c.beginSnapshot.colorObjectType, c.beginSnapshot.colorObjectName);
        fprintf(f,"    END-PRE context=%p surface=%p tid=%u FBO=%u colorType=0x%X colorObject=%d\n",
            (void*)c.endSnapshot.context, (void*)c.endSnapshot.surface,
            c.endSnapshot.threadId, c.endSnapshot.drawFbo,
            (unsigned int)c.endSnapshot.colorObjectType, c.endSnapshot.colorObjectName);
        fprintf(f,"    RW target: begin=%p firstSelected=%p lastSelected=%p end=%p selections=%u\n",
            (void*)c.beginRwTarget, (void*)c.firstRwTarget, (void*)c.lastRwTarget,
            (void*)c.endRwTarget, c.rwTargetSelects);
        if (c.hasFirstDraw) {
            fprintf(f,"    FIRST draw FBO=%u viewport=%d,%d %dx%d program=%u TEX0=%u TEX5=%u\n",
                c.firstDrawFbo,c.firstViewport[0],c.firstViewport[1],c.firstViewport[2],c.firstViewport[3],
                c.firstProgram,c.firstTex0,c.firstTex5);
            fprintf(f,"    LAST  draw FBO=%u viewport=%d,%d %dx%d program=%u TEX0=%u TEX5=%u\n",
                c.lastDrawFbo,c.lastViewport[0],c.lastViewport[1],c.lastViewport[2],c.lastViewport[3],
                c.lastProgram,c.lastTex0,c.lastTex5);
        }
    }
    fprintf(f,"\n[GTASA GL Resource Trace]\n");
    fprintf(f,"Draw framebuffer at sample: %d\nRead framebuffer at sample: %d\n",drawFbo,readFbo);
    fprintf(f,"Viewport at sample: %d x %d (%d,%d)\n",viewport[2],viewport[3],viewport[0],viewport[1]);
    fprintf(f,"glTexImage2D calls: %u\nglTexStorage2D calls: %u\n",g_texImageCalls,g_texStorageCalls);
    fprintf(f,"glFramebufferTexture2D calls: %u\nglFramebufferRenderbuffer calls: %u\n",g_fboTextureAttachCalls,g_fboRenderbufferAttachCalls);
    fprintf(f,"glRenderbufferStorage calls: %u\nglBlitFramebuffer calls: %u\n",g_renderbufferStorageCalls,g_blitCalls);

    fprintf(f,"glGenFramebuffers calls: %u; generated framebuffer ownership:\n", g_framebufferGenCalls);
    for (unsigned int i=0; i<128; ++i) {
        FramebufferInfo& fb = g_framebuffers[i];
        if (!fb.used) continue;
        fprintf(f,"  FBO=%u generatedBy=%s+0x%lx generationCaller=%p bindCalls=%u lastBindCaller=%p\n",
            fb.id, fb.generationModule[0] ? fb.generationModule : "unknown",
            (unsigned long)fb.generationOffset, (void*)fb.generationCaller,
            fb.bindCalls, (void*)fb.lastBindCaller);
    }
    fprintf(f,"glBindFramebuffer calls: %u\nglViewport calls: %u\nglActiveTexture calls: %u\nglBindTexture calls: %u\n",
        g_framebufferBindCalls,g_viewportCalls,g_activeTextureCalls,g_bindTextureCalls);
    fprintf(f,"glDeleteTextures calls: %u\nglClear calls: %u lastMask=0x%X\nglScissor calls: %u last=%d,%d %dx%d\n",
        g_deleteTextureCalls,g_clearCalls,(unsigned int)g_lastClearMask,g_scissorCalls,
        g_lastScissor[0],g_lastScissor[1],g_lastScissor[2],g_lastScissor[3]);
    fprintf(f,"glDrawArrays calls: %u\nglDrawElements calls: %u\n",
        g_drawArraysCalls,g_drawElementsCalls);
    fprintf(f,"\n[GL Render Callsite Groups]\n");
    fprintf(f,"Event 1=glBindFramebuffer, 2=glViewport; offsets are relative to module base.\n");
    for (unsigned int i = 0; i < 96; ++i) {
        const RenderCallsiteInfo& entry = g_renderCallsites[i];
        if (!entry.used) continue;
        fprintf(f,"event=%u module=%s offset=0x%X target=0x%X fbo=%u viewport=%d,%d %dx%d calls=%u\n",
            (unsigned int)entry.eventType, entry.module, (unsigned int)entry.moduleOffset,
            (unsigned int)entry.target, entry.framebuffer, entry.viewport[0],
            entry.viewport[1], entry.viewport[2], entry.viewport[3], entry.calls);
    }
    fprintf(f,"Texture metadata late observations: %u recovered by query: %u unresolved: %u\n",
        g_textureMetadataQueries,g_textureMetadataRecovered,g_textureMetadataMisses);
    fprintf(f,"Texture unit snapshot (2D): active=0x%X\n",(unsigned int)g_activeTextureUnit);
    for(unsigned int unit=0;unit<8;++unit)
        fprintf(f,"  UNIT%u TEX2D=%u\n",unit,g_boundTexture2D[unit]);
    fprintf(f,"Last draw target: FBO=%u viewport=%d,%d %dx%d program=%u\n",
        g_lastDrawFbo,g_lastDrawViewport[0],g_lastDrawViewport[1],
        g_lastDrawViewport[2],g_lastDrawViewport[3],g_lastDrawProgram);
    fprintf(f,"Draw target groups (FBO + viewport + program): overflow=%u capacity=512; top 32 by draw count\n",g_drawTargetOverflow);
    bool drawTargetPrinted[512] = {};
    for(unsigned int rank=0;rank<32;++rank) {
        int best=-1;
        for(unsigned int i=0;i<512;++i) {
            if(!g_drawTargets[i].used || drawTargetPrinted[i]) continue;
            if(best<0 || g_drawTargets[i].draws>g_drawTargets[best].draws) best=(int)i;
        }
        if(best<0) break;
        drawTargetPrinted[best]=true;
        DrawTargetInfo& d=g_drawTargets[best];
        Dl_info callerInfo={};
        const char* caller="unknown";
        uintptr_t callerOffset=0;
        if(d.firstCaller && dladdr((void*)d.firstCaller,&callerInfo)!=0 && callerInfo.dli_fname) {
            caller=callerInfo.dli_fname;
            if(callerInfo.dli_fbase) callerOffset=d.firstCaller-(uintptr_t)callerInfo.dli_fbase;
        }
        fprintf(f,"  DRAW RW_TARGET=%p CAMERA=%p FBO=%u viewport=%d,%d %dx%d program=%u calls=%u lastMode=0x%X lastCount=%d firstCaller=%s+0x%lx\n",
            (void*)d.rwTarget,(void*)d.camera,d.fbo,d.viewport[0],d.viewport[1],d.viewport[2],d.viewport[3],d.program,
            d.draws,(unsigned int)d.lastMode,d.lastCount,caller,(unsigned long)callerOffset);
        fprintf(f,"    TEX2D first:");
        for(unsigned int unit=0;unit<8;++unit) if(d.sampledTextures[unit])
            fprintf(f," U%u=%u",unit,d.sampledTextures[unit]);
        fprintf(f,"\n    TEX2D last:");
        for(unsigned int unit=0;unit<8;++unit) if(d.lastSampledTextures[unit])
            fprintf(f," U%u=%u",unit,d.lastSampledTextures[unit]);
        fprintf(f,"\n");
    }
    fprintf(f,"Last texture id: %u\nLast FBO id: %u\nLast renderbuffer id: %u\n",g_lastTexture,g_lastFbo,g_lastRenderbuffer);
    if (g_blitCalls) fprintf(f,"Last blit src: %d,%d -> %d,%d; dst: %d,%d -> %d,%d; mask=0x%X\n",
        g_lastBlitSrc[0],g_lastBlitSrc[1],g_lastBlitSrc[2],g_lastBlitSrc[3],
        g_lastBlitDst[0],g_lastBlitDst[1],g_lastBlitDst[2],g_lastBlitDst[3],(unsigned int)g_lastBlitMask);
    fprintf(f,"\n[Recent GTASA Framebuffer Blits]\n");
    const unsigned int blitTotal = __atomic_load_n(&g_blitTraceReserved, __ATOMIC_ACQUIRE);
    const unsigned int blitStart = blitTotal > kBlitTraceCapacity ?
        blitTotal - kBlitTraceCapacity : 0;
    fprintf(f,"Captured game blits=%u (retained=%u); plugin FSR blits use a separate direct entry point\n",
        blitTotal, blitTotal - blitStart);
    for (unsigned int sequence = blitStart; sequence < blitTotal; ++sequence) {
        const BlitTraceEvent& event = g_blitTraceEvents[sequence % kBlitTraceCapacity];
        if (__atomic_load_n(&event.sequence, __ATOMIC_ACQUIRE) != sequence + 1u) continue;
        fprintf(f,"  #%u tid=%u time_ns=%llu caller=libGTASA.so+0x%lx READ=%u DRAW=%u src=%d,%d-%d,%d dst=%d,%d-%d,%d mask=0x%X filter=0x%X\n",
            sequence + 1u, event.threadId, event.timestampNs,
            (unsigned long)event.moduleOffset, event.readFbo, event.drawFbo,
            event.src[0], event.src[1], event.src[2], event.src[3],
            event.dst[0], event.dst[1], event.dst[2], event.dst[3],
            (unsigned int)event.mask, (unsigned int)event.filter);
    }
    fprintf(f,"Tracked texture allocations (up to 1024):\n");
    for (unsigned int i=0;i<1024;++i) if(g_textures[i].used)
        fprintf(f,"  TEX id=%u size=%dx%d internalFormat=0x%X sampleBindings=%u unitMask=0x%X\n",g_textures[i].id,g_textures[i].width,g_textures[i].height,(unsigned int)g_textures[i].format,g_textures[i].sampleBindings,g_textures[i].sampledUnitMask);

    fprintf(f,"Top sampled textures (ranked by observed draw bindings):\n");
    bool textureRankPrinted[1024] = {};
    for (unsigned int rank=0; rank<32; ++rank) {
        int best=-1;
        for (unsigned int i=0; i<1024; ++i) {
            if (!g_textures[i].used || textureRankPrinted[i] ||
                g_textures[i].sampleBindings==0) continue;
            if (best<0 || g_textures[i].sampleBindings>g_textures[best].sampleBindings)
                best=(int)i;
        }
        if (best<0) break;
        textureRankPrinted[best]=true;
        TextureInfo& t=g_textures[best];
        fprintf(f,"  #%u TEX=%u size=%dx%d format=0x%X samples=%u units=0x%X allocFirst=%p allocLast=%p allocSite=%s+0x%lx first(FBO=%u VP=%dx%d P=%u U=%u CAM=%p RW=%p CALLER=%p) last(FBO=%u VP=%dx%d P=%u U=%u CAM=%p RW=%p CALLER=%p)\n",
            rank+1,t.id,t.width,t.height,(unsigned int)t.format,
            t.sampleBindings,t.sampledUnitMask,
            (void*)t.firstAllocationCaller,(void*)t.lastAllocationCaller,
            t.allocationModule[0] ? t.allocationModule : "unknown",
            (unsigned long)t.allocationModuleOffset,
            t.firstUseFbo,t.firstUseViewport[2],t.firstUseViewport[3],t.firstUseProgram,t.firstUseUnit,
            (void*)t.firstUseCamera,(void*)t.firstUseRwTarget,(void*)t.firstUseCaller,
            t.lastUseFbo,t.lastUseViewport[2],t.lastUseViewport[3],t.lastUseProgram,t.lastUseUnit,
            (void*)t.lastUseCamera,(void*)t.lastUseRwTarget,(void*)t.lastUseCaller);
    }
    fprintf(f,"Scene-target hint: prioritize frequently sampled textures with valid dimensions near the active viewport; sampling frequency alone does not prove a texture is the final scene.\n");
    fprintf(f,"Tracked framebuffer attachments (up to 128):\n");
    for (unsigned int i=0;i<128;++i) if(g_attachments[i].used) {
        AttachmentInfo& a=g_attachments[i];
        if(a.objectType==GL_TEXTURE) {
            TextureInfo* t=FindTexture(a.object,false);
            fprintf(f,"  FBO=%u attachment=0x%X TEXTURE=%u",a.fbo,(unsigned int)a.attachment,a.object);
            if(t) fprintf(f," size=%dx%d format=0x%X",t->width,t->height,(unsigned int)t->format);
            fprintf(f,"\n");
        } else {
            RenderbufferInfo* r=FindRenderbuffer(a.object,false);
            fprintf(f,"  FBO=%u attachment=0x%X RBO=%u",a.fbo,(unsigned int)a.attachment,a.object);
            if(r) fprintf(f," size=%dx%d format=0x%X",r->width,r->height,(unsigned int)r->format);
            fprintf(f,"\n");
        }
    }
    fprintf(f,"\n[GTASA Ordered Render Events - transition-focused chronological trace]\n");
    fprintf(f,"type=1 bind-FBO, 2 viewport, 3 clear, 4 draw, 5 eglSwapBuffers boundary; frameEpoch groups events between successful swaps.\n");
    fprintf(f,"Passive E0-E1 mode: scene redirect enabled=%s; first 24 draws per frame plus transition-focused draws.\n",kEnableSceneRedirectForDiagnosticBuild?"YES":"NO");
    const unsigned int eventStart = (g_renderEventHead + kRenderEventCapacity - g_renderEventCount) % kRenderEventCapacity;
    for (unsigned int n = 0; n < g_renderEventCount; ++n) {
        const RenderEvent& e = g_renderEvents[(eventStart + n) % kRenderEventCapacity];
        fprintf(f,"  #%u epoch=%u type=%u caller=%s+0x%lx EGL=%p surface=%p tid=%u thread=%s mono_ns=%llu FBO=%u VP=%d,%d %dx%d program=%u mode=0x%X count=%d clear=0x%X\n",
            n+1,e.frameEpoch,(unsigned int)e.eventType,e.eventType==5?"EGL":"libGTASA.so",(unsigned long)e.moduleOffset,
            (void*)e.eglContext,(void*)e.eglSurface,e.threadId,e.threadName,e.timestampNs,
            e.fbo, e.viewport[0], e.viewport[1], e.viewport[2], e.viewport[3],
            e.program, (unsigned int)e.mode, e.count, (unsigned int)e.clearMask);
        if (e.stateQueryValid)
            fprintf(f,"      LIVE-QUERY FBO=%u VP=%d,%d %dx%d\n", e.queriedFbo,
                e.queriedViewport[0], e.queriedViewport[1],
                e.queriedViewport[2], e.queriedViewport[3]);
    }
    fprintf(f,"Trace note: frameEpoch groups GL events between successful swaps; camera/RQ epochs are observational correlation only. This is not proof of final scene target.\n");
    bool flushOk = fflush(f) == 0; int closeResult = fclose(f);
    if (logger && (!flushOk || closeResult != 0))
        logger->Error("[AML FSR] DIAGNOSTIC_APPEND_WRITE_ERROR: render trace flush=%s close=%d errno=%d path=%s", flushOk ? "OK" : "FAILED", closeResult, errno, path);
    else if (logger) logger->Info("[AML FSR] DIAGNOSTIC_APPEND_OK: full GL/RenderWare trace saved to %s", path);
    g_texImageCalls=g_texStorageCalls=g_fboTextureAttachCalls=g_fboRenderbufferAttachCalls=0;
    g_renderbufferStorageCalls=g_blitCalls=0;
    g_textureMetadataQueries=g_textureMetadataRecovered=g_textureMetadataMisses=0;
    g_framebufferBindCalls=g_viewportCalls=g_activeTextureCalls=g_bindTextureCalls=0;
    g_clearCalls=g_scissorCalls=g_deleteTextureCalls=0;
    g_lastClearMask=0; memset(g_lastScissor,0,sizeof(g_lastScissor));
    g_drawArraysCalls=g_drawElementsCalls=0;
    memset(g_drawTargets,0,sizeof(g_drawTargets));
    g_drawTargetOverflow=0;
    g_lastDrawFbo=g_lastDrawProgram=0;
    memset(g_lastDrawViewport,0,sizeof(g_lastDrawViewport));
    g_currentDrawFbo=g_currentReadFbo=g_currentProgram=0;
    g_currentRwTarget=0;
    g_lastRwTargetSelected=0;
    g_lastRwTargetForce=false;
    g_renderTargetCreateCalls=0;
    g_renderTargetCreateWithDepthCalls=0;
    g_activeCamera=0;
    g_threadActiveCamera=0;
    g_threadActiveCameraSession=NULL;
    g_cameraCrossThreadDraws=0;
    g_cameraCrossThreadFirstTid=0;
    g_cameraCrossThreadLastTid=0;
    g_cameraCrossThreadLastCamera=0;
    g_lastCameraBegin=g_lastCameraEnd=0;
    g_cameraBeginCalls=g_cameraEndCalls=0;
    g_rqSelectCalls=0;
    g_rqViewportCalls=0;
    g_rqLastViewportX=g_rqLastViewportY=0;
    g_rqLastViewportW=g_rqLastViewportH=0;
    memset(g_currentViewport,0,sizeof(g_currentViewport));
    g_callsFromGTASA=g_callsFromOther=g_callsUnknown=0;
}

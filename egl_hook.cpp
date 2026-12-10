#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include "renderer_config.h"
#include "render_trace.h"
#include <cstdio>
#include <cstring>

#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif
#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif
#define MAX_EGL_ATTRS 64

static bool g_es32ContextCreated = false;
static bool g_contextFallback = false;
static char g_lastVersion[128] = {0};
static unsigned int g_frameNumber = 0;
static unsigned int g_drawArrays = 0;
static unsigned int g_drawElements = 0;
static unsigned int g_framebufferBinds = 0;
static unsigned int g_viewportChanges = 0;

static void SaveRenderingLog(const char* version, const char* renderer, const char* vendor)
{
    WriteRendererDiagnostic("EGL_MAKE_CURRENT", version, renderer, vendor,
        g_es32ContextCreated, g_contextFallback);
}

SDECL_HOOK(
    EGLContext,
    EglCreateContext,
    EGLDisplay display,
    EGLConfig config,
    EGLContext shared,
    const EGLint* attributes
)
{
    const char* extensions = eglQueryString(display, EGL_EXTENSIONS);
    if (!extensions || !strstr(extensions, "EGL_KHR_create_context"))
    {
        g_es32ContextCreated = false;
        g_contextFallback = false;
        logger->Error("[GLES3.2] EGL_KHR_create_context unavailable; refusing non-ES 3.2 fallback");
        return EGL_NO_CONTEXT;
    }

    EGLint requested[MAX_EGL_ATTRS];
    int index = 0;
    if (attributes)
    {
        for (int i = 0; attributes[i] != EGL_NONE && i < MAX_EGL_ATTRS - 5; i += 2)
        {
            EGLint key = attributes[i];
            if (key == EGL_CONTEXT_CLIENT_VERSION ||
                key == EGL_CONTEXT_MAJOR_VERSION_KHR ||
                key == EGL_CONTEXT_MINOR_VERSION_KHR)
                continue;
            requested[index++] = key;
            requested[index++] = attributes[i + 1];
        }
    }

    requested[index++] = EGL_CONTEXT_MAJOR_VERSION_KHR;
    requested[index++] = 3;
    requested[index++] = EGL_CONTEXT_MINOR_VERSION_KHR;
    requested[index] = EGL_NONE;

    EGLContext context = EglCreateContext(display, config, shared, requested);
    if (context != EGL_NO_CONTEXT)
    {
        g_es32ContextCreated = true;
        g_contextFallback = false;
        logger->Info("[GLES3.2] ES 3.2 context created");
        return context;
    }

    g_es32ContextCreated = false;
    g_contextFallback = false;
    logger->Error("[GLES3.2] ES 3.2 context creation failed; no lower-version fallback");
    return EGL_NO_CONTEXT;
}

SDECL_HOOK(void, GlBindFramebuffer, GLenum target, GLuint framebuffer)
{
    GlBindFramebuffer(target, framebuffer);
    ++g_framebufferBinds;
}

SDECL_HOOK(void, GlViewport, GLint x, GLint y, GLsizei width, GLsizei height)
{
    GlViewport(x, y, width, height);
    ++g_viewportChanges;
}

SDECL_HOOK(void, GlDrawArrays, GLenum mode, GLint first, GLsizei count)
{
    ++g_drawArrays;
    GlDrawArrays(mode, first, count);
}

SDECL_HOOK(void, GlDrawElements, GLenum mode, GLsizei count, GLenum type, const void* indices)
{
    ++g_drawElements;
    GlDrawElements(mode, count, type, indices);
}

static void AppendFrameDiagnostic()
{
    GLint viewport[4] = {0, 0, 0, 0};
    GLint framebuffer = 0;
    GLint maxTextureSize = 0;
    GLint maxTextureUnits = 0;
    GLint maxFragmentUniforms = 0;
    GLint maxDrawBuffers = 1;
    GLint maxColorAttachments = 1;

    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &maxTextureUnits);
    glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS, &maxFragmentUniforms);
#ifdef GL_MAX_DRAW_BUFFERS
    glGetIntegerv(GL_MAX_DRAW_BUFFERS, &maxDrawBuffers);
#endif
#ifdef GL_MAX_COLOR_ATTACHMENTS
    glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxColorAttachments);
#endif

    GLenum framebufferStatus = 0;
    GLint attachmentType = 0;
    GLint attachmentName = 0;
    if (framebuffer != 0)
    {
        framebufferStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glGetFramebufferAttachmentParameteriv(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &attachmentType);
        glGetFramebufferAttachmentParameteriv(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &attachmentName);
    }

    const char* extensions = (const char*)glGetString(GL_EXTENSIONS);
    bool halfFloatColor = extensions && strstr(extensions, "GL_EXT_color_buffer_half_float");
    bool floatColor = extensions && strstr(extensions, "GL_EXT_color_buffer_float");
    bool halfFloatTexture = extensions && strstr(extensions, "GL_OES_texture_half_float");

    char path[1200] = {0};
    if (!GetRendererFilePath("Rendering.log", path, sizeof(path)))
        return;

    FILE* file = fopen(path, "a");
    if (!file)
        return;

    fprintf(file, "\n[Render Pass Sample]\n");
    fprintf(file, "Frame: %u (sample interval: 120 frames)\n", g_frameNumber);
    fprintf(file, "Viewport: %d x %d at (%d,%d)\n",
        viewport[2], viewport[3], viewport[0], viewport[1]);
    fprintf(file, "Framebuffer binding: %d\n", framebuffer);
    fprintf(file, "Framebuffer status: 0x%04X\n", (unsigned int)framebufferStatus);
    fprintf(file, "Color attachment type: %d\n", attachmentType);
    fprintf(file, "Color attachment object: %d\n", attachmentName);
    fprintf(file, "DrawArrays calls: %u\n", g_drawArrays);
    fprintf(file, "DrawElements calls: %u\n", g_drawElements);
    fprintf(file, "Framebuffer binds: %u\n", g_framebufferBinds);
    fprintf(file, "Viewport changes: %u\n", g_viewportChanges);
    fprintf(file, "GL_MAX_TEXTURE_SIZE: %d\n", maxTextureSize);
    fprintf(file, "GL_MAX_TEXTURE_IMAGE_UNITS: %d\n", maxTextureUnits);
    fprintf(file, "GL_MAX_FRAGMENT_UNIFORM_VECTORS: %d\n", maxFragmentUniforms);
    fprintf(file, "GL_MAX_DRAW_BUFFERS: %d\n", maxDrawBuffers);
    fprintf(file, "GL_MAX_COLOR_ATTACHMENTS: %d\n", maxColorAttachments);
    fprintf(file, "GL_EXT_color_buffer_half_float: %s\n", halfFloatColor ? "YES" : "NO");
    fprintf(file, "GL_EXT_color_buffer_float: %s\n", floatColor ? "YES" : "NO");
    fprintf(file, "GL_OES_texture_half_float: %s\n", halfFloatTexture ? "YES" : "NO");
    fprintf(file, "FSR render-pass hook: NOT IMPLEMENTED\n");
    fprintf(file, "Note: samples are observations, not proof that the captured FBO is the final scene target.\n");
    fclose(file);

    g_drawArrays = 0;
    g_drawElements = 0;
    g_framebufferBinds = 0;
    g_viewportChanges = 0;
}

SDECL_HOOK(
    EGLBoolean,
    EglSwapBuffers,
    EGLDisplay display,
    EGLSurface surface
)
{
    EGLBoolean result = EglSwapBuffers(display, surface);
    if (result == EGL_TRUE)
    {
        ++g_frameNumber;
        if (g_frameNumber == 1 || (g_frameNumber % 120) == 0)
            AppendFrameDiagnostic();
        if (g_frameNumber == 1 || (g_frameNumber % 120) == 0)
            AppendRenderTraceDiagnostic();
    }
    return result;
}

SDECL_HOOK(
    EGLBoolean,
    EglMakeCurrent,
    EGLDisplay display,
    EGLSurface draw,
    EGLSurface read,
    EGLContext context
)
{
    EGLBoolean result = EglMakeCurrent(display, draw, read, context);
    if (result == EGL_TRUE && context != EGL_NO_CONTEXT)
    {
        const char* version = (const char*)glGetString(GL_VERSION);
        const char* renderer = (const char*)glGetString(GL_RENDERER);
        const char* vendor = (const char*)glGetString(GL_VENDOR);

        if (version && strcmp(g_lastVersion, version) != 0)
        {
            snprintf(g_lastVersion, sizeof(g_lastVersion), "%s", version);
            logger->Info("[GLES3.2] Actual GL Version: %s", version);
            SaveRenderingLog(version, renderer, vendor);
        }
    }
    return result;
}

void InstallEGLCreateContextHook()
{
    void* eglHandle = aml->GetLibHandle("libEGL.so");
    void* glHandle = aml->GetLibHandle("libGLESv2.so");

    if (!eglHandle)
    {
        logger->Error("[GLES3.2] libEGL.so not found");
        return;
    }

    HOOKSYM(EglCreateContext, eglHandle, "eglCreateContext");
    HOOKSYM(EglMakeCurrent, eglHandle, "eglMakeCurrent");
    HOOKSYM(EglSwapBuffers, eglHandle, "eglSwapBuffers");

    if (glHandle)
    {
        HOOKSYM(GlBindFramebuffer, glHandle, "glBindFramebuffer");
        HOOKSYM(GlViewport, glHandle, "glViewport");
        HOOKSYM(GlDrawArrays, glHandle, "glDrawArrays");
        HOOKSYM(GlDrawElements, glHandle, "glDrawElements");
        // Temporarily disable resource-trace hooks to isolate the startup crash.
        // Keep the implementation compiled for re-enabling after the safe hook path is verified.
        logger->Info("[GLES3.2] GL render instrumentation hooks requested");
    }
    else
        logger->Error("[GLES3.2] libGLESv2.so not found; render counters unavailable");

    logger->Info("[GLES3.2] EGL hooks installed");
}

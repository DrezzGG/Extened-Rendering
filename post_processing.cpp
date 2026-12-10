#include "post_processing.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <cstdio>
#include <cstring>
#include <cstdarg>

static int g_fxaaLevel = 0;
static int g_postLevel = 0;
static int g_msaaLevel = 0;
static GLuint g_program = 0;
static GLuint g_texture = 0;
static GLuint g_vbo = 0;
static GLuint g_resolveFbo = 0;
static int g_width = 0;
static int g_height = 0;
static bool g_loggedInitFailure = false;
static bool g_loggedMsaa = false;
static bool g_logEnabled = true;
static char g_logPath[1024] = "/sdcard/Rendering.log";

static void WriteRenderLog(const char* format, ...)
{
    if (!g_logEnabled || !g_logPath[0]) return;
    FILE* file = fopen(g_logPath, "a");
    if (!file) return;
    va_list args;
    va_start(args, format);
    vfprintf(file, format, args);
    va_end(args);
    fflush(file);
    fclose(file);
}

void ConfigureRenderingLog(const char* root, const char* setting)
{
    // Config contract: 0=OFF, 1=ON. Empty/unknown values safely default to ON.
    g_logEnabled = !(setting && strcmp(setting, "0") == 0);
    if (root && root[0])
        snprintf(g_logPath, sizeof(g_logPath), "%s/Rendering.log", root);
    WriteRenderLog("[Log] Rendering diagnostics %s; setting='%s'\n",
                   g_logEnabled ? "ENABLED" : "DISABLED",
                   setting ? setting : "");
}

bool IsRenderingLogEnabled() { return g_logEnabled; }
const char* GetRenderingLogPath() { return g_logPath; }

void SetMsaaLevel(int level)
{
    const int next = level < 0 ? 0 : (level > 3 ? 3 : level);
    if (next != g_msaaLevel)
        WriteRenderLog("[Settings] MSAA level changed: %d (samples=%d)\n",
                       next, next == 0 ? 0 : (next == 1 ? 2 : (next == 2 ? 4 : 8)));
    g_msaaLevel = next;
}

int GetMsaaSampleCount()
{
    return g_msaaLevel == 1 ? 2 : (g_msaaLevel == 2 ? 4 : (g_msaaLevel == 3 ? 8 : 0));
}


static const char* kVertexShader =
    "attribute vec2 aPosition; attribute vec2 aTexCoord; varying vec2 vUv;"
    "void main(){ vUv=aTexCoord; gl_Position=vec4(aPosition,0.0,1.0); }";

static const char* kFragmentShader =
    "precision mediump float; varying vec2 vUv; uniform sampler2D uScene;"
    "uniform vec2 uTexel; uniform float uFxaa; uniform float uPost;"
    "void main(){"
    " vec3 c=texture2D(uScene,vUv).rgb;"
    " if(uFxaa>0.0){"
    "  vec3 n=texture2D(uScene,vUv+vec2(0.0,-uTexel.y)).rgb;"
    "  vec3 s=texture2D(uScene,vUv+vec2(0.0,uTexel.y)).rgb;"
    "  vec3 e=texture2D(uScene,vUv+vec2(uTexel.x,0.0)).rgb;"
    "  vec3 w=texture2D(uScene,vUv+vec2(-uTexel.x,0.0)).rgb;"
    "  float lc=dot(c,vec3(0.299,0.587,0.114));"
    "  float ln=dot(n,vec3(0.299,0.587,0.114));"
    "  float ls=dot(s,vec3(0.299,0.587,0.114));"
    "  float le=dot(e,vec3(0.299,0.587,0.114));"
    "  float lw=dot(w,vec3(0.299,0.587,0.114));"
    "  float edge=max(max(abs(ln-ls),abs(le-lw)),0.0001);"
    "  float blend=clamp((abs(lc-(ln+ls+le+lw)*0.25)/edge)*0.35,0.0,0.5);"
    "  c=mix(c,(n+s+e+w)*0.25,blend*(uFxaa/3.0));"
    " }"
    " if(uPost>0.0){"
    "  float lum=dot(c,vec3(0.299,0.587,0.114));"
    "  c=mix(vec3(lum),c,1.0+0.12*uPost);"
    "  c=(c-0.5)*(1.0+0.06*uPost)+0.5;"
    "  float vignette=1.0-0.10*uPost* smoothstep(0.35,0.85,distance(vUv,vec2(0.5)));"
    "  c*=vignette;"
    " }"
    " gl_FragColor=vec4(clamp(c,0.0,1.0),1.0);"
    "}";

static GLuint CompileShader(GLenum type, const char* source)
{
    GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    GLint logLength = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
    char info[1024] = {0};
    if (logLength > 1) glGetShaderInfoLog(shader, sizeof(info), nullptr, info);
    const char* label = type == GL_VERTEX_SHADER ? "VERTEX" : "FRAGMENT";
    WriteRenderLog("[Shader] %s compile: %s%s%s\n", label,
                   ok == GL_TRUE ? "SUCCESS" : "FAILED",
                   info[0] ? " | " : "", info);
    if (ok != GL_TRUE) {
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static bool EnsureRenderer(int width, int height)
{
    if (width <= 0 || height <= 0) return false;
    if (g_program && g_texture && g_vbo && width == g_width && height == g_height)
        return true;

    if (g_program) glDeleteProgram(g_program);
    if (g_texture) glDeleteTextures(1, &g_texture);
    if (g_vbo) glDeleteBuffers(1, &g_vbo);
    if (g_resolveFbo) glDeleteFramebuffers(1, &g_resolveFbo);
    g_program = g_texture = g_vbo = g_resolveFbo = 0;

    GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }

    g_program = glCreateProgram();
    glAttachShader(g_program, vs);
    glAttachShader(g_program, fs);
    glBindAttribLocation(g_program, 0, "aPosition");
    glBindAttribLocation(g_program, 1, "aTexCoord");
    glLinkProgram(g_program);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = GL_FALSE;
    glGetProgramiv(g_program, GL_LINK_STATUS, &linked);
    GLint linkLogLength = 0;
    glGetProgramiv(g_program, GL_INFO_LOG_LENGTH, &linkLogLength);
    char linkInfo[1024] = {0};
    if (linkLogLength > 1)
        glGetProgramInfoLog(g_program, sizeof(linkInfo), nullptr, linkInfo);
    WriteRenderLog("[Shader] Program link: %s%s%s\n",
                   linked == GL_TRUE ? "SUCCESS" : "FAILED",
                   linkInfo[0] ? " | " : "", linkInfo);
    if (linked != GL_TRUE) {
        glDeleteProgram(g_program);
        g_program = 0;
        return false;
    }

    const GLfloat vertices[] = {
        -1.f,-1.f, 0.f,0.f,  1.f,-1.f, 1.f,0.f,
        -1.f, 1.f, 0.f,1.f,  1.f, 1.f, 1.f,1.f
    };
    glGenBuffers(1, &g_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    GLint previousFramebuffer = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGenTextures(1, &g_texture);
    glBindTexture(GL_TEXTURE_2D, g_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &g_resolveFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_resolveFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, g_texture, 0);
    const GLenum fboStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)previousFramebuffer);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    if (fboStatus != GL_FRAMEBUFFER_COMPLETE) {
        WriteRenderLog("[Renderer] Resolve framebuffer incomplete: 0x%04X\n", fboStatus);
        if (g_resolveFbo) glDeleteFramebuffers(1, &g_resolveFbo);
        if (g_texture) glDeleteTextures(1, &g_texture);
        if (g_vbo) glDeleteBuffers(1, &g_vbo);
        if (g_program) glDeleteProgram(g_program);
        g_program = g_texture = g_vbo = g_resolveFbo = 0;
        return false;
    }

    g_width = width;
    g_height = height;
    const char* renderer = (const char*)glGetString(GL_RENDERER);
    const char* vendor = (const char*)glGetString(GL_VENDOR);
    const char* version = (const char*)glGetString(GL_VERSION);
    WriteRenderLog("[Renderer] PostFX initialized | viewport=%dx%d | program=%u | texture=%u | vbo=%u | resolveFBO=%u\n",
                   width, height, g_program, g_texture, g_vbo, g_resolveFbo);
    WriteRenderLog("[Renderer] GL_VENDOR=%s | GL_RENDERER=%s | GL_VERSION=%s\n",
                   vendor ? vendor : "UNKNOWN",
                   renderer ? renderer : "UNKNOWN",
                   version ? version : "UNKNOWN");
    return g_program && g_texture && g_vbo && g_resolveFbo;
}

void NotifyPostFxContextChanged()
{
    // The previous context is no longer current; forget its GL names without deleting them.
    g_program = 0;
    g_texture = 0;
    g_vbo = 0;
    g_resolveFbo = 0;
    g_width = 0;
    g_height = 0;
    WriteRenderLog("[Renderer] GL context changed; GPU resources marked for recreation\n");
}

void SetPostFxSettings(int fxaa, int postProcessing)
{
    const int nextFxaa = fxaa < 0 ? 0 : (fxaa > 3 ? 3 : fxaa);
    const int nextPost = postProcessing < 0 ? 0 : (postProcessing > 3 ? 3 : postProcessing);
    if (nextFxaa != g_fxaaLevel || nextPost != g_postLevel)
        WriteRenderLog("[Settings] FXAA=%d | PostProcessing=%d\n", nextFxaa, nextPost);
    g_fxaaLevel = nextFxaa;
    g_postLevel = nextPost;
}

void RenderPostProcessingFrame()
{
    if (g_fxaaLevel == 0 && g_postLevel == 0) return;

    // Only run on a valid current GLES context and viewport.
    const GLubyte* glVersion = glGetString(GL_VERSION);
    if (!glVersion) return;
    int glMajor = 0, glMinor = 0;
    if (sscanf((const char*)glVersion, "OpenGL ES %d.%d", &glMajor, &glMinor) != 2 ||
        glMajor < 3) {
        static bool loggedUnsupportedContext = false;
        if (!loggedUnsupportedContext) {
            WriteRenderLog("[PostFX] OpenGL ES 3.0+ required for framebuffer resolve; effects bypassed. Actual=%s\n",
                           (const char*)glVersion);
            loggedUnsupportedContext = true;
        }
        return;
    }

    GLint viewport[4] = {0,0,0,0};
    glGetIntegerv(GL_VIEWPORT, viewport);
    const int width = viewport[2];
    const int height = viewport[3];
    if (width <= 0 || height <= 0) return;

    if (!EnsureRenderer(width, height)) {
        if (!g_loggedInitFailure) {
            WriteRenderLog("[PostFX] Renderer initialization failed; original frame preserved.\n");
            g_loggedInitFailure = true;
        }
        return;
    }

    // Resolve the current draw surface into a single-sample texture.
    // This path works for both ordinary and EGL multisampled default framebuffers.
    GLint oldReadFramebuffer = 0, oldDrawFramebuffer = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldReadFramebuffer);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDrawFramebuffer);
    GLint oldProgram = 0, oldArrayBuffer = 0;
    GLint oldViewport[4] = {0,0,0,0};
    glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldArrayBuffer);
    glGetIntegerv(GL_VIEWPORT, oldViewport);

    while (glGetError() != GL_NO_ERROR) {}
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_resolveFbo);
    glBlitFramebuffer(viewport[0], viewport[1], viewport[0] + width,
                      viewport[1] + height, 0, 0, width, height,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    const GLenum resolveError = glGetError();
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)oldReadFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)oldDrawFramebuffer);
    if (resolveError != GL_NO_ERROR) {
        static bool loggedResolveFailure = false;
        if (!loggedResolveFailure) {
            WriteRenderLog("[PostFX] Frame resolve failed: 0x%04X; effects bypassed; original frame preserved.\n",
                           resolveError);
            loggedResolveFailure = true;
        }
        return;
    }

    GLint oldActiveTexture = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldActiveTexture);
    glActiveTexture(GL_TEXTURE0);
    GLint oldTexture0 = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture0);

    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean depth = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean stencil = glIsEnabled(GL_STENCIL_TEST);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean cull = glIsEnabled(GL_CULL_FACE);
    GLboolean colorMask[4];
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);

    GLint oldEnabled[2] = {0,0}, oldSize[2] = {4,2}, oldType[2] = {GL_FLOAT,GL_FLOAT};
    GLint oldNormalized[2] = {0,0}, oldStride[2] = {0,0}, oldAttribBuffer[2] = {0,0};
    void* oldPointer[2] = {nullptr,nullptr};
    for (GLuint i=0;i<2;i++) {
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &oldEnabled[i]);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_SIZE, &oldSize[i]);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_TYPE, &oldType[i]);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &oldNormalized[i]);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &oldStride[i]);
        glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &oldAttribBuffer[i]);
        glGetVertexAttribPointerv(i, GL_VERTEX_ATTRIB_ARRAY_POINTER, &oldPointer[i]);
    }

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)oldDrawFramebuffer);
    glViewport(viewport[0], viewport[1], width, height);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glUseProgram(g_program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_texture);
    glUniform1i(glGetUniformLocation(g_program, "uScene"), 0);
    glUniform2f(glGetUniformLocation(g_program, "uTexel"),
                1.0f/(GLfloat)width, 1.0f/(GLfloat)height);
    glUniform1f(glGetUniformLocation(g_program, "uFxaa"), (GLfloat)g_fxaaLevel);
    glUniform1f(glGetUniformLocation(g_program, "uPost"), (GLfloat)g_postLevel);

    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(GLfloat), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(GLfloat), (void*)(2*sizeof(GLfloat)));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    const GLenum postFxError = glGetError();
    if (postFxError != GL_NO_ERROR) {
        static bool loggedPostFxError = false;
        if (!loggedPostFxError) {
            WriteRenderLog("[PostFX] Fullscreen shader pass GL error: 0x%04X\n", postFxError);
            loggedPostFxError = true;
        }
    }

    for (GLuint i=0;i<2;i++) {
        glBindBuffer(GL_ARRAY_BUFFER, (GLuint)oldAttribBuffer[i]);
        glVertexAttribPointer(i, oldSize[i], (GLenum)oldType[i],
                              (GLboolean)oldNormalized[i], oldStride[i], oldPointer[i]);
        if (oldEnabled[i]) glEnableVertexAttribArray(i);
        else glDisableVertexAttribArray(i);
    }
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)oldArrayBuffer);
    glUseProgram((GLuint)oldProgram);
    glBindTexture(GL_TEXTURE_2D, (GLuint)oldTexture0);
    glActiveTexture((GLenum)oldActiveTexture);
    glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
    if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (stencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
    if (scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)oldReadFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)oldDrawFramebuffer);
    glViewport(oldViewport[0], oldViewport[1], oldViewport[2], oldViewport[3]);
}

void LogMsaaConfigSupport(void* rawDisplay, void* rawConfig)
{
    if (g_loggedMsaa) return;
    g_loggedMsaa = true;
    EGLDisplay display = (EGLDisplay)rawDisplay;
    EGLConfig config = (EGLConfig)rawConfig;
    EGLint sampleBuffers = 0, samples = 0;
    const EGLBoolean a = eglGetConfigAttrib(display, config, EGL_SAMPLE_BUFFERS, &sampleBuffers);
    const EGLBoolean b = eglGetConfigAttrib(display, config, EGL_SAMPLES, &samples);
    WriteRenderLog("[MSAA] EGL config query: %s | sample_buffers=%d | samples=%d\n",
                   (a == EGL_TRUE && b == EGL_TRUE) ? "OK" : "FAILED",
                   sampleBuffers, samples);
    WriteRenderLog("[MSAA] Hardware multisampling on selected game config: %s\n",
                   (a == EGL_TRUE && b == EGL_TRUE && sampleBuffers > 0 && samples > 1)
                       ? "AVAILABLE" : "NOT AVAILABLE");
}

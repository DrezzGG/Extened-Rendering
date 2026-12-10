#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <cstdio>
#include <cstring>
#include "renderer_config.h"

#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif
#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif
#define MAX_ATTRS 64

static unsigned int g_attempts=0, g_accepted=0;
static bool g_fallback=false;
static EGLContext g_logged=EGL_NO_CONTEXT;
static EGLConfig g_lastConfig=nullptr;

static bool HasExt(const char* list,const char* word){
    if(!list||!word)return false;
    const size_t n=strlen(word);
    const char* p=list;
    while((p=strstr(p,word))){
        if((p==list||p[-1]==' ')&&(p[n]==0||p[n]==' '))return true;
        p+=n;
    }
    return false;
}

static FILE* OpenLog(){
    if(!GetDiagnosticLogEnabled())return nullptr;
    char path[1024];
    const char* root=aml->GetDataPath();
    if(root&&root[0]){
        int n=snprintf(path,sizeof(path),"%s/Rendering.log",root);
        if(n>0&&(size_t)n<sizeof(path)){
            FILE* f=fopen(path,"a");
            if(f)return f;
        }
    }
    root=aml->GetAndroidDataPath();
    if(root&&root[0]){
        int n=snprintf(path,sizeof(path),"%s/Rendering.log",root);
        if(n>0&&(size_t)n<sizeof(path))return fopen(path,"a");
    }
    return nullptr;
}

static void LogEvent(const char* event,EGLint err,const char* note){
    FILE* f=OpenLog();
    if(!f)return;
    fprintf(f,"\n=== EGL Event ===\nEvent: %s\nSelected API: %s\nAttempts: %u\nAccepted: %u\nFallback: %s\nEGL error: 0x%04X\nNote: %s\n",
        event?event:"unknown",GetRenderAPIName(GetRenderAPI()),g_attempts,g_accepted,
        g_fallback?"YES":"NO",(unsigned int)err,note?note:"");
    fclose(f);
}

static void LogActiveContext(EGLDisplay d,EGLSurface draw,EGLContext c){
    FILE* f=OpenLog();
    if(!f)return;

    const char* version=(const char*)glGetString(GL_VERSION);
    const char* vendor=(const char*)glGetString(GL_VENDOR);
    const char* renderer=(const char*)glGetString(GL_RENDERER);
    const char* glsl=(const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
    const char* extensions=(const char*)glGetString(GL_EXTENSIONS);
    EGLint client=0,surfaceW=0,surfaceH=0;
    eglQueryContext(d,c,EGL_CONTEXT_CLIENT_VERSION,&client);
    if(draw!=EGL_NO_SURFACE){
        eglQuerySurface(d,draw,EGL_WIDTH,&surfaceW);
        eglQuerySurface(d,draw,EGL_HEIGHT,&surfaceH);
    }

    GLint maxTexture=0,maxRenderbuffer=0,viewport[2]={0,0};
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maxTexture);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE,&maxRenderbuffer);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS,viewport);

    fprintf(f,"\n=== Active GLES Context Diagnostic ===\n"
        "Context: %p\nEGL client version: %d\n"
        "GL_VERSION: %s\nGL_VENDOR: %s\nGL_RENDERER: %s\n"
        "GLSL_VERSION: %s\n"
        "Surface size: %d x %d\n"
        "GL_MAX_TEXTURE_SIZE: %d\nGL_MAX_RENDERBUFFER_SIZE: %d\n"
        "GL_MAX_VIEWPORT_DIMS: %d x %d\n"
        "Context attempts: %u\nContext accepted: %u\nFallback used: %s\n",
        (void*)c,client,version?version:"UNKNOWN",vendor?vendor:"UNKNOWN",
        renderer?renderer:"UNKNOWN",glsl?glsl:"UNKNOWN",surfaceW,surfaceH,
        maxTexture,maxRenderbuffer,viewport[0],viewport[1],g_attempts,g_accepted,
        g_fallback?"YES":"NO");

    if(g_lastConfig){
        const EGLint attrs[]={EGL_CONFIG_ID,EGL_RED_SIZE,EGL_GREEN_SIZE,EGL_BLUE_SIZE,
            EGL_ALPHA_SIZE,EGL_DEPTH_SIZE,EGL_STENCIL_SIZE,EGL_SAMPLE_BUFFERS,
            EGL_SAMPLES,EGL_SURFACE_TYPE,EGL_RENDERABLE_TYPE};
        const char* names[]={"CONFIG_ID","RED_SIZE","GREEN_SIZE","BLUE_SIZE",
            "ALPHA_SIZE","DEPTH_SIZE","STENCIL_SIZE","SAMPLE_BUFFERS",
            "SAMPLES","SURFACE_TYPE","RENDERABLE_TYPE"};
        fprintf(f,"EGL_CONFIG:\n");
        for(unsigned int i=0;i<sizeof(attrs)/sizeof(attrs[0]);++i){
            EGLint value=-1;
            if(eglGetConfigAttrib(d,g_lastConfig,attrs[i],&value))
                fprintf(f,"  %s: 0x%X (%d)\n",names[i],(unsigned int)value,value);
            else
                fprintf(f,"  %s: QUERY_FAILED 0x%04X\n",names[i],(unsigned int)eglGetError());
        }
    } else {
        fprintf(f,"EGL_CONFIG: unavailable (config reference not captured)\n");
    }

    if(extensions){
        size_t len=strlen(extensions);
        if(len>3000)len=3000;
        fprintf(f,"GL_EXTENSIONS (first %u chars):\n%.*s\n",
            (unsigned int)len,(int)len,extensions);
    } else {
        fprintf(f,"GL_EXTENSIONS: unavailable\n");
    }
    fclose(f);
}

SDECL_HOOK(EGLContext,EglCreateContext,EGLDisplay d,EGLConfig cfg,EGLContext shared,const EGLint*attrs){
    ++g_attempts;
    EGLint out[MAX_ATTRS];
    int n=0;
    bool term=attrs==nullptr;
    if(attrs){
        for(int i=0;i<MAX_ATTRS-5;i+=2){
            int k=attrs[i];
            if(k==EGL_NONE){term=true;break;}
            int v=attrs[i+1];
            if(k==EGL_CONTEXT_CLIENT_VERSION||k==EGL_CONTEXT_MAJOR_VERSION_KHR||k==EGL_CONTEXT_MINOR_VERSION_KHR)continue;
            out[n++]=k;out[n++]=v;
        }
    }
    if(!term||n+5>=MAX_ATTRS){
        g_fallback=true;
        EGLContext original=EglCreateContext(d,cfg,shared,attrs);
        LogEvent("Invalid/oversized context attribute list; original request used",eglGetError(),"No forced context attributes were applied.");
        return original;
    }

    int major=GetRenderAPIMajor(),minor=GetRenderAPIMinor();
    if(major==2){
        out[n++]=EGL_CONTEXT_CLIENT_VERSION;out[n++]=2;
    } else {
        const char* ext=eglQueryString(d,EGL_EXTENSIONS);
        if(!HasExt(ext,"EGL_KHR_create_context")){
            g_fallback=true;
            EGLContext original=EglCreateContext(d,cfg,shared,attrs);
            LogEvent("EGL_KHR_create_context missing",eglGetError(),"Original game context retained.");
            return original;
        }
        out[n++]=EGL_CONTEXT_MAJOR_VERSION_KHR;out[n++]=major;
        out[n++]=EGL_CONTEXT_MINOR_VERSION_KHR;out[n++]=minor;
    }
    out[n]=EGL_NONE;
    g_fallback=false;
    EGLContext created=EglCreateContext(d,cfg,shared,out);
    if(created!=EGL_NO_CONTEXT){
        ++g_accepted;
        g_lastConfig=cfg;
        LogEvent("Requested GLES context created",eglGetError(),"Actual active GL version will be recorded after eglMakeCurrent.");
        return created;
    }

    EGLint err=eglGetError();
    g_fallback=true;
    EGLContext original=EglCreateContext(d,cfg,shared,attrs);
    if(original!=EGL_NO_CONTEXT)g_lastConfig=cfg;
    LogEvent("GLES request rejected; original context fallback",err,"Driver rejected requested context version.");
    return original;
}

SDECL_HOOK(EGLBoolean,EglMakeCurrent,EGLDisplay d,EGLSurface draw,EGLSurface read,EGLContext c){
    EGLBoolean ok=EglMakeCurrent(d,draw,read,c);
    if(ok&&c!=EGL_NO_CONTEXT&&c!=g_logged){
        g_logged=c;
        LogActiveContext(d,draw,c);
        const char* v=(const char*)glGetString(GL_VERSION);
        logger->Info("[Better Rendering] selected=%s actual=%s fallback=%s",
            GetRenderAPIName(GetRenderAPI()),v?v:"unknown",g_fallback?"YES":"NO");
    } else if(!ok){
        EGLint err=eglGetError();
        LogEvent("eglMakeCurrent failed",err,"Context activation failed.");
        logger->Error("[Better Rendering] eglMakeCurrent failed: 0x%04X",(unsigned int)err);
    }
    return ok;
}

void InstallEGLCreateContextHook(){
    void* h=aml->GetLibHandle("libEGL.so");
    if(!h){logger->Error("[Better Rendering] libEGL.so missing");return;}
    HOOKSYM(EglCreateContext,h,"eglCreateContext");
    HOOKSYM(EglMakeCurrent,h,"eglMakeCurrent");
    logger->Info("[Better Rendering] EGL diagnostic hooks installed");
}

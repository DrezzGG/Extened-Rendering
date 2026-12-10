#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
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
static unsigned int g_attempts=0,g_accepted=0;static bool g_fallback=false;static EGLContext g_logged=EGL_NO_CONTEXT;
static bool HasExt(const char*l,const char*w){if(!l||!w)return false;size_t n=strlen(w);const char*p=l;while((p=strstr(p,w))){if((p==l||p[-1]==' ')&&(p[n]==0||p[n]==' '))return true;p+=n;}return false;}
static void LogApi(const char*event,EGLDisplay d,EGLContext c,EGLint err,const char*note){const char*r=aml->GetDataPath();if(!r||!r[0])return;char p[1024];snprintf(p,sizeof(p),"%s/Rendering.log",r);FILE*f=fopen(p,"a");if(!f)return;const char*v=(const char*)glGetString(GL_VERSION);const char*gpu=(const char*)glGetString(GL_RENDERER);EGLint client=0;if(c!=EGL_NO_CONTEXT)eglQueryContext(d,c,EGL_CONTEXT_CLIENT_VERSION,&client);fprintf(f,"=== Better Rendering ===\nEvent: %s\nSelected: %s\nEGL client version: %d\nAttempts: %u accepted: %u fallback: %s\nEGL error: 0x%04X\nActual GL_VERSION: %s\nRenderer: %s\nNote: %s\n",event,GetRenderAPIName(GetRenderAPI()),client,g_attempts,g_accepted,g_fallback?"YES":"NO",err,v?v:"UNKNOWN",gpu?gpu:"UNKNOWN",note?note:"");fclose(f);}
SDECL_HOOK(EGLContext,EglCreateContext,EGLDisplay d,EGLConfig cfg,EGLContext shared,const EGLint*attrs){
 ++g_attempts;RenderAPI api=GetRenderAPI();
 if(api==RenderAPI::VULKAN_1_0){g_fallback=true;EGLContext c=EglCreateContext(d,cfg,shared,attrs);LogApi("Vulkan requested; EGL renderer retained (native Vulkan backend unavailable)",d,c,eglGetError(),"Vulkan is not an EGL context version and is not activated.");return c;}
 EGLint out[MAX_ATTRS];int n=0;bool term=attrs==nullptr;
 if(attrs){for(int i=0;i<MAX_ATTRS-5;i+=2){int k=attrs[i];if(k==EGL_NONE){term=true;break;}int v=attrs[i+1];if(k==EGL_CONTEXT_CLIENT_VERSION||k==EGL_CONTEXT_MAJOR_VERSION_KHR||k==EGL_CONTEXT_MINOR_VERSION_KHR)continue;out[n++]=k;out[n++]=v;}}
 if(!term||n+5>=MAX_ATTRS){g_fallback=true;return EglCreateContext(d,cfg,shared,attrs);}
 int major=GetRenderAPIMajor(),minor=GetRenderAPIMinor();
 if(major==2){out[n++]=EGL_CONTEXT_CLIENT_VERSION;out[n++]=2;}
 else{const char*e=eglQueryString(d,EGL_EXTENSIONS);if(!HasExt(e,"EGL_KHR_create_context")){g_fallback=true;EGLContext c=EglCreateContext(d,cfg,shared,attrs);LogApi("KHR create context extension missing",d,c,eglGetError(),"Original game context retained.");return c;}out[n++]=EGL_CONTEXT_MAJOR_VERSION_KHR;out[n++]=major;out[n++]=EGL_CONTEXT_MINOR_VERSION_KHR;out[n++]=minor;}
 out[n]=EGL_NONE;g_fallback=false;EGLContext c=EglCreateContext(d,cfg,shared,out);
 if(c!=EGL_NO_CONTEXT){++g_accepted;LogApi("Requested GLES context created",d,c,eglGetError(),"Verify active GL_VERSION after make-current.");return c;}
 EGLint err=eglGetError();g_fallback=true;EGLContext original=EglCreateContext(d,cfg,shared,attrs);LogApi("GLES request rejected; original context fallback",d,original,err,"Driver rejected requested context version.");return original;
}
SDECL_HOOK(EGLBoolean,EglMakeCurrent,EGLDisplay d,EGLSurface draw,EGLSurface read,EGLContext c){EGLBoolean ok=EglMakeCurrent(d,draw,read,c);if(ok&&c!=EGL_NO_CONTEXT&&c!=g_logged){g_logged=c;const char*v=(const char*)glGetString(GL_VERSION);LogApi("Active context verified",d,c,EGL_SUCCESS,v?v:"GL_VERSION unavailable");logger->Info("[Better Rendering] selected=%s actual=%s fallback=%s",GetRenderAPIName(GetRenderAPI()),v?v:"unknown",g_fallback?"YES":"NO");}else if(!ok){EGLint e=eglGetError();LogApi("eglMakeCurrent failed",d,c,e,"Context activation failed.");logger->Error("[Better Rendering] eglMakeCurrent failed: 0x%04X",e);}return ok;}
void InstallEGLCreateContextHook(){void*h=aml->GetLibHandle("libEGL.so");if(!h){logger->Error("[Better Rendering] libEGL.so missing");return;}HOOKSYM(EglCreateContext,h,"eglCreateContext");HOOKSYM(EglMakeCurrent,h,"eglMakeCurrent");logger->Info("[Better Rendering] EGL hooks installed");}

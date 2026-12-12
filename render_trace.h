#pragma once
#include <EGL/egl.h>
void InstallRenderTraceHooks(void* glHandle);
void DisableRenderTraceCapture();
void AppendRenderTraceDiagnostic();
void InstallRenderWareTraceHooks(void* gameHandle);
void EndSceneResolutionRedirectAtFrameBoundary();
void RenderTraceOnSwapBegin(EGLDisplay display,EGLSurface surface);
void RenderTraceOnSwapEnd(bool success);
void AbandonRenderTraceContext(EGLContext context);

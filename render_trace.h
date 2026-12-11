#pragma once
void InstallRenderTraceHooks(void* glHandle);
void DisableRenderTraceCapture();
void AppendRenderTraceDiagnostic();
void InstallRenderWareTraceHooks(void* gameHandle);
void EndSceneResolutionRedirectAtFrameBoundary();
void AbandonRenderTraceContext(EGLContext context);

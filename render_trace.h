#pragma once
void InstallRenderTraceHooks(void* glHandle);
void DisableRenderTraceCapture();
void RecordFsrPresentationFrameBoundary();
void AppendRenderTraceDiagnostic();
void InstallRenderWareTraceHooks(void* gameHandle);
void EndSceneResolutionRedirectAtFrameBoundary();

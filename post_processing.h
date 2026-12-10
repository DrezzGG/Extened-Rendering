#pragma once

// Values use the same 0..3 scale as the Extended Visual menu.
void ConfigureRenderingLog(const char* root, const char* setting);
bool IsRenderingLogEnabled();
const char* GetRenderingLogPath();

void SetPostFxSettings(int fxaa, int postProcessing);
void SetMsaaLevel(int level);
int GetMsaaSampleCount();
void NotifyPostFxContextChanged();
void RenderPostProcessingFrame();
void LogMsaaConfigSupport(void* display, void* config);

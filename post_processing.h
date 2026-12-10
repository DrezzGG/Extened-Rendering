#pragma once

// Values use the same 0..3 scale as the Extended Visual menu.
void SetPostFxSettings(int fxaa, int postProcessing);
void NotifyPostFxContextChanged();
void RenderPostProcessingFrame();
void LogMsaaConfigSupport(void* display, void* config);

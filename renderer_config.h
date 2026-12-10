#pragma once

enum class RenderAPI {
    OPENGL_ES_2_0 = 0,
    OPENGL_ES_3_0 = 1,
    OPENGL_ES_3_1 = 2,
    OPENGL_ES_3_2 = 3
};

RenderAPI GetRenderAPI();
bool SetRenderAPI(RenderAPI api);
const char* GetRenderAPIName(RenderAPI api);

// Resolves a writable plugin file path. Creates the configs directory when needed.
bool GetRendererFilePath(const char* relativePath, char* output, unsigned int outputSize);
void InitializeRendererConfig();
void WriteRendererDiagnostic(const char* stage, const char* version,
    const char* renderer, const char* vendor, bool contextCreated, bool fallback);
bool IsFSRConfigured();
bool SetFSREnabled(bool enabled);
float GetFSRScale();
bool SetFSRScale(float scale);

#pragma once

// The plugin always requests OpenGL ES 3.2; API selection is intentionally removed.
bool GetRendererFilePath(const char* relativePath, char* output, unsigned int outputSize);
void InitializeRendererConfig();
bool SaveRendererConfig();
void WriteRendererDiagnostic(const char* stage, const char* version,
    const char* renderer, const char* vendor, bool contextCreated, bool fallback);
bool IsFSRConfigured();
bool SetFSREnabled(bool enabled);
float GetFSRScale();
bool SetFSRScale(float scale);
